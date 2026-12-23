#include "vocal.h"
#include <QJsonArray>

namespace fw {
QString pitchLabel(int key) {
    static const QStringList names = {"C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"};
    return names[(key % 12 + 12) % 12] + QString::number(key / 12 - 1);
}
bool inScale(const VocalEdit& e, int pitch) {
    static constexpr std::array<unsigned, 5> masks{0xfff, 0xab5, 0x5ad, 0x295, 0x4a9};
    return masks.at(int(e.scale)) & (1u << ((pitch - e.key + 120) % 12));
}
float vocalTarget(const VocalEdit& e, const VocalNote& note) {
    if (note.bypass)
        return note.center;
    if (note.manual)
        return note.manual;
    int center = int(std::round(note.center)), best = center;
    float distance = 10;
    for (int p = center - 3; p <= center + 3; ++p)
        if (inScale(e, p) && std::abs(p - note.center) < distance) {
            distance = std::abs(p - note.center);
            best = p;
        }
    return float(best);
}
bool splitVocalNote(VocalEdit& e, int index, int at) {
    if (index < 0 || index >= int(e.notes.size()))
        return false;
    auto& a = e.notes[index];
    if (at - a.begin < 2 || a.end - at < 2 || !e.midi[at] || !e.midi[at - 1])
        return false;
    auto b = a;
    b.begin = a.end = at;
    a.center = noteCenter(e.midi, a.begin, a.end);
    b.center = noteCenter(e.midi, b.begin, b.end);
    e.notes.insert(e.notes.begin() + index + 1, b);
    return true;
}
bool mergeVocalNote(VocalEdit& e, int index) {
    if (index < 0 || index + 1 >= int(e.notes.size()))
        return false;
    auto& a = e.notes[index];
    auto& b = e.notes[index + 1];
    if (b.begin != a.end)
        return false;
    a.end = b.end;
    a.center = noteCenter(e.midi, a.begin, a.end);
    e.notes.erase(e.notes.begin() + index + 1);
    return true;
}
void retainVocalEdits(VocalEdit& fresh, const VocalEdit& previous) {
    fresh.key = previous.key;
    fresh.scale = previous.scale;
    fresh.strength = previous.strength;
    fresh.expression = previous.expression;
    fresh.glide = previous.glide;
    fresh.formant = previous.formant;
    // Anchor manual targets and bypass to the original source timeline. A new
    // detector may split one note into several or move the edge of a breath.
    const int shift = int(std::lround(double(previous.offset - fresh.offset) / pitchHop));
    size_t start = 0;
    std::vector<VocalNote> notes;
    for (auto detected : fresh.notes) {
        while (start < previous.notes.size() && previous.notes[start].end + shift <= detected.begin)
            ++start;
        int begin = detected.begin;
        auto add = [&](int end, float manual, bool bypass) {
            if (end <= begin)
                return;
            notes.push_back({begin, end, noteCenter(fresh.midi, begin, end), manual, bypass});
            begin = end;
        };
        for (size_t i = start; i < previous.notes.size(); ++i) {
            const auto& old = previous.notes[i];
            int left = old.begin + shift, right = std::min(detected.end, old.end + shift);
            if (left >= detected.end)
                break;
            if ((!old.manual && !old.bypass) || right - std::max(begin, left) < 2)
                continue;
            if (left - begin >= 2)
                add(left, 0, false);
            add(detected.end - right < 2 ? detected.end : right, old.manual, old.bypass);
        }
        add(detected.end, 0, false);
    }
    fresh.notes = std::move(notes);
}
std::vector<float> vocalCurve(const VocalEdit& e) {
    std::vector<float> result(e.midi.size());
    for (auto& n : e.notes)
        if (!n.bypass) {
            float delta = vocalTarget(e, n) - n.center;
            for (int i = n.begin; i < n.end; ++i) {
                float pitch = e.midi[i];
                if (!pitch)
                    continue;
                float shift = delta + (n.center - pitch) * (1 - e.expression * .01f);
                result[i] = pitch + std::clamp(shift, -12.f, 12.f) * (e.strength * .01f);
            }
        }
    // Smooth the correction, not the singer's melody. Never glide across a breath.
    if (e.glide > 0) {
        float decay = std::exp(-25.f / e.glide);
        auto slew = [&](int k, int prev) {
            if (!result[k] || !result[prev])
                return;
            float a = result[k] - e.midi[k], b = result[prev] - e.midi[prev];
            result[k] = e.midi[k] + std::lerp(a, b, decay);
        };
        for (int i = 1; i < int(result.size()); ++i)
            slew(i, i - 1);
        for (int i = int(result.size()) - 2; i >= 0; --i)
            slew(i, i + 1);
    }
    return result;
}
namespace {
double period(double pitch) {
    return rate / 440. * std::exp2((69. - pitch) / 12.);
}
struct Contour {
    const std::vector<float>& pitch;
    int first, last;
    double operator()(double at) const {
        double tick = std::clamp(at / pitchHop - .5, double(first), double(last - 1));
        int i = int(tick);
        return period(std::lerp(double(pitch[i]), double(pitch[std::min(i + 1, last - 1)]), tick - i));
    }
    double next(double at) const { return at + (*this)(at + .5 * (*this)(at)); }
};
Stereo read(std::span<const Stereo> audio, double pos) {
    pos = std::clamp(pos, 0., double(audio.size() - 1));
    int i = int(pos);
    float f = float(pos - i);
    auto a = audio[std::max(0, i - 1)], b = audio[i], c = audio[std::min(i + 1, int(audio.size() - 1))],
         d = audio[std::min(i + 2, int(audio.size() - 1))];
    auto hermite = [&](float p, float q, float r, float s) {
        return q + .5f * f * (r - p + f * ((2 * p - 5 * q + 4 * r - s) + f * (3 * (q - r) + s - p)));
    };
    return {hermite(a.l, b.l, c.l, d.l), hermite(a.r, b.r, c.r, d.r)};
}
// Pitch-synchronous overlap-add. Match each output pulse to the nearest input
// pulse. Both channels share pulse positions and the same complementary windows.
void resynthesize(std::span<const Stereo> dry, std::vector<Stereo>& audio, const Contour& src,
                  const Contour& dst, double formant, VocalJob* job) {
    const int from = src.first * pitchHop, to = std::min(int(dry.size()), src.last * pitchHop);
    if (to - from < 2)
        return;
    int anchor = from;
    float loudest = 0;
    for (int i = from; i < std::min(to, from + int(src(from))); ++i) {
        float energy = std::abs(dry[i].l) + std::abs(dry[i].r);
        if (energy > loudest) {
            loudest = energy;
            anchor = i;
        }
    }
    double source = anchor - 3 * src(from), following = src.next(source);
    auto nearest = [&](double position) {
        while (position > (source + following) * .5) {
            source = following;
            following = src.next(source);
        }
        return source;
    };
    auto edge =
        std::max(1, std::min((to - from) / 3, int(std::max({.008 * rate, src(from), src(to)}))));
    double a = anchor - 3 * dst(from);
    // A downward shift can make the first target interval wider than the input period.
    if (a > from)
        a = from;
    double inputA = nearest(a);
    for (; a < to;) {
        if (job && job->cancelled)
            return;
        double b = dst.next(a), inputB = nearest(b);
        int begin = std::max(int(std::ceil(a)), from), end = std::min(int(std::ceil(b)), to);
        double step = 1. / (b - a);
        for (int k = begin; k < end; ++k) {
            float blend = .5f - .5f * std::cos(pi * float((k - a) * step));
            auto x = read(dry, inputA + (k - a) * formant), y = read(dry, inputB + (k - b) * formant);
            float wet = std::min({1.f, float(k - from) / edge, float(to - 1 - k) / edge});
            wet = wet * wet * (3 - 2 * wet);
            audio[k] = {std::lerp(dry[k].l, std::lerp(x.l, y.l, blend), wet),
                        std::lerp(dry[k].r, std::lerp(x.r, y.r, blend), wet)};
        }
        a = b;
        inputA = inputB;
    }
}
} // namespace
std::shared_ptr<const VocalLayer> renderVoice(const Sample& sample, const VocalEdit& e, VocalJob* job) {
    if (e.offset < 0 || e.length < 1 || e.offset > sample.frames() - e.length ||
        Frame(e.midi.size()) != (e.length + pitchHop - 1) / pitchHop)
        fail("Invalid vocal region");
    if (job && job->cancelled)
        return {};
    auto result = std::make_shared<VocalLayer>();
    result->edit = e;
    std::vector<Stereo> storage;
    auto dry = sample.region(e.offset, e.length, storage);
    result->audio.assign(dry.begin(), dry.end());
    auto tuned = vocalCurve(e);
    const double color = std::exp2(e.formant / 1200.);
    for (int i = 0; i < int(tuned.size());) {
        if (job && job->cancelled)
            return {};
        if (!tuned[i]) {
            ++i;
            continue;
        }
        int start = i;
        bool shifted = e.formant != 0;
        while (i < int(tuned.size()) && tuned[i]) {
            shifted |= std::abs(tuned[i] - e.midi[i]) > 1e-4f;
            ++i;
        }
        if (shifted)
            resynthesize(dry, result->audio, {e.midi, start, i}, {tuned, start, i}, color, job);
    }
    return result;
}

QJsonObject writeVocal(const VocalEdit& e) {
    QJsonArray contour, notes;
    for (float v : e.midi)
        contour.append(qRound(v * 1000));
    for (auto& n : e.notes)
        notes.append(QJsonArray{n.begin, n.end, n.center, n.manual, n.bypass});
    return {{"detector", e.model == PitchModel::Full ? "full" : "tiny"},
            {"offset", double(e.offset)},
            {"length", double(e.length)},
            {"pitchMilli", contour},
            {"notes", notes},
            {"key", e.key},
            {"scale", int(e.scale)},
            {"strength", e.strength},
            {"expression", e.expression},
            {"glide", e.glide},
            {"formant", e.formant}};
}
VocalEdit readVocal(const QJsonObject& obj, Frame sourceFrames) {
    auto integer = [](QJsonValue v, int lo, int hi) {
        int n = v.toInt(lo - 1);
        if (n < lo || n > hi)
            fail("Invalid vocal edit");
        return n;
    };
    VocalEdit e;
    // Only provenance. Reading a session must never start an optional detector.
    if (obj["detector"].toString() == "full")
        e.model = PitchModel::Full;
    e.offset = integer(obj["offset"], 0, int(sourceFrames));
    e.length = integer(obj["length"], 1, int(sourceFrames - e.offset));
    e.key = integer(obj["key"], 0, 11);
    e.scale = Scale(integer(obj["scale"], 0, 4));
    e.strength = integer(obj["strength"], 0, 100);
    e.expression = integer(obj["expression"], 0, 100);
    e.glide = integer(obj["glide"], 0, 200);
    e.formant = integer(obj["formant"], -300, 300);
    auto pitches = obj["pitchMilli"].toArray();
    if (pitches.size() != (e.length + pitchHop - 1) / pitchHop)
        fail("Wrong vocal contour length");
    for (auto v : pitches) {
        int n = integer(v, 0, 100000);
        if (n && n < 20000)
            fail("Invalid vocal pitch");
        e.midi.push_back(n / 1000.f);
    }
    int prev = 0;
    for (auto row : obj["notes"].toArray()) {
        auto a = row.toArray();
        if (a.size() != 5 || !a[4].isBool())
            fail("Invalid vocal note");
        int begin = integer(a[0], prev, pitches.size() - 1),
            end = integer(a[1], begin + 1, pitches.size());
        float center = a[2].toDouble(-1), manual = a[3].toDouble(-1);
        if (center < 20 || center > 100 || (manual != 0 && (manual < 16 || manual > 110)))
            fail("Invalid vocal target");
        for (int j = begin; j < end; ++j)
            if (!e.midi[j])
                fail("Vocal note crosses unvoiced audio");
        e.notes.push_back({begin, end, center, manual, a[4].toBool()});
        prev = end;
    }
    if (e.notes.empty())
        fail("Vocal edit has no notes");
    return e;
}
} // namespace fw
