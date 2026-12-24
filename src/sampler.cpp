#include "core.h"
namespace fw {
namespace {
double speed(const Pad& pad, int pitch, bool drum) {
    return std::exp2((pad.tune + (drum ? 0 : pitch - pad.root)) / 12.);
}
} // namespace
Frame Pad::duration(int pitch, bool drum) const {
    if (!sample)
        return 0;
    auto last = end ? end : sample->frames();
    if (first < 0 || last <= first || last > Frame(sample->audio.size()))
        return 0;
    return std::min<Frame>(maxTime, std::ceil((last - first) / speed(*this, pitch, drum)));
}
void Pad::play(const Note& note, Frame off, int n, float* l, float* r, bool drum) const {
    auto length = duration(note.pitch, drum);
    if (!drum)
        length = std::min(length, note.length);
    if (off >= length || off < 0)
        return;
    const auto last = end ? end : sample->frames();
    double ratio = speed(*this, note.pitch, drum);
    const float gain = amp(db) * note.velocity;
    n = int(std::min<Frame>(n, length - off));
    for (int i = 0; i < n; ++i) {
        double position = (off + i) * ratio;
        Frame base = std::min<Frame>(Frame(position), last - first - 1);
        float mix = float(position - base);
        Frame a = reverse ? last - 1 - base : first + base;
        Frame b = reverse ? std::max(a - 1, first) : std::min(a + 1, last - 1);
        auto x = sample->audio[a], y = sample->audio[b];
        float g = drum ? gain : gain * std::min(1.f, (length - off - i) / 128.f);
        l[i] += g * (x.l + (y.l - x.l) * mix);
        r[i] += g * (x.r + (y.r - x.r) * mix);
    }
}
} // namespace fw
