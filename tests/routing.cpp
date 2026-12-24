#include "routing.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <iostream>
#include <set>
using namespace fw;
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Routing line %1  ").arg(__LINE__) + #x);                                     \
    } while (false)
namespace {
bool near(float a, float b) {
    return std::abs(a - b) < .000002f;
}
template <class F> void rejects(F f) {
    try {
        f();
    } catch (const std::exception&) {
        return;
    }
    fail("Expected invalid routing to fail");
}
struct Delay final : Plugin {
    std::vector<Stereo> ring;
    size_t head = 0;
    explicit Delay(int n) : ring(n) { latency = n; }
    void reset() override {
        head = 0;
        std::fill(ring.begin(), ring.end(), Stereo{});
    }
    void process(float* l, float* r, int n, std::span<const float>, const Context&) override {
        for (int i = 0; i < n; ++i) {
            std::swap(l[i], ring[head].l);
            std::swap(r[i], ring[head].r);
            if (++head == ring.size())
                head = 0;
        }
    }
};
Slot delay(int n) {
    Slot s;
    s.unit = std::make_shared<Delay>(n);
    return s;
}
Track track(float value = .1f, int length = 2400) {
    Track t;
    Clip c;
    auto data = std::make_shared<Sample>();
    data->audio.assign(length, {value, -value});
    data->index();
    c.sample = data;
    c.length = length;
    t.clips.push_back(c);
    return t;
}
Track channel(Voice voice = Voice::Bus) {
    Track t;
    t.voice = voice;
    return t;
}
std::vector<Stereo> play(const Project& p, int frames, int step = 113, Frame start = 0) {
    Engine e;
    e.publish(p);
    e.seek(start);
    e.playing = true;
    std::vector<Stereo> out(frames);
    for (int i = 0; i < frames; i += step)
        e.process(nullptr, out.data() + i, std::min(frames - i, step));
    return out;
}
void routing() {
    Project p;
    p.master = 0;
    // Intentionally reverse the graph order. Group a pair into two nested buses.
    p.tracks = {channel(), channel(Voice::Return), track(), channel(), track(.2f)};
    auto& t = p.tracks;
    t[4].output = t[2].output = 3;
    t[3].output = 0;
    t[0].db = -6;
    t[3].db = -3;
    t[2].sends = {{1, -12, false}};
    t[2].pan = 1;
    auto out = play(p, 2);
    CHECK(near(out[0].l, .2f * amp(-9)));
    CHECK(near(out[0].r, -.3f * amp(-9) - .1f * amp(-12)));
    t[2].db = -60;
    CHECK(near(play(p, 1)[0].l, .2f * amp(-9)));
    t[2].sends[0].pre = true;
    CHECK(near(play(p, 1)[0].l, .2f * amp(-9) + .1f * amp(-12)));
    t[1].solo = true;
    CHECK(near(play(p, 1)[0].l, .1f * amp(-12)));
    t[2].mute = true;
    CHECK(play(p, 1)[0].l == 0);
    t[2].mute = t[1].solo = false;
    t[3].solo = true;
    CHECK(near(play(p, 1)[0].l, .2f * amp(-9)));
    t[3].solo = false;
    t[4].solo = true;
    CHECK(near(play(p, 1)[0].l, .2f * amp(-9)));
    t[4].solo = false;
    t[0].output = 3;
    rejects([&] { p.routingOrder(); });
    t[0].output = -1;
    t[1].output = 0;
    t[0].sends = {{1, -12, true}};
    rejects([&] { p.routingOrder(); });
    t[0].sends.clear();
    t[4].rack = {load(builtins()[3])};
    t[4].rack.front().sidechain = 0;
    rejects([&] { p.routingOrder(); });
    t[4].rack.front().sidechain = 2;
    p.swapTracks(1, 2);
    CHECK(t[4].rack[0].sidechain == 1 && t[1].sends[0].target == 2);
    p.removeTrack(2);
    CHECK(t[1].sends.empty() && t[3].output == 2);
    p.removeTrack(1);
    CHECK(t[2].rack[0].sidechain == -1);
    p.removeTrack(1);
    CHECK(t[1].output == -1);
    p.routingOrder();
}
void timing(QTemporaryDir& dir) {
    Project p;
    p.master = 0;
    auto source = track(0, 1789);
    auto impulse = std::make_shared<Sample>(*source.clips[0].sample);
    for (int i : {0, 1, 111, 501, 1178, 1788})
        impulse->audio[i] = {.125f, -.0625f};
    impulse->index();
    source.clips[0].sample = impulse;
    p.tracks = {source, channel(), channel(Voice::Return), source};
    auto& t = p.tracks;
    t[0].rack = {delay(357), delay(173)};
    t[0].output = 1;
    t[3].sends = {{2, 0, true}};
    t[1].rack = {delay(172)};
    t[2].rack = {delay(51)};
    t[2].output = 1;
    t[1].volume.put(0, -24);
    t[1].volume.put(111, 0);
    t[1].balance.put(0, 1);
    t[1].balance.put(501, 0);
    Engine e;
    e.publish(p);
    CHECK(e.latency() == 702);
    auto a = play(p, 2491, 37);
    auto b = play(p, 2491, 1200);
    auto file = dir.filePath("impulses.wav");
    bounce(p, file, 0, p.end());
    auto mix = readAudio(file);
    CHECK(mix->frames() == 1789);
    for (int i = 0; i < 2491; ++i) {
        CHECK(near(a[i].l, b[i].l) && near(a[i].r, b[i].r));
        if (i < 702) {
            CHECK(a[i].l == 0 && a[i].r == 0);
            continue;
        }
        int j = i - 702;
        auto v = impulse->audio[j];
        float gain = 2 * amp(t[1].volume.at(j, 0));
        CHECK(near(a[i].l, v.l * (1 + gain * (1 - t[1].balance.at(j, 0)))));
        CHECK(near(a[i].r, v.r * (1 + gain)));
        CHECK(near(a[i].l, mix->audio[j].l) && near(a[i].r, mix->audio[j].r));
    }
    file = dir.filePath("short.flac");
    bounce(p, file, 110, 112);
    mix = readAudio(file);
    CHECK(mix->frames() == 2 && near(mix->audio[1].r, -.1875f));
    Stereo buffer[1111]{};
    e.playing = true;
    e.process(nullptr, buffer, 100);
    CHECK(e.position == 0);
    t[0].db = -6;
    e.publish(p);
    e.process(nullptr, buffer, 603);
    CHECK(e.position == 1 && near(buffer[602].r, -.0625f * (1 + (1 + amp(-6)) * amp(-24))));
    e.seek(501);
    e.process(nullptr, buffer, 703);
    CHECK(e.position == 502 && near(buffer[702].l, .125f * (2 + amp(-6))));
    t[0].rack[0].bypass = true;
    e.publish(p);
    CHECK(e.latency() == 345);
    t[0].rack[1].unit->latency = 20;
    CHECK(e.refreshLatency(p) && e.latency() == 223);
    t[0].rack[1].unit->latency = UINT32_MAX;
    CHECK(e.refreshLatency(p) && e.latency() == -1);
    rejects([&] { MixGraph invalid(p); });
    // A reconfiguration request during a bounce must not replace an existing file.
    t[0].rack[1].unit->latency = 173;
    rejects([&] {
        bounce(p, file, 0, p.end(), [&](double) {
            t[0].rack[1].unit->latency = 20;
            return true;
        });
    });
    CHECK(readAudio(file)->frames() == 2);
}
void tails(QTemporaryDir& dir) {
    Project p;
    p.master = 0;
    p.tracks = {track(), channel(Voice::Return)};
    p.tracks[0].sends = {{1, 0, false}};
    p.tracks[0].rack = {delay(129)};
    p.tracks[1].rack = {load(builtins()[5])};
    // The next section contains audio. Only the selected frame should feed
    // the return, and the first reflection must land at exactly frame 1799.
    const auto file = dir.filePath("tail.wav");
    bounce(p, file, 12, 13, {}, 2000);
    auto result = readAudio(file);
    CHECK(result->frames() == 2001 && near(result->audio[0].l, .1f));
    for (int i = 1; i < 2001; ++i)
        CHECK(near(result->audio[i].l, i == 1799 ? .011f : 0));

    struct Notes final : Plugin {
        int held = 0, off = 0;
        Notes() { instrument = true; }
        void reset() override { held = 0; }
        void process(float*, float*, int n, std::span<const float>, const Context& ctx) override {
            for (int i = 0; i < ctx.keys.size; ++i) {
                auto e = ctx.keys.events[i];
                CHECK(e.at >= 0 && e.at < n);
                if (e.down)
                    ++held;
                else {
                    --held;
                    ++off;
                }
                CHECK(held == 0 || held == 1);
            }
        }
    };
    p.tracks = {Track{}};
    auto& t = p.tracks[0];
    t.voice = Voice::Keys;
    t.clips.emplace_back().length = 1000;
    t.clips[0].notes = {{0, 1000, 60, 1}};
    auto spy = std::make_shared<Notes>();
    t.rack.emplace_back().unit = spy;
    t.rack.push_back(delay(159));
    p.loop = true;
    p.right = 100;
    play(p, 400, 77);
    CHECK(spy->off == 3 && spy->held == 1);
    bounce(p, dir.filePath("release.wav"), 0, 100, {}, 200);
    CHECK(spy->off == 4);
}
void looping() {
    Project p;
    p.master = 0;
    p.tracks = {track(), track()};
    p.loop = true;
    p.left = 31;
    p.right = 145;
    p.tracks[0].rack = {delay(259)};
    for (auto& t : p.tracks) {
        t.volume.put(0, -36);
        t.volume.put(p.right, 0);
    }
    auto data = play(p, 3000, 953, 80);
    for (int i = 259; i < 3000; ++i) {
        int frame = 31 + (80 - 31 + i - 259) % 114;
        CHECK(near(data[i].l, .2f * amp(p.tracks[0].volume.at(frame, 0))));
    }
    // Start before the marked region. The first pass includes this intro.
    data = play(p, 1200, 93, 0);
    for (int i = 259; i < 1200; ++i) {
        int x = i - 259;
        int frame = x < 145 ? x : 31 + (x - 145) % 114;
        CHECK(near(data[i].l, .2f * amp(p.tracks[0].volume.at(frame, 0))));
    }
    Engine engine;
    p.loop = false;
    p.tracks[0].volume = {};
    p.tracks[1].volume = {};
    engine.publish(p);
    engine.playing = true;
    engine.process(nullptr, data.data(), 512);
    p.tracks[0].solo = true;
    engine.publish(p);
    engine.process(nullptr, data.data(), 173);
    CHECK(near(data[0].l, .1f) && engine.position == 426);
    p.tracks[0].solo = false;
    engine.publish(p);
    engine.process(nullptr, data.data(), 173);
    CHECK(near(data[0].l, .2f) && engine.position == 599);
}
void sidechain() {
    Project p;
    p.master = 0;
    p.tracks = {track(.02f), track(.8f)};
    auto& dest = p.tracks[0];
    dest.solo = true;
    auto comp = load(builtins()[3]);
    comp.values = {.25f, 1, 0};
    comp.sidechain = 1;
    dest.rack = {comp};
    auto a = play(p, 400);
    CHECK(a[300].l > 0 && a[300].l < .003f && near(a[300].l, -a[300].r));
    dest.rack.insert(dest.rack.begin(), delay(91));
    p.tracks[1].rack = {delay(601)};
    auto b = play(p, 1001);
    for (int i = 0; i < 400; ++i)
        CHECK(near(a[i].l, b[i + 601].l));
    p.tracks[1].rack.clear();
    auto c = play(p, 491, 23);
    for (int i = 0; i < 400; ++i)
        CHECK(near(a[i].l, c[i + 91].l));
    p.tracks[1].mute = true;
    auto quiet = play(p, 491);
    CHECK(near(quiet[400].l, .02f));
    dest.rack = {load(builtins()[2])};
    dest.rack[0].sidechain = 1;
    CHECK(play(p, 400)[399].l == 0);
    p.tracks[1].mute = false;
    CHECK(play(p, 400)[399].l > .019f);
    // Wet-only returns should not double the source's leading transient.
    p.tracks = {track(), channel(Voice::Return)};
    p.tracks[0].sends = {{1, 0, false}};
    p.tracks[1].rack = {load(builtins()[5])};
    auto room = play(p, 2100);
    CHECK(near(room[0].l, .1f) && room[1800].l > .1f);
}
void monitoring(QTemporaryDir& dir) {
    Project p;
    p.master = 0;
    p.tracks = {Track{}, track(.2f), channel()};
    auto& input = p.tracks[0];
    input.monitor = true;
    input.output = 2;
    input.db = -6;
    p.tracks[2].pan = 1;
    p.tracks[2].rack = {delay(27)};
    p.tracks[1].rack = {delay(75)};
    Engine e;
    Input in[256]{};
    for (int i = 0; i < 256; ++i)
        in[i][0] = .001f * (i + 1);
    Stereo out[256]{};
    e.publish(p);
    e.process(in, out, 256);
    CHECK(out[0].r == 0 && near(out[75].r, .001f * amp(-6)));
    p.lowLatency = true;
    e.publish(p);
    e.process(in, out, 256);
    CHECK(near(out[0].r, .001f * amp(-6)) && out[0].l == 0);
    Recorder take(dir.filePath("dry.wav"), 0, 0);
    e.startTake(take);
    e.process(in, out, 256);
    CHECK(near(out[1].r, .002f * amp(-6)));
    CHECK(near(out[75].l, .2f) && near(out[75].r, -.2f + .076f * amp(-6)));
    CHECK(e.position == 181);
    p.tracks[1].rack.front().unit->latency = 91;
    p.tracks[1].db = -3;
    e.publish(p);
    CHECK(!e.refreshLatency(p) && e.latency() == 75);
    e.process(in, out, 256);
    CHECK(e.position == 437);
    e.stopTake();
    CHECK(e.refreshLatency(p) && e.latency() == 91);
    take.finish();
    auto dry = readAudio(take.path);
    CHECK(dry->frames() == 437 && near(dry->audio[0].l, .076f) && near(dry->audio[180].r, .256f) &&
          near(dry->audio[181].l, .001f) && near(dry->audio.back().r, .256f));
    p.tracks[2].mute = true;
    e.publish(p);
    e.process(in, out, 256);
    CHECK(out[1].r == 0);
}
void external(const Descriptor& descriptor, QTemporaryDir& dir) {
    std::cout << "Testing " << descriptor.format.toStdString() << std::endl;
    auto slot = load(descriptor);
    CHECK(slot.unit->latency == 73 && slot.unit->acceptsSidechain);
    auto key = track(0, 1000);
    auto ramp = std::make_shared<Sample>(*key.clips[0].sample);
    for (int i = 0; i < 1000; ++i)
        ramp->audio[i] = {i * .0002f, i * -.0001f};
    ramp->index();
    key.clips[0].sample = ramp;
    slot.sidechain = 1;
    Automation curve;
    curve.shape = Automation::Hold;
    curve.put(0, .25f);
    curve.put(124, .7f);
    slot.automation.push_back({0, curve, "Gain"});
    Project p;
    p.master = 0;
    p.tracks = {track(.1f, 1000), key};
    p.tracks[0].rack = {slot};
    p.tracks[0].solo = true;
    auto result = play(p, 1073, 128);
    const auto file = dir.filePath("external.fret");
    writeProject(p, file);
    QStringList messages;
    auto safe = readProject(file, false, messages);
    CHECK(!messages.isEmpty() && !safe.tracks[0].rack[0].unit && safe.tracks[0].rack[0].sidechain == 1);
    messages.clear();
    writeProject(safe, file);
    auto restored = readProject(file, true, messages);
    CHECK(messages.empty());
    auto wav = dir.filePath(descriptor.format + ".wav");
    bounce(restored, wav, 0, 1000);
    auto rendered = readAudio(wav);
    for (int i = 0; i < 1000; ++i) {
        float value = i < 124 ? .025f : .07f;
        CHECK(near(result[i + 73].l, value + i * .00005f));
        CHECK(near(result[i + 73].r, -value - i * .000025f));
        CHECK(near(result[i + 73].l, rendered->audio[i].l));
        CHECK(near(result[i + 73].r, rendered->audio[i].r));
    }
}
void sessions(QTemporaryDir& dir) {
    auto p = routingDemo();
    p.lowLatency = true;
    auto path = dir.filePath("buses.fret");
    writeProject(p, path);
    QStringList warnings;
    auto q = readProject(path, false, warnings);
    CHECK(warnings.empty() && q.lowLatency && q.tracks[1].output == 5);
    CHECK(q.tracks[5].rack[0].sidechain == 3 && q.tracks[5].sends == p.tracks[5].sends);
    CHECK(q.tracks[3].sends.front().pre && q.tracks[6].voice == Voice::Return);
    auto a = play(p, 8000, 191), b = play(q, 8000, 256);
    for (int i = 0; i < 8000; ++i)
        CHECK(near(a[i].l, b[i].l) && near(a[i].r, b[i].r));
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    auto doc = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    CHECK(doc["fretwork"] == 5);
    auto tracks = doc["tracks"].toArray();
    auto bus = tracks.at(5).toObject();
    for (int invalid : {3, 5, 77, -2}) {
        bus["output"] = invalid;
        tracks[5] = bus;
        doc["tracks"] = tracks;
        writeBytes(path, QJsonDocument(doc).toJson());
        rejects([&] { readProject(path, false, warnings); });
    }
}
} // namespace
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir dir;
        CHECK(dir.isValid());
        routing();
        timing(dir);
        tails(dir);
        looping();
        sidechain();
        monitoring(dir);
        sessions(dir);
        std::set<QString> formats;
        for (const auto& d : scanLV2())
            if (d.id == "urn:fretwork:routed") {
                external(d, dir);
                formats.insert(d.format);
            }
        for (int i = 1; i < argc; ++i)
            for (const auto& d : scanFile(QString::fromLocal8Bit(argv[i]))) {
                external(d, dir);
                formats.insert(d.format);
            }
        for (auto name : {"CLAP", "LV2", "LADSPA", "VST3"})
            CHECK(formats.count(name));
#ifdef FW_LEGACY_VST
        CHECK(formats.count("VST2"));
#endif
        std::cout << "Routing and delay compensation passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
