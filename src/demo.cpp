#include "comp.h"
#include "core.h"
#include "routing.h"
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
        MixGraph kitGraph(kit);
        for (Frame f = 0; f < drum.length; f += block)
            kitGraph.process(kit, {start + f}, int(std::min<Frame>(block, drum.length - f)), nullptr,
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

Project routingDemo() {
    auto p = demo();
    p.name = "Copper Sky · Mix";
    auto group = part("Music bus", 6, Voice::Bus, -2);
    auto room = part("Shared room", 0, Voice::Return, -4);
    auto fx = builtins();
    group.rack = {load(fx[3])};
    group.rack[0].sidechain = 3;
    group.rack[0].values = {.35f, .58f, .05f};
    room.rack = {load(fx[5])};
    room.rack[0].values = {.64f, .4f, 1.f};
    p.tracks[1].rack.pop_back();
    for (int i : {1, 2, 4})
        p.tracks[i].output = 5;
    group.sends.push_back({6, -9, false});
    p.tracks[3].sends.push_back({6, -16, true});
    p.tracks.push_back(std::move(group));
    p.tracks.push_back(std::move(room));
    return p;
}

Project compDemo() {
    Project p = demo();
    p.name = "Copper Sky · Takes";
    auto beat = p.beat();
    p.right = beat * 16;
    for (auto& t : p.tracks) {
        std::erase_if(t.clips, [&](const Clip& c) { return c.start >= p.right; });
    }
    auto& lead = p.tracks[0];
    lead.name = "Lead guitar";
    lead.rack.clear();
    CompEdit e;
    e.length = p.right;
    const int melody[][8] = {{69, 72, 76, 74, 72, 71, 69, 64},
                             {72, 69, 72, 76, 77, 76, 72, 69},
                             {67, 72, 76, 79, 76, 74, 72, 67},
                             {67, 71, 74, 79, 77, 74, 71, 67}};
    std::minstd_rand rng(753);
    QStringList styles = {"Long bends", "Up the neck", "Double stops", "Late pickup"};
    for (int k = 0; k < 4; ++k) {
        auto s = std::make_shared<Sample>();
        s->audio.resize(e.length);
        for (int j = 0; j < 32; ++j) {
            if ((j + 2 * k) % 7 == 3 || (k == 0 && j % 3 == 1) || (k == 3 && j % 8 == 0))
                continue;
            int pitch = melody[j / 8][(j + k) % 8] + (k == 1 ? 12 : 0);
            double freq = 440 * std::exp2((pitch - 69) / 12.);
            int length = beat * (j % 4 ? 1 : 2);
            int first = j * beat / 2 + (k == 3 ? 2400 : 0);
            double phase = 0;
            double gain = .18 + .13 * rng() / rng.max();
            for (int i = 0; i < length && first + i < e.length; ++i) {
                double t = double(i) / rate;
                phase += 2 * pi * freq / rate *
                         (1 + .004 * std::sin(t * 34) + (k == 0 ? .085 * std::min(t * 6, 1.) : 0));
                double v = std::sin(phase) + .35 * std::sin(2 * phase) + .19 * std::sin(3 * phase);
                if (k == 2)
                    v += .55 * std::sin(1.5 * phase);
                float y = float(gain * v * std::exp(-t * (4 + k)) *
                                std::min({1., i / 115., (length - i) / 800.}));
                s->audio[first + i].l += y;
                s->audio[first + i].r += y;
            }
        }
        s->index();
        e.lanes.push_back({styles[k], s, 0, 0, e.length});
    }
    chooseTake(e, 0, 0, e.length);
    chooseTake(e, 2, 3 * beat, 7 * beat);
    chooseTake(e, 1, 7 * beat, 10 * beat);
    chooseTake(e, 3, 12 * beat, e.length);
    Clip clip;
    clip.name = "Copper Sky · Solo";
    clip.length = e.length;
    clip.sample = compSample(std::move(e));
    lead.clips.push_back(clip);
    return p;
}
Project automationDemo() {
    Project p = compDemo();
    p.name = "Copper Sky · Motion";
    auto& lead = p.tracks.front();
    const auto beat = p.beat();
    auto curve = [beat](Automation::Shape shape, std::initializer_list<std::pair<int, float>> values) {
        Automation result;
        result.shape = shape;
        for (auto [at, value] : values)
            result.put(beat * at, value);
        return result;
    };
    lead.volume = curve(Automation::Linear,
                        {{0, -32}, {2, -1}, {4, -4}, {6, 0}, {8, -9}, {10, -3}, {14, -1}, {16, -32}});
    lead.balance = curve(Automation::Smooth,
                         {{0, 0}, {3, -.84f}, {6, .8f}, {8, 0}, {10, -.66f}, {13, .85f}, {16, 0}});
    auto fx = builtins();
    auto drive = load(fx[0]), room = load(fx[5]);
    drive.automation.push_back(
        {0,
         curve(Automation::Smooth,
               {{0, .05f}, {4, .12f}, {6, .65f}, {8, .22f}, {10, .28f}, {13, .86f}, {16, .05f}}),
         "Drive"});
    room.automation.push_back({2,
                               curve(Automation::Hold, {{0, .12f},
                                                        {3, .65f},
                                                        {4, .18f},
                                                        {7, .76f},
                                                        {8, .12f},
                                                        {12, .42f},
                                                        {14, .88f},
                                                        {16, .12f}}),
                               "Mix"});
    lead.rack = {std::move(drive), std::move(room)};
    return p;
}
Project vocalDemo() {
    // A synthetic vowel line with slightly sharp and flat notes, scoops and vibrato.
    Project p;
    p.name = "Afterglow";
    p.tempo = 96;
    auto beat = p.beat();
    auto& track = p.tracks.front();
    track.name = "Vocal";
    Clip c;
    c.name = "Afterglow   ·   Synthetic voice";
    p.right = c.length = beat * 10;
    auto source = std::make_shared<Sample>();
    source->audio.resize(c.length);
    struct Tone {
        double start, duration, midi;
    };
    for (auto tone : std::array<Tone, 8>{{{.25, 1.36, 57.31},
                                          {1.68, .75, 59.76},
                                          {2.49, 1.42, 62.42},
                                          {4, .92, 64.35},
                                          {5, .88, 66.69},
                                          {6, 1.14, 63.61},
                                          {7.22, .63, 62.33},
                                          {7.91, 1.88, 59.64}}}) {
        double phase = 0;
        int length = int(beat * tone.duration);
        std::array<double, 20> weights{};
        for (int h = 1; h <= int(weights.size()); ++h) {
            double hz = 440 * std::exp2((tone.midi - 69) / 12) * h;
            auto vowel = [&](double f, double width) {
                return std::exp(-std::pow((hz - f) / width, 2));
            };
            weights[h - 1] =
                .19 / h + .14 * vowel(710, 140) + .08 * vowel(1120, 150) + .027 * vowel(2600, 220);
        }
        for (int k = 0; k < length; ++k) {
            double t = k / double(rate);
            double midi =
                tone.midi - .55 * std::exp(-t * 20) + .22 * std::sin(32 * t) * std::min(1., t * 3);
            phase += 2 * pi * 440 * std::exp2((midi - 69) / 12) / rate;
            double v = 0;
            for (int h = 1; h <= int(weights.size()); ++h)
                v += weights[h - 1] * std::sin(phase * h);
            float x = float(v * std::min({1., k / 2400., (length - k) / 4500.}));
            source->audio[int(tone.start * beat) + k] = {x, x};
        }
    }
    source->index();
    c.sample = source;
    track.clips.push_back(c);
    return p;
}
} // namespace fw
