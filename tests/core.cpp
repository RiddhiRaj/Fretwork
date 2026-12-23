#include "core.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <iostream>
#include <set>
#include <sndfile/sndfile.h>
#include <thread>

using namespace fw;
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Check failed on line %1: ").arg(__LINE__) + #x);                             \
    } while (false)
static bool near(float lhs, float rhs) {
    return std::abs(lhs - rhs) < 1e-5;
}
static Project audio() {
    auto sample = std::make_shared<Sample>();
    for (int i = 0; i < 2000; ++i)
        sample->audio.push_back({.0002f * i, -.0001f * i});
    sample->index();
    Clip c;
    c.sample = sample;
    c.length = 2000;
    c.name = "Ramp";
    Project p;
    p.master = 0;
    p.tracks[0].clips.push_back(c);
    return p;
}
static void mixing() {
    auto p = audio();
    Stereo out[1024]{};
    render(p, 100, block, nullptr, out, true, false, true);
    CHECK(near(out[0].l, .02f) && near(out[200].r, -.03f));
    p.tracks.push_back(p.tracks[0]);
    p.tracks[1].pan = -1;
    render(p, 100, block, nullptr, out, true, false, false);
    CHECK(near(out[0].l, .04f) && near(out[0].r, -.01f));
    p.tracks[1].solo = true;
    render(p, 100, block, nullptr, out, true, false, false);
    CHECK(near(out[0].l, .02f) && near(out[0].r, 0));
    p.tracks[1].mute = true;
    render(p, 100, block, nullptr, out, true, false, false);
    CHECK(out[200].l == 0);
    p.tracks.pop_back();
    auto& t = p.tracks.front();
    splitClip(t, 0, 300);
    CHECK(t.clips.size() == 2 && t.clips[1].offset == 300);
    render(p, 299, block, nullptr, out, true, false, false);
    CHECK(near(out[1].l, .06f) && near(out[2].r, -.0301f));
    t.clips[1].fadeIn = 40;
    render(p, 300, 100, nullptr, out, true, false, false);
    CHECK(out[0].l == 0 && near(out[20].l, .032f));
    p.loop = true;
    p.left = 110;
    p.right = 180;
    Engine e;
    e.publish(p);
    e.seek(165);
    e.playing = true;
    e.process(nullptr, out, 999);
    CHECK(near(out[15].l, .022f));
    CHECK(near(out[85].l, .022f));
    CHECK(e.position == 110 + (165 - 110 + 999) % 70);
    e.park();
    e.process(nullptr, out, 512);
    CHECK(out[0].l == 0);
    e.resume();
    e.playing = false;
    e.process(nullptr, out, 512);
    CHECK(out[0].l == 0);
    std::atomic<bool> stop = false;
    e.playing = true;
    std::thread callback([&] {
        while (!stop)
            e.process(nullptr, out, 128);
    });
    for (int i = 0; i < 5000; ++i) {
        t.pan = float(i % 100) / 100;
        e.publish(p);
    }
    stop = true;
    callback.join();
    e.collect();
}
static void recording(const QTemporaryDir& dir) {
    Project p;
    auto& t = p.tracks.front();
    t.input = 1;
    t.monitor = true;
    t.db = -12;
    t.rack.push_back(load(builtins().front()));
    Recorder take(dir.filePath("take.wav"), 0, 350);
    Engine e;
    e.publish(p);
    e.startTake(take);
    Input in[128]{};
    Stereo out[128]{};
    for (int i = 0; i < 128; ++i)
        in[i][1] = i * .003f;
    t.armed = true;
    e.publish(p);
    for (int i = 0; i < 400; ++i)
        e.process(in, out, 128);
    CHECK(near(e.meters.tracks[0], in[127][1]));
    CHECK(!near(out[54].l, in[54][1]));
    e.stopTake();
    take.finish();
    CHECK(!take.failed && take.frames == 51200);
    auto captured = readAudio(take.path);
    CHECK(captured->audio.size() == 51200);
    for (int i = 0; i < 51200; ++i) {
        CHECK(near(captured->audio[i].l, in[i % 128][1]));
        CHECK(near(captured->audio[i].r, in[i % 128][1]));
    }
    bool threw = false;
    try {
        Recorder duplicate(take.path, 0, 0);
    } catch (...) {
        threw = true;
    }
    CHECK(threw);
}
static void tuning() {
    Tuner tuner;
    tuner.listen(1);
    Input input[4800]{};
    for (float hz : {82.407f, 110.f, 146.83f, 196.f, 246.94f, 329.63f, 440.f}) {
        for (int i = 0; i < 4800; ++i)
            input[i][1] =
                .25f * std::sin(i * 2 * pi * hz / rate) + .07f * std::sin(i * 4 * pi * hz / rate);
        tuner.send(input, 4800);
        float detected = tuner.frequency();
        CHECK(std::abs(1200 * std::log2(detected / hz)) < 2);
    }
    tuner.listen(0);
    tuner.send(input, 4800);
    CHECK(tuner.frequency() == 0);
    Project p;
    p.tracks[0].voice = Voice::Bass;
    Clip c;
    c.start = rate;
    c.length = rate;
    c.notes.push_back({12000, 6000, 50, .7f});
    p.tracks[0].clips.push_back(c);
    p.setTempo(60);
    CHECK(p.tracks[0].clips[0].start == 2 * rate);
    CHECK(p.tracks[0].clips[0].notes[0].length == 12000);
}
static void midi(const QTemporaryDir& dir) {
    auto midi = dir.filePath("notes.mid");
    auto p = demo();
    writeMidi(p, midi);
    auto tracks = readMidi(midi, p.beat(), 1024);
    CHECK(tracks.size() == 2);
    CHECK(tracks[0].clips[0].notes.size() == 40 && tracks[1].clips[0].notes.size() == 48);
    CHECK(tracks[0].clips[0].start == 1024 && tracks[0].clips[0].notes.front().pitch == 33);
    auto format0 = QByteArray::fromHex(
        "4d546864000000060000000100604d54726b000000110099247f002a70602400002a0000ff2f00");
    writeBytes(midi, format0);
    tracks = readMidi(midi, p.beat(), 0);
    CHECK(tracks.size() == 1 && tracks[0].voice == Voice::Kit);
    auto& notes = tracks[0].clips.front().notes;
    CHECK(notes.size() == 2 && notes[0].length == p.beat());
    for (int n = 0; n < format0.size(); ++n) {
        writeBytes(midi, format0.left(n));
        bool failed = false;
        try {
            readMidi(midi, p.beat(), 0);
        } catch (...) {
            failed = true;
        }
        CHECK(failed);
    }
}
static void files(const QTemporaryDir& dir) {
    const QString file = dir.filePath("session.fret");
    auto p = demo();
    p.tracks[0].monitor = p.tracks[0].armed = true;
    writeProject(p, file);
    writeProject(p, file);
    QStringList warnings;
    auto q = readProject(file, false, warnings);
    CHECK(warnings.empty() && q.tracks.size() == 5);
    CHECK(!q.tracks[0].armed && !q.tracks[0].monitor);
    CHECK(q.tracks[2].clips.front().notes.size() == p.tracks[2].clips.front().notes.size());
    CHECK(q.tracks[0].rack[1].values == p.tracks[0].rack[1].values);
    Stereo a[block], b[block];
    for (Frame at = 0; at < rate; at += block) {
        render(p, at, block, nullptr, a, true, false, at == 0);
        render(q, at, block, nullptr, b, true, false, at == 0);
        for (int i = 0; i < block; ++i)
            CHECK(near(a[i].l, b[i].l) && near(a[i].r, b[i].r));
    }
    for (auto ext : {"mix.wav", "mix.flac"}) {
        auto path = dir.filePath(ext);
        bounce(q, path, 0, rate);
        auto mix = readAudio(path);
        CHECK(mix->audio.size() == rate);
        CHECK(*std::max_element(mix->peaks.begin(), mix->peaks.end()) > .01f);
        bool cancelled = false;
        try {
            bounce(q, path, 0, 128, [](double) { return false; });
        } catch (...) {
            cancelled = true;
        }
        CHECK(cancelled && readAudio(path)->audio.size() == rate);
    }
    SF_INFO info{};
    info.samplerate = 44100;
    info.channels = 1;
    info.format = SF_FORMAT_WAV | SF_FORMAT_PCM_16;
    auto path = dir.filePath("mono.wav");
    auto f = sf_open(path.toUtf8(), SFM_WRITE, &info);
    CHECK(f);
    std::vector<float> mono(44100, .37f);
    CHECK(sf_writef_float(f, mono.data(), mono.size()) == 44100);
    sf_close(f);
    auto converted = readAudio(path);
    CHECK(std::abs(Frame(converted->audio.size()) - rate) <= 1);
    CHECK(near(converted->audio[1000].l, converted->audio[1000].r));
    auto bad = audio();
    bad.tracks[0].clips[0].offset = 13;
    writeProject(bad, file);
    bool failed = false;
    try {
        readProject(file, false, warnings);
    } catch (...) {
        failed = true;
    }
    CHECK(failed);
}
static void plugins(const QStringList& args, const QTemporaryDir& dir) {
    auto list = scanLV2();
    for (int i = 1; i < args.size(); ++i) {
        auto add = scanFile(args[i]);
        list.insert(list.end(), add.begin(), add.end());
    }
    std::set<QString> formats;
    for (auto& d : list) {
        std::cout << "Processing " << d.format.toStdString() << std::endl;
        auto unit = load(d);
        formats.insert(d.format);
        CHECK(unit.unit && unit.values.size() == 1 && near(unit.values[0], .5f));
        CHECK(unit.unit->params[0].name == "Gain");
        auto p = audio();
        p.tracks[0].rack.push_back(unit);
        auto& slot = p.tracks[0].rack[0];
        for (float val : {.25f, .76f, .0f, 1.f}) {
            slot.values[0] = val;
            Stereo out[block];
            render(p, 100, block, nullptr, out, true, false, true);
            CHECK(near(out[0].l, .02f * val) && near(out[100].r, -.02f * val));
        }
        Automation level;
        level.put(0, 0);
        level.put(256, 1);
        level.put(301, .125f);
        slot.automation.push_back({0, level, "Gain"});
        Stereo curve[block], split[block];
        render(p, 0, block, nullptr, curve, true, false, true);
        render(p, 0, 157, nullptr, split, true, false, true);
        render(p, 157, block - 157, nullptr, split + 157, true, false, false);
        for (int i = 0; i < block; ++i) {
            CHECK(near(curve[i].l, split[i].l) && near(curve[i].r, split[i].r));
            float gain = i >= 301 ? .125f : i >= 256 ? 1.f : float(i / 64) * .25f;
            CHECK(near(curve[i].l, .0002f * i * gain) && near(curve[i].r, -.0001f * i * gain));
        }
        CHECK(slot.values[0] == 1.f);
        Engine engine;
        engine.captureState(p);
        if (d.format == "CLAP" || d.format == "VST3")
            CHECK(slot.state.size() == sizeof(float));
        slot.values[0] = .32f;
        QString file = dir.filePath("fx.fret");
        writeProject(p, file);
        QStringList warnings;
        auto safe = readProject(file, false, warnings);
        CHECK(warnings.size() == 1 && !safe.tracks[0].rack[0].unit);
        CHECK(safe.tracks[0].rack[0].automation.at(0).curve.points == level.points);
        writeProject(safe, file);
        warnings.clear();
        auto loaded = readProject(file, true, warnings);
        CHECK(warnings.empty() && loaded.tracks[0].rack[0].unit);
        CHECK(near(loaded.tracks[0].rack[0].values[0], .32f));
        CHECK(loaded.tracks[0].rack[0].unit->state() == slot.state);
        CHECK(loaded.tracks[0].rack[0].automation.at(0).curve.points == level.points);
        render(loaded, 0, block, nullptr, split, true, false, true);
        for (int i = 0; i < block; ++i)
            CHECK(near(curve[i].l, split[i].l));
    }
#ifdef FW_LEGACY_VST
    CHECK(formats.count("VST2") == 1);
#endif
    for (auto name : {"CLAP", "LV2", "LADSPA", "VST3"})
        CHECK(formats.count(name) == 1);
}
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir dir;
        CHECK(dir.isValid());
        mixing();
        tuning();
        midi(dir);
        recording(dir);
        files(dir);
        plugins(app.arguments(), dir);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    return 0;
}
