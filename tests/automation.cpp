#include "core.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <iostream>

using namespace fw;
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Automation test line %1  ").arg(__LINE__) + #x);                             \
    } while (false)

namespace {
bool near(float a, float b) {
    return std::abs(a - b) < 1e-6f;
}
Project testProject() {
    Project p;
    p.master = 0;
    auto s = std::make_shared<Sample>();
    s->audio.assign(8192, {.25f, -.25f});
    s->index();
    Clip c;
    c.sample = s;
    c.length = s->frames();
    p.tracks[0].clips.push_back(c);
    return p;
}
void curves() {
    Automation a;
    CHECK(a.at(0, .45f) == .45f);
    CHECK(a.put(310, 1) == 0);
    CHECK(a.put(110, 0) == 0);
    CHECK(a.put(310, .8f) == 1 && a.points.size() == 2);
    CHECK(a.at(0, .5f) == 0 && a.at(310, 0) == .8f && a.at(900, .2f) == .8f);
    CHECK(near(a.at(160, 0), .2f));
    a.shape = Automation::Smooth;
    CHECK(near(a.at(160, 0), .125f));
    a.shape = Automation::Hold;
    CHECK(a.at(309, 0) == 0 && a.at(310, 0) == .8f);
    a.put(311, .2f);
    a.put(312, .75f);
    for (bool enabled : {true, false}) {
        a.enabled = enabled;
        for (auto shape : {Automation::Linear, Automation::Smooth, Automation::Hold}) {
            a.shape = shape;
            for (Frame start : {0, 110, 185, 303, 310, 311, 320}) {
                float values[block];
                a.fill(start, values, .35f);
                for (int j = 0; j < block; ++j)
                    CHECK(near(values[j], enabled ? a.at(start + j, .35f) : .35f));
            }
        }
    }
}
void transport() {
    auto p = testProject();
    auto& t = p.tracks[0];
    t.volume.put(0, -60);
    t.volume.put(200, 0);
    t.balance.put(0, -1);
    t.balance.put(200, 1);
    Engine engine;
    engine.publish(p);
    engine.playing = true;
    Stereo output[1000];
    engine.process(nullptr, output, 1000);
    CHECK(output[0].l == 0 && output[0].r == 0);
    CHECK(near(output[100].l, .25f * amp(-30)) && near(output[100].r, -output[100].l));
    CHECK(near(output[150].l, .125f * amp(-15)) && near(output[150].r, -.25f * amp(-15)));
    CHECK(output[200].l == 0 && output[200].r == -.25f);
    p.loop = true;
    p.left = 33;
    p.right = 189;
    engine.publish(p);
    engine.seek(131);
    engine.process(nullptr, output, 1000);
    for (int i = 0; i < 1000; ++i) {
        int f = 33 + (131 - 33 + i) % 156;
        float gain = amp(t.volume.at(f, t.db)), pan = t.balance.at(f, t.pan);
        CHECK(near(output[i].l, .25f * gain * std::min(1.f, 1 - pan)));
        CHECK(near(output[i].r, -.25f * gain * std::min(1.f, 1 + pan)));
    }
    t.balance.enabled = t.volume.enabled = false;
    render(p, 150, 100, nullptr, output, true, false, true);
    CHECK(output[0].l == .25f && output[0].r == -.25f);
    // Stopped input monitoring holds the playhead's mix for the entire callback.
    t.monitor = true;
    t.balance.enabled = t.volume.enabled = true;
    Input inputs[block]{};
    for (auto& input : inputs)
        input[0] = .25f;
    render(p, 100, block, inputs, output, false, false, true);
    for (int i = 0; i < block; ++i)
        CHECK(near(output[i].l, .25f * amp(-30)) && output[i].l == output[i].r);
}
void inserts() {
    auto p = testProject();
    auto& t = p.tracks[0];
    for (auto& d : builtins()) {
        t.rack = {load(d)};
        auto& slot = t.rack[0];
        auto original = slot.values;
        for (int j = 0; j < int(original.size()); ++j) {
            Automation curve;
            curve.put(0, .1f);
            curve.put(300, .98f);
            curve.put(1023, .32f);
            curve.put(5079, .11f);
            slot.automation.push_back({j, curve, slot.unit->params[j].name});
        }
        auto run = [&](int step) {
            std::vector<Stereo> result(8192);
            resetPlugins(p);
            for (int i = 0; i < 8192; i += step)
                render(p, i, std::min(8192 - i, step), nullptr, result.data() + i, true, false, i == 0);
            return result;
        };
        auto a = run(512), b = run(151);
        for (int i = 0; i < 8192; ++i)
            CHECK(near(a[i].l, b[i].l) && near(a[i].r, b[i].r));
        CHECK(slot.values == original);
        for (auto& lane : slot.automation)
            lane.curve.enabled = false;
        auto manual = run(512);
        bool changed = false;
        for (int i = 0; i < 8192; ++i)
            changed |= !near(manual[i].l, a[i].l);
        if (!changed)
            fail("No automated change for " + d.name);
        slot.bypass = true;
        CHECK(run(512)[100].l == .25f);
    }
}
// Events that straddle a parameter update must reach the instrument exactly once.
struct Instrument : Plugin {
    int count = 0;
    Frame frames[4]{};
    bool down[4]{};
    void process(float*, float*, int n, std::span<const float>, const Context& ctx) override {
        for (int j = 0; j < ctx.keys.size; ++j) {
            auto key = ctx.keys.events[j];
            CHECK(key.at >= 0 && key.at < n && count < 4);
            frames[count] = ctx.position + key.at;
            down[count++] = key.down;
        }
    }
};
void noteTiming() {
    Project p;
    auto& t = p.tracks[0];
    t.voice = Voice::Keys;
    Clip c;
    c.length = 500;
    c.notes = {{17, 47, 60, .8f}, {64, 195, 60, .5f}};
    t.clips.push_back(c);
    auto unit = std::make_shared<Instrument>();
    unit->instrument = true;
    unit->parameterScratch.resize(1);
    Slot s;
    s.unit = unit;
    s.values = {.5f};
    Automation lane;
    lane.put(0, 0);
    lane.put(259, 1);
    s.automation.push_back({0, lane, "Amount"});
    t.rack.push_back(s);
    Stereo out[block];
    render(p, 0, block, nullptr, out, true, false, true);
    CHECK(unit->count == 4);
    CHECK(unit->frames[0] == 17 && unit->frames[1] == 64 && unit->frames[2] == 64 &&
          unit->frames[3] == 259);
    CHECK(unit->down[0] && !unit->down[1] && unit->down[2] && !unit->down[3]);
}
void sessions(const QTemporaryDir& tmp) {
    auto p = automationDemo();
    auto& t = p.tracks[0];
    std::swap(t.rack[0], t.rack[1]);
    CHECK(t.rack[0].automation[0].name == "Mix");
    t.balance.enabled = false;
    auto path = tmp.filePath("motion.fret");
    writeProject(p, path);
    QStringList warnings;
    auto restored = readProject(path, false, warnings);
    auto& saved = restored.tracks[0];
    CHECK(warnings.empty() && saved.clips[0].sample->takes);
    CHECK(saved.volume.points == t.volume.points && saved.balance.points == t.balance.points);
    CHECK(!saved.balance.enabled && saved.balance.shape == Automation::Smooth);
    CHECK(saved.rack[0].automation[0].curve.shape == Automation::Hold);
    auto file = tmp.filePath("mix.wav");
    bounce(restored, file, 0, p.end());
    auto mix = readAudio(file);
    Engine engine;
    engine.publish(p);
    engine.playing = true;
    Stereo out[199];
    for (Frame pos = 0; pos < p.end(); pos += 199) {
        int n = int(std::min<Frame>(199, p.end() - pos));
        engine.process(nullptr, out, n);
        for (int j = 0; j < n; ++j)
            CHECK(near(out[j].l, mix->audio[pos + j].l) && near(out[j].r, mix->audio[pos + j].r));
    }
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    auto root = QJsonDocument::fromJson(f.readAll()).object();
    CHECK(root["fretwork"] == 4);
    auto track = root["tracks"].toArray()[0].toObject();
    auto bad = tmp.filePath("bad.fret");
    auto invalid = [&](QJsonObject changed) {
        root["tracks"] = QJsonArray{changed};
        writeBytes(bad, QJsonDocument(root).toJson());
        try {
            readProject(bad, false, warnings);
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    auto changed = track;
    auto volume = track["volumeAutomation"].toObject();
    for (auto points :
         {QJsonArray{}, QJsonArray{QJsonArray{1, 0}, QJsonArray{1, 1}}, QJsonArray{QJsonArray{2., 13.}},
          QJsonArray{QJsonArray{-1, 0}}, QJsonArray{QJsonArray{2.3, 0}}}) {
        volume["points"] = points;
        changed["volumeAutomation"] = volume;
        CHECK(invalid(changed));
    }
    auto fx = track["rack"].toArray()[0].toObject();
    auto lane = fx["automation"].toArray()[0].toObject();
    lane["parameter"] = 9900;
    fx["automation"] = QJsonArray{lane};
    track["rack"] = QJsonArray{fx};
    CHECK(invalid(track));
    t.rack[0].automation[0].name = "Other parameter";
    writeProject(p, path);
    auto mismatch = readProject(path, false, warnings);
    CHECK(!warnings.empty() && !mismatch.tracks[0].rack[0].unit);
    CHECK(mismatch.tracks[0].rack[0].automation[0].name == "Other parameter");
}
} // namespace
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir tmp;
        CHECK(tmp.isValid());
        curves();
        transport();
        inserts();
        noteTiming();
        sessions(tmp);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
