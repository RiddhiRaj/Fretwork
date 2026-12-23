#include "comp.h"
#include "core.h"
#include "vocal.h"
#include <chrono>
#include <thread>
#if defined(__SSE__)
#include <xmmintrin.h>
#endif
namespace fw {
static_assert(std::atomic<Frame>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
namespace {
void peak(std::atomic<float>& meter, float value) {
    // The GUI only clears this value. A concurrent clear can at most defer a peak by one block.
    if (value > meter.load(std::memory_order_relaxed))
        meter.store(value, std::memory_order_relaxed);
}
float clean(float a) {
    return std::isfinite(a) ? std::clamp(a, -1.f, 1.f) : 0.f;
}

void synth(Voice voice, const Note& note, Frame off, int count, float* l, float* r) {
    const float f = 440 * std::exp2((note.pitch - 69) / 12.f);
    const float omega = 2 * pi * f / rate;
    for (int i = 0; i < count; ++i) {
        Frame j = i + off;
        float t = float(j) / rate;
        float a = omega * float(j);
        float env = std::min({1.f, j / 80.f, (note.length - j) / 500.f}) * note.velocity;
        float v = 0;
        if (voice == Voice::Kit) {
            uint32_t x = uint32_t(j) * 2654435761u;
            x ^= x >> 16;
            x *= 0x7feb352d;
            x ^= x >> 15;
            float noise = (int32_t(x) / 2147483648.f);
            if (note.pitch < 38)
                v = 0.72f * std::sin(2 * pi * (48 * t + 1.5f * (1 - std::exp(-42 * t)))) *
                    std::exp(-13 * t);
            else if (note.pitch < 42)
                v = (.45f * noise + .2f * std::sin(2 * pi * 190 * t)) * std::exp(-21 * t);
            else
                v = .24f * noise * std::exp(-58 * t);
        } else if (voice == Voice::Bass) {
            v = .4f * (std::sin(a) + .28f * std::sin(2 * a) + .12f * std::sin(3 * a)) *
                std::exp(-1.7f * t);
        } else {
            v = .19f * (std::sin(a) + .4f * std::sin(2.002f * a) + .16f * std::sin(4 * a)) *
                std::exp(-3.6f * t);
        }
        l[i] += v * env;
        r[i] += v * env;
    }
}
void mixClip(const Clip& c, Voice voice, Frame pos, int n, float* l, float* r, bool external,
             bool restart, Keys& keys, Stereo* selection) {
    if (pos + n <= c.start || pos > c.end())
        return;
    Frame first = std::max(pos, c.start);
    Frame end = std::min(pos + n, c.end());
    if (c.sample) {
        float g = amp(c.gain);
        // Split at the tuned region's boundaries so extended trims still play dry audio.
        const Frame wetStart = c.vocal ? c.start + c.vocal->edit.offset - c.offset : end;
        const Frame wetEnd = c.vocal ? wetStart + c.vocal->edit.length : end;
        for (Frame k = first; k < end;) {
            bool wet = k >= wetStart && k < wetEnd;
            Frame limit = std::min(end, k < wetStart ? wetStart : wet ? wetEnd : end);
            const Stereo* src;
            if (wet)
                src = c.vocal->audio.data() + (k - wetStart);
            else if (c.sample->takes) {
                c.sample->takes->read(c.offset + k - c.start, {selection, size_t(limit - k)});
                src = selection;
            } else
                src = c.sample->audio.data() + c.offset + (k - c.start);
            for (; k < limit; ++k) {
                float v = g;
                if (k - c.start < c.fadeIn)
                    v *= float(k - c.start) / float(c.fadeIn);
                if (c.end() - k <= c.fadeOut)
                    v *= float(c.end() - k - 1) / float(c.fadeOut);
                l[k - pos] += v * src->l;
                r[k - pos] += v * src->r;
                ++src;
            }
        }
        return;
    }
    for (const auto& note : c.notes) {
        Frame onset = c.start + note.start - c.offset;
        Frame from = std::max(c.start, onset);
        Frame to = std::min(c.end(), onset + note.length);
        if (from >= to || from >= pos + n || to < pos)
            continue;
        if (external) {
            if (from >= pos || (restart && to > pos))
                keys.push({int(std::max(from, pos) - pos), note.pitch, note.velocity, true});
            if (to >= pos && to < pos + n)
                keys.push({int(to - pos), note.pitch, 0, false});
        } else {
            Frame begin = std::max(first, from);
            if (to > begin)
                synth(voice, note, begin - onset, int(std::min(to, end) - begin), l + (begin - pos),
                      r + (begin - pos));
        }
    }
}
float mixAutomated(const Track& t, Frame pos, int n, const float* l, const float* r, Stereo* out) {
    alignas(64) float volume[block], pan[block];
    t.volume.fill(pos, {volume, size_t(n)}, t.db);
    t.balance.fill(pos, {pan, size_t(n)}, t.pan);
    float m = 0;
    for (int i = 0; i < n; ++i) {
        float g = amp(volume[i]);
        float a = l[i] * (g * std::min(1.f, 1 - pan[i]));
        float b = r[i] * (g * std::min(1.f, 1 + pan[i]));
        out[i].l += a;
        out[i].r += b;
        m = std::max({m, std::abs(a), std::abs(b)});
    }
    return m;
}
} // namespace
void Keys::push(Key e) {
    if (size >= int(events.size()))
        return;
    int j = size++;
    while (j > 0 &&
           (events[j - 1].at > e.at || (events[j - 1].at == e.at && !e.down && events[j - 1].down))) {
        events[j] = events[j - 1];
        --j;
    }
    events[j] = e;
}
Frame Project::end() const {
    Frame last = 0;
    for (auto& t : tracks)
        for (auto& c : t.clips)
            last = std::max(last, c.end());
    return last;
}
void Project::setTempo(int bpm) {
    Frame old = beat();
    tempo = std::clamp(bpm, 30, 300);
    auto adjust = [&](Frame time) {
        return std::min<Frame>(maxTime, std::llround(double(time) * beat() / old));
    };
    left = std::min(maxTime - 1, adjust(left));
    right = std::max(left + 1, adjust(right));
    for (auto& t : tracks)
        for (auto& c : t.clips) {
            if (c.sample)
                continue;
            c.start = std::min(maxTime - 1, adjust(c.start));
            c.length = std::clamp(adjust(c.length), Frame(1), maxTime - c.start);
            c.offset = adjust(c.offset);
            for (auto& note : c.notes) {
                note.start = adjust(note.start);
                note.length = std::max(Frame(1), adjust(note.length));
            }
        }
}
void splitClip(Track& t, int index, Frame at) {
    Clip& c = t.clips.at(index);
    if (at <= c.start || at >= c.end())
        return;
    Clip tail = c;
    tail.offset += at - c.start;
    tail.length = c.end() - at;
    tail.start = at;
    tail.fadeIn = 0;
    c.length = at - c.start;
    c.fadeOut = 0;
    t.clips.insert(t.clips.begin() + index + 1, std::move(tail));
}
void resetPlugins(const Project& p) {
    for (auto& t : p.tracks)
        for (auto& s : t.rack)
            if (s.unit)
                s.unit->reset();
}
void render(const Project& p, Frame pos, int n, const Input* in, Stereo* out, bool playing, bool click,
            bool restart, Meters* meters, int recordingTrack) {
    std::fill_n(out, n, Stereo{});
    const bool solo =
        std::any_of(p.tracks.begin(), p.tracks.end(), [](const Track& t) { return t.solo; });
    alignas(64) float l[block], r[block];
    // One scratch block for all take stacks, reused across clips and tracks.
    alignas(64) Stereo selection[block];
    for (size_t index = 0; index < p.tracks.size(); ++index) {
        auto& t = p.tracks[index];
        // An armed player needs to see the dry level even with direct hardware monitoring.
        if (t.armed && in && meters) {
            float dry = 0;
            for (int i = 0; i < n; ++i) {
                auto source = t.source(in[i]);
                dry = std::max({dry, std::abs(source.l), std::abs(source.r)});
            }
            peak(meters->tracks[index], dry);
        }
        const bool listen = t.monitor && in;
        if (!playing && !listen)
            continue;
        std::fill_n(l, n, 0);
        std::fill_n(r, n, 0);
        Keys keys;
        bool external = std::any_of(t.rack.begin(), t.rack.end(), [](const Slot& s) {
            return s.unit && s.unit->instrument && !s.bypass;
        });
        if (playing && int(index) != recordingTrack)
            for (auto& c : t.clips)
                mixClip(c, t.voice, pos, n, l, r, external, restart, keys, selection);
        if (listen)
            for (int i = 0; i < n; ++i) {
                auto s = t.source(in[i]);
                l[i] += s.l;
                r[i] += s.r;
            }
        Context ctx{pos, float(p.tempo), playing, keys};
        for (auto& s : t.rack)
            if (!s.bypass && s.unit)
                s.process(l, r, n, ctx);
        if (t.mute || (solo && !t.solo))
            continue;
        float m = 0;
        if (playing && (t.volume.active() || t.balance.active()))
            m = mixAutomated(t, pos, n, l, r, out);
        else {
            float db = playing ? t.db : t.volume.at(pos, t.db),
                  pan = playing ? t.pan : t.balance.at(pos, t.pan);
            float lv = amp(db) * std::min(1.f, 1 - pan);
            float rv = amp(db) * std::min(1.f, 1 + pan);
            for (int i = 0; i < n; ++i) {
                float a = l[i] * lv, b = r[i] * rv;
                out[i].l += a;
                out[i].r += b;
                m = std::max({m, std::abs(a), std::abs(b)});
            }
        }
        if (meters && !(in && t.armed))
            peak(meters->tracks[index], m);
    }
    float left = 0, right = 0, input = 0;
    const Frame beat = p.beat();
    const float level = amp(p.master);
    for (int i = 0; i < n; ++i) {
        if (in)
            for (float s : in[i])
                input = std::max(input, std::abs(s));
        if (click && playing) {
            auto t = (pos + i) % beat;
            if (t < 1200) {
                float freq = ((pos + i) / beat % 4) == 0 ? 1760 : 1175;
                float v = .2f * std::sin(2 * pi * t * freq / rate) * std::exp(-t / 280.f);
                out[i].l += v;
                out[i].r += v;
            }
        }
        out[i] = {clean(level * out[i].l), clean(level * out[i].r)};
        left = std::max(left, std::abs(out[i].l));
        right = std::max(right, std::abs(out[i].r));
    }
    if (meters) {
        peak(meters->left, left);
        peak(meters->right, right);
        peak(meters->input, input);
    }
}
void Engine::publish(const Project& p) {
    auto next = std::make_unique<Project>(p);
    if (current)
        retired.push_back(std::move(current));
    current = std::move(next);
    live.store(current.get());
    collect();
}
void Engine::collect() {
    if (!reading.load())
        retired.clear();
}
void Engine::park() {
    parked.store(true);
    while (reading.load())
        std::this_thread::yield();
}
void Engine::captureState(Project& p) {
    park();
    try {
        for (auto& track : p.tracks)
            for (auto& slot : track.rack) {
                if (!slot.unit || slot.desc.native())
                    continue;
                auto blob = slot.unit->state();
                if (!blob.isEmpty())
                    slot.state = std::move(blob);
            }
    } catch (...) {
        resume();
        throw;
    }
    resume();
}
void Engine::startTake(Recorder& take) {
    park();
    seek(take.start);
    sink = &take;
    playing = true;
    resume();
}
void Engine::stopTake() {
    park();
    sink = nullptr;
    playing = false;
    resume();
}
void Engine::process(const Input* in, Stereo* out, int frames) {
    reading.store(true);
    if (parked.load() || !live.load()) {
        reading.store(false);
        std::fill_n(out, frames, Stereo{});
        return;
    }
#if defined(__SSE__)
    unsigned old = _mm_getcsr();
    _mm_setcsr(old | 0x8040);
#endif
    auto begin = std::chrono::steady_clock::now();
    const Project& p = *live.load();
    auto* take = sink.load();
    auto seek = target.exchange(-1);
    bool play = playing.load();
    bool restart = (seek >= 0 || play != running);
    running = play;
    if (seek >= 0)
        cursor = seek;
    int done = 0;
    const bool cycling = take && take->cycle;
    const Frame left = cycling ? take->start : p.left, right = cycling ? left + take->cycle : p.right;
    const bool repeat = cycling || (!take && p.loop && right > left);
    while (done < frames) {
        int n = std::min(block, frames - done);
        if (play && repeat) {
            if (cursor >= right) {
                cursor = left;
                restart = true;
            }
            n = int(std::min<Frame>(n, right - cursor));
        }
        if (restart)
            resetPlugins(p);
        const auto* input = in ? in + done : nullptr;
        if (input)
            tuner.send(input, n);
        if (take && play && input)
            take->capture(p.tracks[take->track], input, n);
        render(p, cursor, n, input, out + done, play, p.click, restart, &meters,
               cycling ? take->track : -1);
        if (play)
            cursor += n;
        if (cursor >= maxTime && !repeat) {
            cursor = maxTime;
            playing = play = false;
            if (take)
                take->failed = true;
        }
        done += n;
        restart = false;
    }
    if (target.load() < 0)
        position = cursor;
    reading.store(false);
    double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    loadPermille = int(1000. * dt * rate / std::max(frames, 1));
#if defined(__SSE__)
    _mm_setcsr(old);
#endif
}
} // namespace fw
