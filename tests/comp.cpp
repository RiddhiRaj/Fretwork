#include "comp.h"
#include "vocal.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <iostream>
#include <random>

using namespace fw;
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Comp test line %1   ").arg(__LINE__) + #x);                                  \
    } while (false)
namespace {
constexpr Frame cycle = 4807;
constexpr Frame intro = 911;
auto source(int frames, float level) {
    auto s = std::make_shared<Sample>();
    s->audio.resize(frames, {level, -.75f * level});
    s->index();
    return s;
}
CompEdit capture(const QTemporaryDir& dir) {
    Project p;
    p.master = 0;
    p.loop = true;
    p.left = intro;
    p.right = intro + cycle;
    p.tracks[0].input = -1;
    Clip clip;
    clip.start = intro;
    clip.length = cycle;
    clip.sample = source(cycle, .65f);
    p.tracks[0].clips.push_back(clip);
    auto backing = source(cycle, .15f);
    for (int i = 0; i < cycle; ++i)
        backing->audio[i].l = float(i) * 1e-5f;
    p.tracks.emplace_back();
    clip.sample = backing;
    p.tracks[1].clips.push_back(clip);
    Engine engine;
    engine.publish(p);
    Recorder take(dir.filePath("loops.wav"), 0, intro, cycle);
    engine.startTake(take);
    const int frames = cycle * 3 + 782;
    std::vector<Input> in(frames);
    std::vector<Stereo> out(frames);
    for (int i = 0; i < frames; ++i) {
        in[i][0] = float(i) * 1e-5f;
        in[i][1] = -.1f * (1 + i / cycle);
    }
    // Simulate arbitrary callback sizes, including a single call crossing two wraps.
    engine.process(in.data(), out.data(), 317);
    engine.process(in.data() + 317, out.data() + 317, frames - 317);
    CHECK(engine.position == intro + 782);
    engine.stopTake();
    take.finish();
    CHECK(!take.failed && take.frames == frames);
    auto audio = readAudio(take.path);
    CHECK(audio->frames() == frames);
    for (int i = 0; i < frames; ++i) {
        CHECK(audio->audio[i].l == in[i][0] && audio->audio[i].r == in[i][1]);
        CHECK(out[i].l == backing->audio[i % cycle].l);
    }
    auto e = loopTakes(audio, cycle, 0);
    CHECK(e.lanes.size() == 4 && e.parts.size() == 1 && e.parts.front().lane == 2);
    CHECK(e.lanes.back().end == 782);
    auto early = loopTakes(audio, cycle, 233);
    CHECK(early.lanes[1].offset == cycle + 233 && early.lanes.back().end == 549);
    auto late = loopTakes(audio, cycle, -155);
    CHECK(late.lanes.front().begin == 155 && late.lanes[1].offset == cycle - 155);
    auto extra = loopTakes(audio, cycle, 0, e);
    CHECK(extra.lanes.size() == 8 && extra.parts == e.parts);
    Clip trimmed;
    trimmed.sample = audio;
    trimmed.offset = 901;
    trimmed.length = cycle;
    auto appended = loopTakes(audio, cycle, 0, clipTakes(trimmed), trimmed.offset);
    CHECK(appended.length == audio->frames() && appended.parts.front().lane == 0);
    CHECK(appended.lanes[1].begin == 901 && appended.lanes[1].end == 901 + cycle);
    CHECK(chooseTake(appended, 1, 0, appended.length));
    CHECK(appended.parts.size() == 3 && appended.parts[2].begin == 901 + cycle);
    CHECK(compSample(appended)->frames() == audio->frames());
    CHECK(chooseTake(e, 3, 0, cycle));
    CHECK(e.parts.front().end == 782 && e.parts.back().lane == 2);
    CHECK(chooseTake(e, 1, cycle, 2800));
    CHECK(e.parts.size() == 3);
    return e;
}
void choices() {
    CompEdit e;
    e.length = cycle;
    e.lanes = {{"A", source(cycle, .3f), 0, 0, cycle},
               {"B", source(cycle, -.3f), 0, 0, cycle},
               {"C", source(711, .17f), 0, 101, 812}};
    CHECK(chooseTake(e, 0, 0, cycle));
    CHECK(!chooseTake(e, 0, 500, 800));
    CHECK(!chooseTake(e, 2, 1000, 1500));
    CHECK(chooseTake(e, 1, 3000, 1000));
    CHECK(e.parts.size() == 3);
    auto comp = compSample(e);
    CHECK(comp->audio.empty() && comp->frames() == cycle);
    std::vector<Stereo> buffer;
    auto pcm = comp->region(0, cycle, buffer);
    CHECK(pcm.front().l == .3f && pcm[1700].l == -.3f && pcm.back().l == .3f);
    CHECK(pcm[999].l > 0 && pcm[1000].l < 0);
    for (int i = 1; i < cycle; ++i)
        CHECK(std::abs(pcm[i].l - pcm[i - 1].l) < .003f);
    CHECK(chooseTake(e, 0, 1000, 3000) && e.parts.size() == 1);
    // With fades disabled, every swipe must agree with a sample-by-sample map.
    e.fadeMs = 0;
    std::vector<float> expected(cycle, .3f);
    std::minstd_rand rng(35);
    for (int i = 0; i < 400; ++i) {
        int lane = rng() % 3;
        Frame a = rng() % cycle, b = rng() % cycle;
        chooseTake(e, lane, a, b);
        if (a > b)
            std::swap(a, b);
        const auto& t = e.lanes[lane];
        for (Frame k = std::max(a, t.begin); k < std::min(b, t.end); ++k)
            expected[k] = t.source->audio[t.sourceAt(k)].l;
    }
    comp = compSample(e);
    pcm = comp->region(0, cycle, buffer);
    for (int i = 0; i < cycle; ++i)
        CHECK(pcm[i].l == expected[i]);
    e.fadeMs = 100;
    comp = compSample(e);
    auto whole = comp->region(0, cycle, buffer);
    for (int i = 0; i < cycle; i += 137) {
        std::vector<Stereo> scratch;
        auto slice = comp->region(i, std::min<Frame>(137, cycle - i), scratch);
        for (size_t j = 0; j < slice.size(); ++j)
            CHECK(slice[j].l == whole[i + j].l);
    }
}
void sessions(const QTemporaryDir& dir, CompEdit edit) {
    Project p;
    p.master = 0;
    Clip c;
    c.sample = compSample(edit);
    c.start = intro;
    c.offset = 17;
    c.length = cycle - 33;
    p.tracks[0].clips = {c};
    splitClip(p.tracks[0], 0, c.start + 760);
    auto file = dir.filePath("comp.fret");
    writeProject(p, file);
    CHECK(QDir(file + ".media").entryList(QDir::Files).size() == 1);
    QStringList warnings;
    auto saved = readProject(file, false, warnings);
    auto& clips = saved.tracks[0].clips;
    CHECK(warnings.empty() && clips.size() == 2 && clips[0].sample == clips[1].sample);
    auto& stack = clips[0].sample->takes->edit;
    CHECK(stack.parts == edit.parts && stack.lanes.size() == 4 && stack.fadeMs == edit.fadeMs);
    CHECK(stack.lanes[0].source == stack.lanes[3].source);
    auto path = dir.filePath("comp.wav");
    bounce(saved, path, c.start, c.end());
    auto wav = readAudio(path);
    std::vector<Stereo> tmp;
    auto original = c.sample->region(c.offset, c.length, tmp);
    for (int i = 0; i < c.length; ++i) {
        CHECK(std::abs(wav->audio[i].l - original[i].l) < 1e-6);
        CHECK(std::abs(wav->audio[i].r - original[i].r) < 1e-6);
    }
    QFile input(file);
    CHECK(input.open(QIODevice::ReadOnly));
    auto root = QJsonDocument::fromJson(input.readAll()).object();
    CHECK(root["fretwork"] == 3);
    auto data = root["comps"].toArray()[0].toObject();
    data["parts"] = QJsonArray{QJsonArray{0, double(cycle), 99}};
    root["comps"] = QJsonArray{data};
    auto bad = dir.filePath("bad.fret");
    writeBytes(bad, QJsonDocument(root).toJson());
    bool rejected = false;
    try {
        readProject(bad, false, warnings);
    } catch (const std::exception& ex) {
        rejected = QString::fromUtf8(ex.what()).contains("Invalid comp selection");
    }
    CHECK(rejected);
}
void vocals(const QTemporaryDir& dir) {
    auto p = vocalDemo();
    auto& clip = p.tracks[0].clips[0];
    clip.length = rate;
    auto edit = clipTakes(clip);
    clip.sample = compSample(edit);
    VocalJob job;
    auto voice = detectVoice(*clip.sample, 0, clip.length, job);
    CHECK(!voice.notes.empty());
    voice.notes.front().manual = 63;
    clip.vocal = renderVoice(*clip.sample, voice);
    // Metadata-only edits on one duplicate preserve the same tuning in memory.
    auto duplicate = clip;
    duplicate.start = clip.end();
    edit.lanes[0].name = "Alternate name";
    duplicate.sample = compSample(edit);
    p.tracks[0].clips.push_back(duplicate);
    auto path = dir.filePath("sung.fret");
    writeProject(p, path);
    QStringList warnings;
    auto loaded = readProject(path, false, warnings);
    auto& take = loaded.tracks[0].clips[0];
    CHECK(take.sample->takes && take.vocal && take.vocal->edit.notes.front().manual == 63);
    CHECK(take.vocal->audio[rate / 2].l == duplicate.vocal->audio[rate / 2].l);
    CHECK(loaded.tracks[0].clips[1].vocal->audio[rate / 2].l == take.vocal->audio[rate / 2].l);
}
} // namespace
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir dir;
        CHECK(dir.isValid());
        choices();
        sessions(dir, capture(dir));
        vocals(dir);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
