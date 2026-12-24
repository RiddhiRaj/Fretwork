#include "core.h"
namespace fw {
void Tuner::listen(int input) {
    stop();
    float v;
    while (samples.pop(v)) {
    }
    channel = std::clamp(input, -maxInputs / 2, maxInputs - 1);
}
void Tuner::send(const Input* in, int n) {
    int ch = channel.load(std::memory_order_relaxed);
    if (ch == maxInputs)
        return;
    for (int i = 0; i < n; ++i) {
        sum += ch < 0 ? (in[i][-2 * ch - 2] + in[i][-2 * ch - 1]) * .5f : in[i][ch];
        if (++count == 4) {
            samples.push(sum * .25f);
            count = 0;
            sum = 0;
        }
    }
}
float Tuner::frequency() {
    // YIN cumulative mean-normalized difference, evaluated on the GUI thread.
    constexpr int size = 1200, span = 900, limit = 280;
    if (samples.size() < size)
        return -1;
    float wave[size];
    float v = 0;
    auto skip = samples.size() - size;
    for (size_t i = 0; i < skip; ++i)
        samples.pop(v);
    float energy = 0;
    for (auto& s : wave) {
        if (!samples.pop(s))
            return -1;
        energy += s * s;
    }
    if (energy < .000001f * size)
        return 0;
    float difference[limit + 1]{};
    float total = 0;
    for (int delay = 1; delay <= limit; ++delay) {
        float d = 0;
        for (int i = 0; i < span; ++i) {
            float delta = wave[i] - wave[i + delay];
            d += delta * delta;
        }
        total += d;
        difference[delay] = total > 0 ? d * delay / total : 1;
    }
    for (int i = 10; i < limit; ++i) {
        if (difference[i] > .15f || difference[i] > difference[i - 1] ||
            difference[i] > difference[i + 1])
            continue;
        float a = difference[i - 1], b = difference[i], c = difference[i + 1];
        float denom = 2 * (a + c - 2 * b);
        float lag = i + (denom > 0 ? (a - c) / denom : 0);
        return (rate / 4.f) / lag;
    }
    return 0;
}
} // namespace fw
