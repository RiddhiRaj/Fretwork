#include "core.h"

namespace fw {
namespace {
class Builtin final : public Plugin {
    enum Mode { Amp, Eq, Gate, Comp, Echo, Room } mode;
    float low[2]{}, high[2]{}, env = 0, smooth = 0;
    std::vector<Stereo> delay;
    int head = 0;

  public:
    explicit Builtin(const QString& id) {
        name = id;
        acceptsSidechain = id == "Compressor" || id == "Noise gate";
        if (id == "Overdrive") {
            mode = Amp;
            params = {{"Drive", .29f}, {"Tone", .57f}, {"Output", .54f}, {"Mix", .8f}};
        } else if (id == "Tone stack") {
            mode = Eq;
            params = {{"Bass", .5f}, {"Middle", .5f}, {"Treble", .5f}};
        } else if (id == "Noise gate") {
            mode = Gate;
            params = {{"Threshold", .3f}, {"Release", .4f}};
        } else if (id == "Compressor") {
            mode = Comp;
            params = {{"Threshold", .54f}, {"Ratio", .25f}, {"Make-up", .17f}};
        } else if (id == "Tape delay") {
            mode = Echo;
            params = {{"Time", .36f}, {"Feedback", .37f}, {"Mix", .25f}};
            delay.resize(rate);
        } else if (id == "Room") {
            mode = Room;
            params = {{"Decay", .49f}, {"Damping", .38f}, {"Mix", .22f}};
            delay.resize(4096);
        } else
            fail("Unknown built-in effect");
    }
    void reset() override {
        low[0] = low[1] = high[0] = high[1] = env = smooth = 0;
        // Reset in constant time. Ignore all history before this sample.
        head = 0;
        filled = 0;
    }
    int filled = 0;
    void process(float* l, float* r, int n, std::span<const float> p, const Context& ctx) override {
        if (ctx.automation.empty()) {
            run<false>(l, r, n, p, nullptr, false, ctx);
            return;
        }
        alignas(64) float curves[4][block];
        bool sweepTime = false;
        for (size_t j = 0; j < p.size(); ++j)
            std::fill_n(curves[j], n, p[j]);
        for (auto& lane : ctx.automation) {
            int j = lane.parameter;
            if (j == 0 && lane.curve.active())
                sweepTime = true;
            if (ctx.playing)
                lane.curve.fill(ctx.position, {curves[j], size_t(n)}, p[j]);
            else
                std::fill_n(curves[j], n, lane.curve.at(ctx.position, p[j]));
        }
        run<true>(l, r, n, p, curves, sweepTime, ctx);
    }
    template <bool automated>
    void run(float* l, float* r, int n, std::span<const float> p, const float (*curves)[block],
             bool sweepTime, const Context& ctx) {
        float a = p[0], b = p[1], c = p.size() > 2 ? p[2] : 0, mix = p.size() > 3 ? p[3] : 0;
        float bass = amp(30 * a - 15), mid = amp(30 * b - 15), treble = amp(30 * c - 15);
        float threshold = amp(mode == Gate ? (-59 + 54 * a) : (-42 + 42 * a));
        float release = 1 / (rate * (.015f + b * .25f));
        for (int i = 0; i < n; ++i) {
            if constexpr (automated) {
                a = curves[0][i];
                b = curves[1][i];
                if (p.size() > 2)
                    c = curves[2][i];
                if (mode == Amp)
                    mix = curves[3][i];
                if (mode == Eq) {
                    bass = amp(30 * a - 15);
                    mid = amp(30 * b - 15);
                    treble = amp(30 * c - 15);
                } else if (mode == Gate || mode == Comp) {
                    threshold = amp(mode == Gate ? (-59 + 54 * a) : (-42 + 42 * a));
                    release = 1 / (rate * (.015f + b * .25f));
                }
            }
            float x = l[i], y = r[i];
            switch (mode) {
            case Amp:
            case Eq:
                for (int ch = 0; ch < 2; ++ch) {
                    float& v = ch ? y : x;
                    low[ch] += .026f * (v - low[ch]);
                    if (mode == Amp) {
                        float clip = std::tanh((v - .78f * low[ch]) * (1 + 45 * a * a));
                        high[ch] += (.09f + .62f * b) * (clip - high[ch]);
                        v += mix * (c * high[ch] - v);
                    } else {
                        high[ch] += .33f * (v - high[ch]);
                        v = low[ch] * bass + (high[ch] - low[ch]) * mid + (v - high[ch]) * treble;
                    }
                }
                break;
            case Gate:
            case Comp: {
                auto key = ctx.sidechain.empty() ? Stereo{x, y} : ctx.sidechain[i];
                float level = std::max(std::abs(key.l), std::abs(key.r));
                env += ((level > env) ? .1f : release) * (level - env);
                float g;
                if (mode == Gate) {
                    smooth += (env > threshold ? .015f : release * 2) *
                              ((env > threshold ? 1.f : 0.f) - smooth);
                    g = smooth;
                } else {
                    g = amp(15 * c);
                    if (env > threshold)
                        g *= std::pow(threshold / env, 1 - 1 / (1 + 11 * b));
                }
                x *= g;
                y *= g;
                break;
            }
            case Echo:
            case Room: {
                auto tap = [&](int samples) {
                    return samples > filled
                               ? Stereo{}
                               : delay[(head + int(delay.size()) - samples) % delay.size()];
                };
                if (mode == Echo) {
                    float samples = 40000 * a;
                    int time = 2400 + int(samples);
                    auto z = tap(time);
                    if constexpr (automated) {
                        // A fractional tap avoids integer jumps when sweeping delay time.
                        if (sweepTime) {
                            auto next = tap(time + 1);
                            float fraction = samples - int(samples);
                            z = {std::lerp(z.l, next.l, fraction), std::lerp(z.r, next.r, fraction)};
                        }
                    }
                    delay[head] = {x + z.r * b * .88f, y + z.l * b * .88f};
                    x = (ctx.wetOnly ? 0 : x) + z.l * c;
                    y = (ctx.wetOnly ? 0 : y) + z.r * c;
                } else {
                    auto m = tap(1799), s = tap(2251), u = tap(3079), v = tap(3539);
                    float dl = .5f * (m.l + s.r + u.l - v.r);
                    float dr = .5f * (m.r - s.l + u.r + v.l);
                    low[0] += (1 - b * .94f) * (dl - low[0]);
                    low[1] += (1 - b * .94f) * (dr - low[1]);
                    float g = .15f + .32f * a;
                    delay[head] = {x + g * low[0], y + g * low[1]};
                    x = (ctx.wetOnly ? 0 : x) + c * dl;
                    y = (ctx.wetOnly ? 0 : y) + c * dr;
                }
                head = (head + 1) % delay.size();
                if (filled < int(delay.size()))
                    ++filled;
                break;
            }
            }
            l[i] = x;
            r[i] = y;
        }
    }
};
} // namespace
std::shared_ptr<Plugin> makeBuiltin(const QString& id) {
    return std::make_shared<Builtin>(id);
}
std::vector<Descriptor> builtins() {
    std::vector<Descriptor> list;
    for (auto id : {"Overdrive", "Tone stack", "Noise gate", "Compressor", "Tape delay", "Room"})
        list.push_back({"Built-in", {}, id, id});
    return list;
}
} // namespace fw
