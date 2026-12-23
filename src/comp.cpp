#include "comp.h"

namespace fw {
Frame Sample::frames() const {
    return takes ? takes->edit.length : Frame(audio.size());
}
std::span<const Stereo> Sample::region(Frame from, Frame length, std::vector<Stereo>& storage) const {
    if (from < 0 || length < 0 || from > frames() - length)
        fail("Invalid source region");
    if (!takes)
        return std::span(audio).subspan(from, length);
    storage.resize(length);
    takes->read(from, storage);
    return storage;
}

bool chooseTake(CompEdit& e, int lane, Frame from, Frame to) {
    if (lane < 0 || lane >= int(e.lanes.size()))
        return false;
    if (from > to)
        std::swap(from, to);
    from = std::max(from, e.lanes[lane].begin);
    to = std::min(to, e.lanes[lane].end);
    if (from >= to)
        return false;
    std::vector<CompPart> parts;
    auto append = [&](Frame a, Frame b, int index) {
        if (b <= a)
            return;
        if (!parts.empty() && parts.back().end == a && parts.back().lane == index)
            parts.back().end = b;
        else
            parts.push_back({a, b, index});
    };
    for (auto& p : e.parts)
        append(p.begin, std::min(p.end, from), p.lane);
    append(from, to, lane);
    for (auto& p : e.parts)
        append(std::max(p.begin, to), p.end, p.lane);
    if (e.parts == parts)
        return false;
    e.parts = std::move(parts);
    return true;
}

CompEdit clipTakes(const Clip& c) {
    if (!c.sample)
        fail("Choose an audio clip");
    if (c.sample->takes)
        return c.sample->takes->edit;
    CompEdit e;
    e.length = c.sample->frames();
    e.lanes.push_back({c.name, c.sample, 0, 0, e.length});
    e.parts.push_back({0, e.length, 0});
    return e;
}
CompEdit loopTakes(std::shared_ptr<const Sample> recording, Frame cycle, Frame correction, CompEdit e,
                   Frame offset) {
    if (!e.length)
        e.length = cycle;
    if (!recording || recording->takes || cycle < rate / 20 || cycle > maxSample || offset < 0 ||
        offset > e.length - cycle || correction < -rate || correction > rate)
        fail("Invalid loop recording range");
    const int first = int(e.lanes.size());
    int complete = -1;
    // Correct the continuous stream once. Wrapping the transport must not
    // discard a block or accumulate a fractional offset at each pass.
    const Frame total = recording->frames();
    for (Frame base = correction; base < total; base += cycle) {
        Frame a = std::max(Frame(0), -base), b = std::min(cycle, total - base);
        if (b <= a)
            continue;
        int lane = int(e.lanes.size());
        e.lanes.push_back(
            {QString("Take %1").arg(lane + 1), recording, base + a, offset + a, offset + b});
        if (a == 0 && b == cycle)
            complete = lane;
    }
    if (int(e.lanes.size()) == first)
        fail("Take shorter than the recording offset");
    if (e.parts.empty()) {
        if (complete >= 0)
            chooseTake(e, complete, offset, offset + cycle);
        else
            for (int lane = first; lane < int(e.lanes.size()); ++lane)
                chooseTake(e, lane, offset, offset + cycle);
    }
    return e;
}

std::shared_ptr<const Sample> compSample(CompEdit e) {
    if (e.length <= 0 || e.length > maxSample || e.fadeMs < 0 || e.fadeMs > 100 || e.lanes.empty() ||
        e.parts.empty())
        fail("Invalid take stack");
    for (auto& lane : e.lanes)
        if (!lane.source || lane.source->takes || lane.offset < 0 || lane.begin < 0 ||
            lane.end <= lane.begin || lane.end > e.length ||
            lane.offset > lane.source->frames() - (lane.end - lane.begin))
            fail("Take extends past its media");
    Frame last = 0;
    for (auto& p : e.parts) {
        if (p.lane < 0 || p.lane >= int(e.lanes.size()) || p.begin < last || p.begin >= p.end ||
            p.begin < e.lanes[p.lane].begin || p.end > e.lanes[p.lane].end)
            fail("Invalid comp selection");
        last = p.end;
    }
    auto stack = std::make_shared<TakeStack>();
    auto add = [&](Frame a, Frame b, int lane, int blend = -1) {
        if (a < b)
            stack->spans.push_back({a, b, lane, blend});
    };
    Frame cursor = 0;
    // Keep fades inside both takes' handles and at most halfway into each
    // selected phrase. Adjacent transitions can never overlap.
    for (size_t i = 0; i < e.parts.size(); ++i) {
        auto& p = e.parts[i];
        Frame left = 0, right = 0;
        if (i + 1 < e.parts.size() && p.end == e.parts[i + 1].begin && e.fadeMs) {
            auto& next = e.parts[i + 1];
            Frame width = e.fadeMs * (rate / 1000);
            auto before = std::min((p.end - p.begin) / 2, p.end - e.lanes[next.lane].begin);
            auto after = std::min((next.end - next.begin) / 2, e.lanes[p.lane].end - p.end);
            left = std::min(before, width / 2);
            right = std::min(after, width - left);
            left = std::min(before, width - right);
        }
        add(std::max(cursor, p.begin), p.end - left, p.lane);
        if (left + right)
            add(p.end - left, p.end + right, p.lane, e.parts[i + 1].lane);
        cursor = p.end + right;
    }
    stack->edit = std::move(e);
    auto sample = std::make_shared<Sample>();
    sample->takes = std::move(stack);
    return sample;
}
namespace {
auto firstSpan(const std::vector<TakeStack::Span>& spans, Frame from) {
    return std::upper_bound(spans.begin(), spans.end(), from,
                            [](Frame at, const auto& span) { return at < span.end; });
}
} // namespace
void TakeStack::read(Frame from, std::span<Stereo> dst) const {
    const Frame end = from + Frame(dst.size());
    std::fill(dst.begin(), dst.end(), Stereo{});
    for (auto s = firstSpan(spans, from); s != spans.end() && s->begin < end; ++s) {
        Frame a = std::max(s->begin, from), b = std::min(s->end, end);
        auto source = [&](int index) {
            auto& t = edit.lanes[index];
            return t.source->audio.data() + t.sourceAt(a);
        };
        const Stereo* x = source(s->lane);
        auto out = dst.data() + (a - from);
        if (s->blend < 0) {
            std::copy_n(x, b - a, out);
            continue;
        }
        const Stereo* y = source(s->blend);
        float scale = 1.f / float(s->end - s->begin);
        for (Frame f = a; f < b; ++f, ++x, ++y, ++out) {
            float v = (float(f - s->begin) + .5f) * scale;
            v = v * v * (3 - 2 * v);
            *out = {std::lerp(x->l, y->l, v), std::lerp(x->r, y->r, v)};
        }
    }
}
float TakeStack::peak(Frame from, Frame to) const {
    float value = 0;
    for (auto s = firstSpan(spans, from); s != spans.end() && s->begin < to; ++s) {
        for (int lane : {s->lane, s->blend})
            if (lane >= 0) {
                auto& t = edit.lanes[lane];
                value = std::max(value, t.source->peak(t.sourceAt(std::max(from, s->begin)),
                                                       t.sourceAt(std::min(to, s->end))));
            }
    }
    return value;
}
} // namespace fw
