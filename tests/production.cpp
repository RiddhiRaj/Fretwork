#include "routing.h"
#include "warp.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>
using namespace fw;
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Production line %1  ").arg(__LINE__) + #x);                                  \
    } while (false)
static bool near(float x, float y) {
    return std::abs(x - y) < .00001f;
}
void warping(QTemporaryDir& dir) {
    auto s = std::make_shared<Sample>();
    s->audio.resize(rate * 2);
    for (int i = 0; i < rate * 2; ++i) {
        float x = .15f * std::sin(2 * pi * 440. * i / rate);
        s->audio[i] = {x, x};
    }
    s->index();
    Warp w{s, {{0, 0}, {rate * 2, rate * 3}}};
    auto a = stretch(w);
    CHECK(a->frames() == 3 * rate);
    int crossings = 0;
    for (int i = rate; i < 2 * rate; ++i) {
        auto v = a->audio[i];
        CHECK(near(v.l, v.r));
        if (v.l > 0 && a->audio[i - 1].l <= 0)
            ++crossings;
    }
    std::cout << "R3 reference crossings " << crossings << std::endl;
    CHECK(std::abs(crossings - 440) <= 2);
    CHECK(!stretch(w, [](double) { return false; }));
    w.markers.back().second = rate;
    auto shortClip = stretch(w);
    CHECK(shortClip->frames() == rate);
    w.markers = {{0, 0}, {12000, 16000}, {30000, 28000}, {rate, 31000}, {2 * rate, 72000}};
    CHECK(stretch(w)->frames() == 72000);
    for (auto& v : s->audio)
        v = {};
    for (int i = 0; i < 1500; ++i)
        s->audio[rate + i] = {.5f * std::sin(.1f * i), 0};
    s->index();
    w.markers = {{0, 0}, {rate, rate * 3 / 2}, {rate * 2, rate * 2}};
    auto b = stretch(w);
    double weight = 0, center = 0;
    for (int i = 0; i < rate * 2; ++i) {
        double x = b->audio[i].l;
        weight += x * x;
        center += i * x * x;
    }
    std::cout << "Marker centroid at " << center / weight << std::endl;
    CHECK(weight > 1 && std::abs(center / weight - rate * 1.5) < 2600);
    Project p;
    Clip c;
    c.sample = b;
    c.length = b->frames();
    c.warp = std::make_shared<Warp>(w);
    p.tracks[0].clips.push_back(c);
    QString path = dir.filePath("warp.fret");
    writeProject(p, path);
    QStringList warnings;
    auto restored = readProject(path, false, warnings);
    auto& out = restored.tracks[0].clips[0];
    CHECK(out.warp && warpSource(out).markers == w.markers);
    CHECK(out.warp->source->frames() == 2 * rate &&
          near(out.sample->audio[72300].l, b->audio[72300].l));
    w.markers[1].second = rate * 2;
    bool rejected = false;
    try {
        stretch(w);
    } catch (...) {
        rejected = true;
    }
    CHECK(rejected);
}
void multi(QTemporaryDir& dir) {
    Project p;
    p.tracks.resize(4);
    p.tracks[3].input = -4;
    CHECK(p.tracks[3].inputsNeeded() == 8);
    p.tracks[1].input = 1;
    p.tracks[2].input = -1;
    Recorder group(dir.filePath("mono1.wav"), 0, 133);
    for (int i = 1; i < 4; ++i)
        group.linked.push_back(
            std::make_unique<Recorder>(dir.filePath(QString::number(i) + ".wav"), i, 133));
    Engine e;
    e.publish(p);
    e.startTake(group);
    Input in[257]{};
    Stereo out[257]{};
    for (int i = 0; i < 257; ++i) {
        in[i][0] = .001f * i;
        in[i][1] = -.002f * i;
        in[i][6] = .003f * i;
        in[i][7] = -.0015f * i;
    }
    for (int i = 0; i < 23; ++i)
        e.process(in, out, 257);
    e.stopTake();
    group.finish();
    CHECK(!group.failed && group.frames == 257 * 23);
    auto x = readAudio(group.path), y = readAudio(group.linked[0]->path),
         z = readAudio(group.linked[1]->path);
    auto last = readAudio(group.linked[2]->path);
    auto file = dir.filePath("inputs.fret");
    writeProject(p, file);
    QStringList warnings;
    CHECK(readProject(file, false, warnings).tracks.back().input == -4);
    for (int i = 0; i < 257 * 23; ++i) {
        CHECK(near(last->audio[i].l, in[i % 257][6]) && near(last->audio[i].r, in[i % 257][7]));
        CHECK(near(x->audio[i].r, in[i % 257][0]) && near(y->audio[i].l, in[i % 257][1]));
        CHECK(near(z->audio[i].l, x->audio[i].l) && near(z->audio[i].r, y->audio[i].r));
    }
}
void shortTap() {
    struct Capture final : Plugin {
        bool down = false;
        int count = 0;
        void process(float*, float*, int, std::span<const float>, const Context& ctx) override {
            for (int i = 0; i < ctx.keys.size; ++i) {
                const auto& key = ctx.keys.events[i];
                if (key.pitch == 60) {
                    ++count;
                    down = key.down;
                }
            }
        }
    };
    auto probe = std::make_shared<Capture>();
    probe->instrument = true;
    Project project;
    auto& t = project.tracks[0];
    t.voice = Voice::Keys;
    t.rack.emplace_back().unit = probe;
    Engine engine;
    engine.publish(project);
    engine.targetMidi(0);
    Stereo output[128];
    engine.midi.send(60, .9f);
    engine.midi.send(60, 0);
    engine.process(nullptr, output, 128);
    CHECK(probe->count == 2 && !probe->down);
    engine.midi.send(60, .9f);
    engine.midi.send(60, 0);
    engine.midi.send(60, .5f);
    engine.process(nullptr, output, 128);
    CHECK(probe->count == 5 && probe->down);
    engine.midi.panic = true;
    engine.process(nullptr, output, 128);
    CHECK(probe->count == 6 && !probe->down);
}
void pads(QTemporaryDir& dir) {
    Project p;
    p.master = 0;
    auto& t = p.tracks.front();
    t.voice = Voice::Drums;
    auto bank = std::make_shared<PadBank>();
    auto pcm = std::make_shared<Sample>();
    for (int i = 0; i < 1000; ++i)
        pcm->audio.push_back({i * .0008f, -i * .0004f});
    pcm->index();
    t.pads = bank;
    auto& pad = (*bank)[0];
    pad.sample = pcm;
    pad.first = 10;
    pad.end = 511;
    pad.reverse = true;
    Clip c;
    c.length = 1400;
    c.notes = {{100, 10, 36, .5f}};
    t.clips = {c};
    auto path = dir.filePath("rack.fret");
    writeProject(p, path);
    QStringList warnings;
    auto saved = readProject(path, false, warnings);
    Engine e;
    e.publish(saved);
    e.playing = true;
    Stereo out[1400]{};
    for (int i = 0; i < 1400; i += 37)
        e.process(nullptr, out + i, std::min(37, 1400 - i));
    CHECK(near(out[100].l, .204f) && near(out[600].l, .004f) && near(out[601].l, 0));
    e.playing = false;
    e.targetMidi(0);
    e.midi.send(36, 1);
    e.process(nullptr, out, 128);
    CHECK(near(out[0].l, .408f));
    e.midi.send(36, 0);
    e.process(nullptr, out, 32);
    CHECK(near(out[0].l, .0008f * 382));
    e.midi.panic = true;
    e.process(nullptr, out, 128);
    CHECK(near(out[0].l, 0));
    t.voice = Voice::Sampler;
    pad.reverse = false;
    e.publish(p);
    e.midi.send(72, 1);
    e.process(nullptr, out, 512);
    CHECK(near(out[3].l, .0008f * 16) && near(out[251].r, 0));
}
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir dir;
        CHECK(dir.isValid());
        multi(dir);
        shortTap();
        pads(dir);
        warping(dir);
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
