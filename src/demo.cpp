#include "core.h"
#include <random>
namespace fw {
namespace {
// A plucked-string backing part generated locally. The source takes need no external assets.
std::shared_ptr<Sample> strings(Frame beat, int section) {
    auto sample = std::make_shared<Sample>();
    sample->audio.resize(8 * beat);
    std::minstd_rand rng(517 + section);
    const int roots[] = {45, 41, 48, 43, 45, 41, 48, 43};
    for (int bar = 0; bar < 2; ++bar) {
        const int root = roots[section * 2 + bar];
        for (int eighth : {0, 3, 4, 6, 7}) {
            int tones[] = {root, root + 7, root + 12, root + 19};
            for (int j = 0; j < 4; ++j) {
                float hz = 440 * std::exp2((tones[j] - 69) / 12.f);
                int width = int(rate / hz - .5f);
                std::vector<float> line(width);
                for (float& v : line)
                    v = float(rng()) / float(rng.max()) - .5f;
                Frame start = beat * (8 * bar + eighth) / 2 + j * 332;
                const Frame length = std::min(Frame(sample->audio.size()) - start,
                                              (eighth == 0 ? beat * 2 : beat * 3 / 4));
                float decay = eighth == 0 ? .996f : .981f;
                for (Frame k = 0; k < length; ++k) {
                    auto& v = line[k % width];
                    v = decay * .5f * (v + line[(k + 1) % width]);
                    float a = v * std::min({1.f, k / 100.f, (length - k) / 1200.f}) *
                              (eighth == 0 ? .74f : .48f);
                    sample->audio[start + k].l += a;
                    sample->audio[start + k].r += a * (j % 2 ? .9f : 1.1f);
                }
            }
        }
    }
    sample->index();
    return sample;
}
Track part(QString name, int color, Voice voice, float db) {
    Track t;
    t.name = name;
    t.color = color;
    t.voice = voice;
    t.db = db;
    return t;
}
} // namespace
Project demo() {
    Project p;
    p.name = "Copper Sky";
    p.tempo = 112;
    p.master = -4;
    auto beat = p.beat(), bar = p.bar();
    p.loop = true;
    p.right = 8 * bar;
    auto& t = p.tracks.front();
    t.name = "Guitar DI";
    auto fx = builtins();
    for (auto i : {0, 1, 4})
        t.rack.push_back(load(fx[i]));
    auto chords = part("Rhythm guitar", 1, Voice::Audio, -6);
    auto bass = part("Electric bass", 2, Voice::Bass, -6);
    auto drums = part("Studio kit", 3, Voice::Audio, -3);
    auto keys = part("Glass keys", 4, Voice::Keys, -6);
    chords.rack = {load(fx[3]), load(fx[5])};
    keys.rack = {load(fx[4])};
    for (int section = 0; section < 4; ++section) {
        Frame start = bar * 2 * section;
        Clip guitar;
        guitar.name = section % 2 ? "Open fifths" : "Downstroke";
        guitar.start = start;
        guitar.length = 2 * bar;
        guitar.sample = strings(beat, section);
        chords.clips.push_back(guitar);
        Clip b, k, drum;
        b.name = "Root motion";
        k.name = "Arpeggio";
        drum.name = section == 3 ? "Turnaround" : "Pocket";
        b.start = k.start = drum.start = start;
        drum.length = b.length = k.length = 2 * bar;
        for (int half = 0; half < 2; ++half) {
            int root = std::array{33, 29, 36, 31}[section % 2 * 2 + half];
            Frame from = bar * half;
            for (int j : {0, 3, 4, 6, 7})
                b.notes.push_back({from + j * beat / 2, j == 0 ? beat * 5 / 4 : beat * 2 / 5,
                                   root + (j == 3   ? 7
                                           : j == 7 ? 12
                                                    : 0),
                                   j == 0 ? 1.f : .8f});
            for (int j = 0; j < 8; ++j)
                k.notes.push_back({from + j * beat / 2, beat * 2 / 3,
                                   root + 24 + std::array{0, 7, 12, 19, 12, 7, 12, 7}[j], .72f});
            for (int j = 0; j < 8; ++j) {
                Frame x = from + j * beat / 2;
                if (j == 0 || j == 3 || j == 4 || j == 7)
                    drum.notes.push_back({x, beat / 2, 36, .95f});
                if (j == 2 || j == 6 || (section == 3 && j == 7))
                    drum.notes.push_back({x, beat / 3, 38, .9f});
                drum.notes.push_back({x, beat / 4, 42, j % 2 ? .46f : .74f});
            }
        }
        bass.clips.push_back(b);
        if (section != 0)
            keys.clips.push_back(k);
        Project kit;
        kit.master = 0;
        kit.tracks[0].voice = Voice::Kit;
        kit.tracks[0].clips.push_back(drum);
        auto pcm = std::make_shared<Sample>();
        pcm->audio.resize(drum.length);
        for (Frame f = 0; f < drum.length; f += block)
            render(kit, start + f, int(std::min<Frame>(block, drum.length - f)), nullptr,
                   pcm->audio.data() + f, true, false, f == 0);
        pcm->index();
        drum.sample = pcm;
        drum.notes.clear();
        drums.clips.push_back(drum);
    }
    p.tracks.push_back(chords);
    p.tracks.push_back(bass);
    p.tracks.push_back(drums);
    p.tracks.push_back(keys);
    return p;
}
} // namespace fw
