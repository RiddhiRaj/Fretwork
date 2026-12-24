#include "comp.h"
#include <QCoreApplication>
#include <chrono>
#include <iostream>
using namespace fw;

struct LookaheadFixture final : Plugin {
    std::array<Stereo, 347> fifo{};
    int head = 0;
    LookaheadFixture() { latency = fifo.size(); }
    void reset() override {
        head = 0;
        fifo.fill({});
    }
    void process(float* l, float* r, int n, std::span<const float>, const Context&) override {
        for (int i = 0; i < n; ++i) {
            std::swap(fifo[head].l, l[i]);
            std::swap(fifo[head].r, r[i]);
            if (++head == int(fifo.size()))
                head = 0;
        }
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    bool isolated = false;
    constexpr int count = 4000, period = 128;
    bool comp = false, automation = false, routing = false;
    for (int i = 1; i < argc; ++i) {
        if (QByteArray(argv[i]) == "--isolated")
            isolated = true;
        else if (QByteArray(argv[i]) == "--comp")
            comp = true;
        else if (QByteArray(argv[i]) == "--automation")
            automation = true;
        else if (QByteArray(argv[i]) == "--routing")
            routing = true;
        else
            return 2;
    }
    std::cout << "128 frames at 48 kHz. Budget " << period * 1e6 / rate << " us. No drivers or GUI.\n";
    if (isolated)
        std::cout << "One isolated VST3 gain fixture.\n";
    if (comp)
        std::cout << "Four takes per track, 16 sections with synchronized 8 ms crossfades.\n";
    if (automation)
        std::cout << "Three active lanes per track for volume, pan and EQ treble.\n";
    if (routing)
        std::cout << "One group bus with keyed compression, a shared room, pre/post sends and 347 "
                     "samples of plug-in latency.\n";
    for (int tracks : {1, 16, 64}) {
        Project p;
        p.tracks.clear();
        for (int i = 0; i < tracks; ++i) {
            auto src = std::make_shared<Sample>();
            src->audio.resize(rate * 2 * (comp ? 4 : 1));
            for (int j = 0; j < int(src->audio.size()); ++j) {
                float v = std::sin(2 * pi * (80 + i) * j / rate) * .01f;
                src->audio[j] = {v, -v};
            }
            Track t;
            Clip c;
            c.length = rate * 2;
            c.sample = src;
            if (comp) {
                CompEdit e;
                e.length = c.length;
                for (int lane = 0; lane < 4; ++lane)
                    e.lanes.push_back({QString::number(lane), src, lane * e.length, 0, e.length});
                for (int j = 0; j < 16; ++j)
                    chooseTake(e, j % 4, j * e.length / 16, (j + 1) * e.length / 16);
                c.sample = compSample(std::move(e));
            }
            t.clips.push_back(c);
            t.rack.push_back(load(builtins()[1]));
            if (automation) {
                Automation treble;
                treble.shape = Automation::Smooth;
                for (int j = 0; j <= 16; ++j) {
                    Frame at = j * c.length / 16;
                    t.volume.put(at, j % 2 ? -9.f : -1.f);
                    t.balance.put(at, j % 2 ? -.7f : .7f);
                    treble.put(at, j % 2 ? .3f : .72f);
                }
                t.rack[0].automation.push_back({2, treble, "Treble"});
            }
            p.tracks.push_back(t);
        }
        if (routing) {
            auto fx = builtins();
            Track group, room;
            group.voice = Voice::Bus;
            group.rack = {load(fx[3])};
            group.rack.front().sidechain = 0;
            room.voice = Voice::Return;
            room.rack = {load(fx[5])};
            Slot delay;
            delay.unit = std::make_shared<LookaheadFixture>();
            p.tracks[0].rack.push_back(delay);
            for (int i = 0; i < tracks; ++i) {
                p.tracks[i].output = tracks;
                p.tracks[i].sends.push_back({tracks + 1, -12, i % 2 == 0});
            }
            p.tracks.push_back(std::move(group));
            p.tracks.push_back(std::move(room));
        }
        std::shared_ptr<Plugin> worker;
        if (isolated) {
            auto slot = load(scanFile(app.applicationDirPath() + "/gain_vst.vst3").at(0));
            slot.values[0] = 1;
            worker = slot.unit;
            p.tracks[routing ? tracks : 0].rack.push_back(std::move(slot));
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
        if (worker && worker->failed)
            fail("Isolated benchmark processor failed");
        std::sort(timings.begin(), timings.end());
        std::cout << tracks << " stereo tracks, one EQ each: median " << timings[count / 2]
                  << " us, p99 " << timings[count * 99 / 100] << " us, max " << timings.back()
                  << " us, checksum " << sum << "\n";
    }
}
