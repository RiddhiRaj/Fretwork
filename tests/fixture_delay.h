#pragma once
#include <algorithm>

// The same test module builds as either a basic gain or a stereo processor
// with an auxiliary input and a non-block-aligned processing delay.
struct FixtureDelay {
#ifdef TEST_ROUTED
    static constexpr int frames = 73;
#else
    static constexpr int frames = 0;
#endif
    static constexpr int buses = frames ? 2 : 1;
    float samples[2][frames ? frames : 1]{};
    int head[2]{};
    float tick(int ch, float main, float key) {
        if (!frames)
            return main;
        float value = main + .25f * key;
        std::swap(value, samples[ch][head[ch]]);
        if (++head[ch] == frames)
            head[ch] = 0;
        return value;
    }
};
