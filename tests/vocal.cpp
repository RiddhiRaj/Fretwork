#include "vocal.h"
#include "crepe.h"
#include <QCoreApplication>
#include <QJsonArray>
#include <QTemporaryDir>
#include <chrono>
#include <iostream>
#include <random>

using namespace fw;
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Line %1: ").arg(__LINE__) + #x);                                             \
    } while (false)
namespace {
constexpr int voiced = rate * 3 / 5, gap = rate / 8;
constexpr double tau = 6.283185307179586;
void phrase(Sample& s, double f) {
    for (int i = 0; i < voiced; ++i) {
        double phase = tau * i * f / rate;
        double env = std::min({1., i / 480., (voiced - i) / 480.});
        float a = float(
            env * (.24 * std::sin(phase) + .12 * std::sin(phase * 2) + .054 * std::sin(phase * 4)));
        s.audio.push_back({a, a * .7f});
    }
    s.audio.resize(s.audio.size() + gap);
}
double frequency(std::span<const Stereo> s) {
    // Independent estimate based on the first full-period autocorrelation maximum.
    auto ac = [&](int lag) {
        double xy = 0, power = 0;
        for (int i = 0; i < int(s.size()) - lag; ++i) {
            double x = s[i].l, y = s[i + lag].l;
            xy += x * y;
            power += x * x + y * y;
        }
        return 2 * xy / std::max(power, 1e-20);
    };
    double a = 0, b = 0;
    for (int i = 32; i <= 1000; ++i) {
        double c = ac(i);
        if (b > .90 && b >= a && b > c) {
            double lag = i - 1 + .5 * (c - a) / (2 * b - a - c);
            return rate / lag;
        }
        a = b;
        b = c;
    }
    fail("No periodic signal in the corrected output");
}
void checkPitch(double actual, double expected, double tolerance = 4) {
    std::cout << "Measured " << actual << " Hz, expected " << expected << " Hz\n";
    CHECK(std::abs(1200 * std::log2(actual / expected)) < tolerance);
}
void model() {
    std::array<float, 1024> signal{};
    for (int i = 0; i < 1024; ++i)
        signal[i] =
            float(std::sin(tau * i * 218.5 / 16000) + .45 * std::sin(2 * tau * i * 218.5 / 16000));
    auto output = crepeTiny(signal);
    // Reference from the original PyTorch weights.
    CHECK(std::max_element(output.begin(), output.end()) - output.begin() == 167);
    CHECK(std::abs(output[167] - .829651f) < .0001f);
}
void process() {
    auto sample = std::make_shared<Sample>();
    sample->audio.resize(gap);
    for (double f : {107.9, 224., 321.})
        phrase(*sample, f);
    sample->index();
    VocalJob job;
    const auto start = std::chrono::steady_clock::now();
    VocalEdit e = detectVoice(*sample, 0, sample->audio.size(), job);
    std::cout << "Pitch analysis: "
              << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()
              << " s\n";
    for (auto& n : e.notes)
        std::cout << "Note " << n.begin << "–" << n.end << "  " << n.center << "\n";
    CHECK(e.notes.size() == 3 && job.progress == 100);
    for (int i = 0; i < 3; ++i) {
        double actual = 440 * std::exp2((e.notes[i].center - 69) / 12.);
        checkPitch(actual, std::array{107.9, 224., 321.}[i]);
    }
    auto detected = e;
    CHECK(splitVocalNote(e, 1, e.notes[1].begin + 20));
    CHECK(e.notes.size() == 4 && mergeVocalNote(e, 1));
    CHECK(e.notes.size() == 3 && !mergeVocalNote(e, 0));
    e.key = 0;
    e.scale = Scale::Major;
    CHECK(inScale(e, 60) && !inScale(e, 61) && inScale(e, 71));
    e.strength = 100;
    e.glide = 0;
    e.expression = 0;
    auto layer = renderVoice(*sample, e);
    auto middle = [](const std::vector<Stereo>& a, int i) {
        return std::span(a).subspan(gap + i * (voiced + gap) + rate / 10, rate * 2 / 5);
    };
    for (int i = 0; i < 3; ++i)
        checkPitch(frequency(middle(layer->audio, i)), std::array{110., 220., 329.62756}[i]);
    e.notes[1].manual = 62;
    e.notes[0].bypass = true;
    // A saved scan must open and bounce without any optional inference worker.
    e.model = PitchModel::Full;
    e.formant = -75;
    layer = renderVoice(*sample, e);
    CHECK(layer->audio.size() == sample->audio.size());
    checkPitch(frequency(middle(layer->audio, 1)), 293.6648, 6);
    for (size_t i = 0; i < layer->audio.size(); ++i) {
        auto v = layer->audio[i];
        CHECK(std::isfinite(v.l) && std::isfinite(v.r));
        CHECK(std::abs(v.r - v.l * .7f) < 1e-5f);
        if (i < voiced + gap || !e.midi[i / pitchHop])
            CHECK(v.l == sample->audio[i].l);
    }
    auto bypass = detected;
    bypass.strength = 0;
    auto off = renderVoice(*sample, bypass);
    for (size_t i = 0; i < off->audio.size(); ++i)
        CHECK(off->audio[i].l == sample->audio[i].l);

    Clip c;
    c.sample = sample;
    c.vocal = layer;
    c.length = sample->audio.size();
    c.start = 200;
    Project p;
    p.master = 0;
    p.tracks.front().clips.push_back(c);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    auto file = tmp.filePath("voice.fret");
    splitClip(p.tracks[0], 0, c.start + gap + voiced + gap + rate / 5);
    writeProject(p, file);
    QStringList warnings;
    auto reloaded = readProject(file, false, warnings);
    auto& clips = reloaded.tracks[0].clips;
    CHECK(warnings.empty() && clips.size() == 2 && clips[0].vocal == clips[1].vocal);
    CHECK(clips[1].vocal->edit.notes[1].manual == 62);
    CHECK(clips[1].vocal->edit.notes[0].bypass);
    CHECK(clips[1].vocal->edit.formant == -75);
    CHECK(clips[1].vocal->edit.model == PitchModel::Full);
    auto legacy = writeVocal(e);
    legacy.remove("detector");
    CHECK(readVocal(legacy, sample->audio.size()).model == PitchModel::Tiny);
    for (size_t i = 0; i < layer->audio.size(); ++i) {
        CHECK(clips[1].vocal->audio[i].l == layer->audio[i].l);
        CHECK(clips[1].vocal->audio[i].r == layer->audio[i].r);
    }
    CHECK(clips[1].sample->audio[gap + 210].l == sample->audio[gap + 210].l);
    auto wav = tmp.filePath("vocal.wav");
    bounce(reloaded, wav, c.start, c.end());
    auto mix = readAudio(wav);
    CHECK(mix->audio.size() == sample->audio.size());
    checkPitch(frequency(middle(mix->audio, 1)), 293.6648, 6);
    Stereo out[block]{};
    render(reloaded, clips[1].start - 123, block, nullptr, out, true, false, true);
    for (int i = 0; i < block; ++i)
        CHECK(std::abs(out[i].l - mix->audio[clips[1].offset - 123 + i].l) < 1e-5f);
    auto corrupt = writeVocal(e);
    corrupt["notes"] = QJsonArray{QJsonArray{-1, 60, 55, 0, false}};
    bool failed = false;
    try {
        readVocal(corrupt, sample->audio.size());
    } catch (...) {
        failed = true;
    }
    CHECK(failed);
    // Newly exposed regions of a trimmed source stay dry.
    auto cropped = detectVoice(*sample, voiced + 2 * gap, voiced, job);
    auto shortLayer = renderVoice(*sample, cropped);
    p.tracks[0].clips = {c};
    p.tracks[0].clips.front().vocal = shortLayer;
    render(p, c.start + gap + 2000, block, nullptr, out, true, false, true);
    CHECK(out[90].l == sample->audio[gap + 2090].l);
}
void rescan() {
    VocalEdit previous;
    previous.midi.assign(100, 60);
    previous.notes = {{0, 25, 60, 63.15f, false}, {25, 50, 60, 0, true}, {50, 100, 60, 0, false}};
    previous.key = 3;
    previous.formant = -78;
    previous.offset = pitchHop * 20;
    VocalEdit fresh;
    fresh.model = PitchModel::Full;
    fresh.midi.assign(120, 60.5f);
    fresh.notes = {{0, 30, 60.5f}, {30, 120, 60.5f}};
    retainVocalEdits(fresh, previous);
    CHECK(fresh.model == PitchModel::Full && fresh.key == 3 && fresh.formant == -78);
    CHECK(fresh.notes.size() == 5);
    CHECK(fresh.notes[0].end == 20 && fresh.notes[0].manual == 0);
    CHECK(fresh.notes[1].manual == 63.15f && fresh.notes[2].manual == 63.15f);
    CHECK(fresh.notes[2].center == 60.5f);
    CHECK(fresh.notes[3].begin == 45 && fresh.notes[3].end == 70 && fresh.notes[3].bypass);
    CHECK(fresh.notes[4].begin == 70 && !fresh.notes[4].bypass);
}
void vibrato() {
    // An out-of-phase stereo take should still be detectable. The two channels
    // must also stay phase locked when correcting a moving pitch downward.
    VocalJob job;
    Sample source;
    double phase = 0;
    for (int i = 0; i < rate; ++i) {
        double pitch = 61.24 + .35 * std::sin(tau * 5.1 * i / rate);
        phase += tau * 440 * std::exp2((pitch - 69) / 12.) / rate;
        float x = float(.21 * std::sin(phase) + .12 * std::sin(2 * phase) + .05 * std::sin(phase * 5));
        source.audio.push_back({x, -x});
    }
    auto e = detectVoice(source, 0, rate, job);
    CHECK(e.notes.size() == 1);
    CHECK(std::abs(e.notes[0].center - 61.24) < .05);
    e.strength = 100;
    e.expression = 100;
    e.notes[0].manual = 57;
    auto lively = vocalCurve(e);
    CHECK(std::abs(lively[25] - lively[35]) > .5f);
    e.expression = 0;
    auto layer = renderVoice(source, e);
    checkPitch(frequency(std::span(layer->audio).subspan(rate / 10, rate * 4 / 5)), 220, 5);
    for (auto s : layer->audio)
        CHECK(std::abs(s.l + s.r) < 1e-6);
}
void noise() {
    VocalJob job;
    Sample sample;
    sample.audio.resize(rate);
    auto silent = detectVoice(sample, 0, rate, job);
    CHECK(silent.notes.empty());
    std::minstd_rand random(27);
    for (auto& v : sample.audio)
        v.l = v.r = (float(random()) / float(random.max()) - .5f) * .3f;
    CHECK(detectVoice(sample, 0, rate, job).notes.empty());
    job.cancelled = true;
    CHECK(detectVoice(sample, 0, rate, job).notes.empty());
}
} // namespace
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        model();
        process();
        rescan();
        vibrato();
        noise();
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
