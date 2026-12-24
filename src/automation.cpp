#include "core.h"

namespace fw {
namespace {
using Point = Automation::Point;
auto after(const Automation& lane, Frame frame) {
    return std::upper_bound(lane.points.cbegin(), lane.points.cend(), frame,
                            [](Frame f, const Point& p) { return f < p.frame; });
}
float interpolate(const Point& a, const Point& b, Frame frame, Automation::Shape shape) {
    if (shape == Automation::Hold || a.value == b.value)
        return a.value;
    float t = float(frame - a.frame) / float(b.frame - a.frame);
    if (shape == Automation::Smooth)
        t = t * t * (3.f - 2.f * t);
    return std::lerp(a.value, b.value, t);
}
} // namespace
int Automation::put(Frame frame, float value) {
    if (frame < 0 || frame > maxTime || !std::isfinite(value))
        fail("Invalid automation point");
    int index = int(after(*this, frame) - points.cbegin());
    if (index && points.at(index - 1).frame == frame) {
        points[index - 1].value = value;
        return index - 1;
    }
    points.insert(index, {frame, value});
    return index;
}
float Automation::at(Frame frame, float fallback) const {
    if (!active())
        return fallback;
    auto next = after(*this, frame);
    if (next == points.cbegin())
        return next->value;
    if (next == points.cend())
        return points.back().value;
    return interpolate(next[-1], *next, frame, shape);
}
void Automation::fill(Frame frame, std::span<float> output, float fallback) const {
    if (!active()) {
        std::fill(output.begin(), output.end(), fallback);
        return;
    }
    auto next = after(*this, frame);
    while (!output.empty()) {
        if (next == points.cend()) {
            std::fill(output.begin(), output.end(), points.back().value);
            return;
        }
        auto n = std::min<size_t>(output.size(), next->frame - frame);
        if (next == points.cbegin())
            std::fill_n(output.data(), n, next->value);
        else
            for (size_t i = 0; i < n; ++i)
                output[i] = interpolate(next[-1], *next, frame + Frame(i), shape);
        frame += Frame(n);
        output = output.subspan(n);
        ++next;
    }
}
bool Track::hasAutomation() const {
    return !volume.points.empty() || !balance.points.empty() ||
           std::any_of(rack.begin(), rack.end(), [](auto& s) { return !s.automation.empty(); });
}
Frame Project::automationEnd() const {
    Frame last = 0;
    auto visit = [&](const Automation& curve) {
        if (!curve.points.empty())
            last = std::max(last, curve.points.back().frame);
    };
    for (auto& track : tracks) {
        visit(track.volume);
        visit(track.balance);
        for (auto& slot : track.rack)
            for (auto& lane : slot.automation)
                visit(lane.curve);
    }
    return last;
}
void Slot::process(float* l, float* r, int n, const Context& ctx) const {
    if (automation.empty() || std::none_of(automation.begin(), automation.end(),
                                           [](auto& lane) { return lane.curve.active(); })) {
        unit->process(l, r, n, values, ctx);
        return;
    }
    if (desc.native()) {
        unit->process(
            l, r, n, values,
            {ctx.position, ctx.tempo, ctx.playing, ctx.keys, automation, ctx.sidechain, ctx.wetOnly});
        return;
    }
    // External adapters consume a single parameter set per call. Anchor each
    // update to the session clock so callback sizes cannot move a transition.
    auto& controls = unit->parameterScratch;
    if (controls.size() != values.size()) {
        unit->process(l, r, n, values, ctx);
        return;
    }
    std::copy(values.begin(), values.end(), controls.begin());
    constexpr Frame quantum = 64;
    int keyIndex = 0;
    for (int offset = 0; offset < n;) {
        Frame pos = ctx.position + (ctx.playing ? offset : 0);
        Frame end = pos + (n - offset);
        for (auto& lane : automation) {
            auto& curve = lane.curve;
            if (!curve.active())
                continue;
            auto next = after(curve, pos);
            float value;
            if (next == curve.points.cbegin())
                value = next->value;
            else if (next == curve.points.cend())
                value = curve.points.back().value;
            else {
                auto& prior = next[-1];
                Frame grid = pos - pos % quantum;
                value = interpolate(prior, *next, ctx.playing ? std::max(prior.frame, grid) : pos,
                                    curve.shape);
                if (curve.shape != Automation::Hold && prior.value != next->value)
                    end = std::min(end, grid + quantum);
            }
            if (next != curve.points.cend())
                end = std::min(end, next->frame);
            controls[lane.parameter] = value;
        }
        int count = ctx.playing ? int(end - pos) : n;
        Keys keys;
        while (keyIndex < ctx.keys.size && ctx.keys.events[keyIndex].at < offset + count) {
            auto event = ctx.keys.events[keyIndex++];
            event.at -= offset;
            keys.events[keys.size++] = event;
        }
        auto key = ctx.sidechain.empty() ? ctx.sidechain : ctx.sidechain.subspan(offset, count);
        unit->process(l + offset, r + offset, count, controls,
                      {pos, ctx.tempo, ctx.playing, keys, {}, key, ctx.wetOnly});
        offset += count;
    }
}
} // namespace fw
