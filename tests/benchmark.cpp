#include "core.h"
#include <chrono>
#include <iostream>
using namespace fw;

int main() {
    constexpr int count = 4000, period = 128;
    std::cout << "128 frames at 48 kHz. Budget " << period * 1e6 / rate << " us. No drivers or GUI.\n";
    for (int tracks : {1, 16, 64}) {
        Project p;
        p.tracks.clear();
        for (int i = 0; i < tracks; ++i) {
            auto src = std::make_shared<Sample>();
            src->audio.resize(rate * 2);
            for (int j = 0; j < int(src->audio.size()); ++j) {
                float v = std::sin(2 * pi * (80 + i) * j / rate) * .01f;
                src->audio[j] = {v, -v};
            }
            Track t;
            Clip c;
            c.length = src->audio.size();
            c.sample = src;
            t.clips.push_back(c);
            t.rack.push_back(load(builtins()[1]));
            p.tracks.push_back(t);
        }
        Engine engine;
        engine.publish(p);
        engine.playing = true;
        Stereo out[period];
        std::vector<double> timings;
        timings.reserve(count);
        using Clock = std::chrono::steady_clock;
        double sum = 0;
        for (int i = 0; i < count + 200; ++i) {
            if (i % 700 == 0)
                engine.seek(0);
            auto start = Clock::now();
            engine.process(nullptr, out, period);
            auto stop = Clock::now();
            sum += out[60].l;
            if (i >= 200)
                timings.push_back(std::chrono::duration<double, std::micro>(stop - start).count());
        }
        std::sort(timings.begin(), timings.end());
        std::cout << tracks << " stereo tracks, one EQ each: median " << timings[count / 2]
                  << " us, p99 " << timings[count * 99 / 100] << " us, max " << timings.back()
                  << " us, checksum " << sum << "\n";
    }
}
