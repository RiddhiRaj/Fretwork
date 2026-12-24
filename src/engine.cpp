#include "comp.h"
#include "core.h"
#include "routing.h"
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
void mixClip(const Clip& c, const Track& tr, Frame pos, int n, float* l, float* r, bool external,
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
        const Pad* pad = external ? nullptr : tr.pad(note.pitch);
        bool drum = tr.voice == Voice::Drums;
        Frame duration = pad && drum ? pad->duration(note.pitch, true) : note.length;
        Frame to = std::min(c.end(), onset + duration);
        if (from >= to || from >= pos + n || to < pos)
            continue;
        if (external) {
            if (from >= pos || (restart && to > pos))
                keys.push({int(std::max(from, pos) - pos), note.pitch, note.velocity, true});
            if (to >= pos && to < pos + n)
                keys.push({int(to - pos), note.pitch, 0, false});
        } else {
            Frame begin = std::max(first, from);
            if (to <= begin)
                continue;
            if (pad)
                pad->play(note, begin - onset, int(std::min(to, end) - begin), l + (begin - pos),
                          r + (begin - pos), drum);
            else if (!tr.sampled())
                synth(tr.voice, note, begin - onset, int(std::min(to, end) - begin), l + (begin - pos),
                      r + (begin - pos));
        }
    }
}
Stereo faderGain(float db, float pan) {
    float g = amp(db);
    return {g * std::min(1.f, 1 - pan), g * std::min(1.f, 1 + pan)};
}
void fader(const Track& t, Frame pos, int n, bool playing, float* l, float* r) {
    if (playing && (t.volume.active() || t.balance.active())) {
        alignas(64) float volume[block], pan[block];
        t.volume.fill(pos, {volume, size_t(n)}, t.db);
        t.balance.fill(pos, {pan, size_t(n)}, t.pan);
        for (int i = 0; i < n; ++i) {
            auto gain = faderGain(volume[i], pan[i]);
            l[i] *= gain.l;
            r[i] *= gain.r;
        }
    } else {
        float db = playing ? t.db : t.volume.at(pos, t.db);
        float pan = playing ? t.pan : t.balance.at(pos, t.pan);
        auto gain = faderGain(db, pan);
        for (int i = 0; i < n; ++i) {
            l[i] *= gain.l;
            r[i] *= gain.r;
        }
    }
}
} // namespace
void Keys::push(Key e, bool keepOrder) {
    if (size >= int(events.size()))
        return;
    int j = size++;
    while (j > 0 && (events[j - 1].at > e.at ||
                     (!keepOrder && events[j - 1].at == e.at && !e.down && events[j - 1].down))) {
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
void MixGraph::process(const Project& p, MixTime time, int n, const Input* in, Stereo* out,
                       bool playing, bool click, bool restart, Meters* meters, int recordingTrack,
                       bool priming, bool drain, const Recorder* group, LiveInput* live) {
    int target = live ? live->track.load() : -1;
    if (target != liveIndex) {
        livePath.reset();
        liveIndex = target;
        if (target >= 0 && target < int(channels.size())) {
            livePath.set(target);
            for (int i : order)
                if (livePath[i]) {
                    auto& c = channels[i];
                    if (c.output.target >= 0)
                        livePath.set(c.output.target);
                    for (auto& send : c.sends)
                        livePath.set(send.target);
                }
        }
    }
    std::fill_n(out, n, Stereo{});
    for (int i : order)
        if (channels[i].solo != p.tracks[i].solo) {
            updateSolo(p);
            break;
        }
    for (auto& c : channels)
        if (!c.audio.empty())
            std::fill_n(c.audio.data(), n, Stereo{});
    alignas(64) float l[block], r[block];
    alignas(64) Stereo scratch[block];
    const bool direct = fastMonitor && total && in;
    Frame pos = time.position;
    // Split only at the local time discontinuity. Previous-pass audio may
    // still be reaching a compensated insert after the source has wrapped.
    auto chunks = [&](int delay, auto fn) {
        int at = 0;
        while (at < n) {
            auto now = time;
            if (playing) {
                now.position += at;
                if (now.sinceWrap >= 0)
                    now.sinceWrap += at;
            }
            int count = playing ? now.span(delay, n - at) : n;
            fn(at, count, playing ? now.at(delay) : pos);
            at += count;
        }
    };
    for (int index : order) {
        auto& c = channels[index];
        const Track& t = p.tracks[index];
        if (in && meters && t.armed) {
            float dry = 0;
            for (int i = 0; i < n; ++i) {
                auto s = t.source(in[i]);
                dry = std::max({dry, std::abs(s.l), std::abs(s.r)});
            }
            peak(meters->tracks[index], dry);
        }
        const bool listen = t.monitor && in && !direct;
        if (!playing && !listen && !livePath[index] && !(c.downstreamOfMonitor && in && !direct))
            continue;
        if (t.mixChannel()) {
            for (int i = 0; i < n; ++i) {
                l[i] = c.audio[i].l;
                r[i] = c.audio[i].r;
            }
        } else {
            std::fill_n(l, n, 0);
            std::fill_n(r, n, 0);
        }
        Keys keys;
        // Release notes crossing the right marker without clearing delayed
        // audio still in flight, both on a wrap and at the start of a tail.
        if ((restart || drain) && c.held.any()) {
            for (int pitch = 0; pitch < 128; ++pitch)
                if (c.held[pitch])
                    keys.push({0, pitch, 0, false});
            c.held.reset();
        }
        if (playing && !drain && index != recordingTrack && !t.clips.empty() &&
            !(group && group->includes(index))) {
            for (const auto& clip : t.clips)
                mixClip(clip, t, pos, n, l, r, c.externalInstrument, restart, keys, scratch);
            for (int i = 0; i < keys.size; ++i) {
                auto& e = keys.events[i];
                if (unsigned(e.pitch) < 128)
                    c.held[e.pitch] = e.down;
            }
        }
        if (index == target && live) {
            Key e;
            const bool stop = live->panic.exchange(false);
            // Leave live events queued when a dense playback block fills the plug-in's
            // event list. Losing a release would leave that key held indefinitely.
            const int limit =
                c.externalInstrument ? std::min(128, int(keys.events.size()) - keys.size) : 128;
            for (int count = 0; count < (stop ? 512 : limit) && live->incoming.pop(e); ++count) {
                if (stop)
                    continue;
                auto& note = live->notes[e.pitch];
                if (c.externalInstrument)
                    // A tap may start and end in the same callback. Keep its wire order.
                    keys.push(e, true);
                if (e.down) {
                    Frame length = maxTime;
                    if (auto* pad = t.pad(e.pitch); pad && !c.externalInstrument) {
                        length = pad->duration(e.pitch, t.voice == Voice::Drums);
                    }
                    note = {0, length, e.pitch, e.velocity};
                } else if (t.voice != Voice::Drums || c.externalInstrument)
                    note.length =
                        std::min(note.length, note.start + Frame(c.externalInstrument ? 0 : 256));
            }
            for (auto& note : live->notes) {
                if (note.start >= note.length)
                    continue;
                if (stop) {
                    if (c.externalInstrument) {
                        if (keys.size == int(keys.events.size())) {
                            live->panic = true;
                            continue;
                        }
                        keys.push({0, note.pitch, 0, false}, true);
                    }
                    note = {};
                    continue;
                }
                int count = int(std::min<Frame>(n, note.length - note.start));
                if (!c.externalInstrument) {
                    if (auto* pad = t.pad(note.pitch))
                        pad->play(note, note.start, count, l, r, t.voice == Voice::Drums);
                    else if (!t.sampled())
                        synth(t.voice, note, note.start, count, l, r);
                }
                note.start += count;
            }
        }
        if (listen)
            for (int i = 0; i < n; ++i) {
                auto s = t.source(in[i]);
                l[i] += s.l;
                r[i] += s.r;
            }
        for (size_t j = 0; j < c.rack.size(); ++j) {
            auto& step = c.rack[j];
            if (!step.active)
                continue;
            const auto& slot = t.rack[j];
            std::span<const Stereo> detector;
            if (step.key >= 0) {
                const auto* key = channels[step.key].audio.data();
                if (!step.detector.data.empty()) {
                    for (int i = 0; i < n; ++i)
                        scratch[i] = step.detector.shift(key[i]);
                    key = scratch;
                }
                detector = {key, size_t(n)};
                if (!step.signal.data.empty())
                    for (int i = 0; i < n; ++i) {
                        auto v = step.signal.shift({l[i], r[i]});
                        l[i] = v.l;
                        r[i] = v.r;
                    }
            }
            chunks(step.arrival, [&](int at, int count, Frame f) {
                Keys subset;
                if (count != n)
                    for (int i = 0; i < keys.size; ++i) {
                        auto event = keys.events[i];
                        if (event.at >= at && event.at < at + count) {
                            event.at -= at;
                            subset.events[subset.size++] = event;
                        }
                    }
                Context ctx{f, float(p.tempo), playing, count == n ? keys : subset};
                if (!detector.empty())
                    ctx.sidechain = detector.subspan(at, count);
                ctx.wetOnly = t.voice == Voice::Return;
                slot.process(l + at, r + at, count, ctx);
            });
        }
        // Most strips have one undelayed destination. Combine gain, pan,
        // metering and summing in one pass without writing the scratch back.
        if (c.sends.empty() && !c.keyed && c.output.line.data.empty() && c.output.audible && !t.mute &&
            !t.volume.active() && !t.balance.active()) {
            auto gain = faderGain(t.db, t.pan);
            auto* dest = c.output.target < 0 ? out : channels[c.output.target].audio.data();
            float m = 0;
            for (int i = 0; i < n; ++i) {
                float x = l[i] * gain.l, y = r[i] * gain.r;
                m = std::max({m, std::abs(x), std::abs(y)});
                dest[i].l += x;
                dest[i].r += y;
            }
            if (meters && !(in && t.armed))
                peak(meters->tracks[index], m);
            continue;
        }
        auto route = [&](Route& edge, float gain) {
            if (!edge.audible) {
                // Keep hidden paths in time for the next change of solo.
                if (!edge.line.data.empty())
                    for (int i = 0; i < n; ++i)
                        edge.line.shift(gain == 0 ? Stereo{} : Stereo{l[i] * gain, r[i] * gain});
                return;
            }
            auto* dest = edge.target < 0 ? out : channels[edge.target].audio.data();
            if (edge.line.data.empty()) {
                if (gain == 0)
                    return;
                for (int i = 0; i < n; ++i) {
                    dest[i].l += l[i] * gain;
                    dest[i].r += r[i] * gain;
                }
            } else {
                for (int i = 0; i < n; ++i) {
                    auto s = edge.line.shift(gain == 0 ? Stereo{} : Stereo{l[i] * gain, r[i] * gain});
                    dest[i].l += s.l;
                    dest[i].r += s.r;
                }
            }
        };
        auto sends = [&](bool pre) {
            for (size_t j = 0; j < c.sends.size(); ++j) {
                auto& send = t.sends[j];
                if (send.pre == pre)
                    route(c.sends[j], t.mute ? 0 : amp(send.db));
            }
        };
        if (!c.sends.empty())
            sends(true);
        chunks(c.finish,
               [&](int at, int count, Frame f) { fader(t, f, count, playing, l + at, r + at); });
        if (c.keyed)
            for (int i = 0; i < n; ++i)
                c.audio[i] = t.mute ? Stereo{} : Stereo{l[i], r[i]};
        if (meters && !t.mute && !(in && t.armed)) {
            float m = 0;
            for (int i = 0; i < n; ++i)
                m = std::max({m, std::abs(l[i]), std::abs(r[i])});
            peak(meters->tracks[index], m);
        }
        if (!c.sends.empty())
            sends(false);
        route(c.output, t.mute ? 0 : 1);
    }
    if (priming)
        std::fill_n(out, n, Stereo{});
    // A separate path never runs a plug-in instance twice. Playback and
    // sidechain keys retain their full racks, timing and delay histories.
    if (direct) {
        for (int index : order) {
            auto& c = channels[index];
            auto& t = p.tracks[index];
            if (!t.monitor || t.mute || !c.output.audible)
                continue;
            for (int i = 0; i < n; ++i) {
                auto s = t.source(in[i]);
                l[i] = s.l;
                r[i] = s.r;
            }
            Keys empty;
            Frame at = playing && !priming ? time.at(total) : pos;
            for (size_t j = 0; j < c.rack.size(); ++j)
                if (auto* fx = c.rack[j].monitor.get()) {
                    auto& slot = t.rack[j];
                    fx->process(l, r, n, slot.values,
                                {at, float(p.tempo), playing, empty, slot.automation});
                }
            bool audible = true;
            for (int ch = index; ch >= 0; ch = p.tracks[ch].output) {
                auto& strip = p.tracks[ch];
                if (strip.mute || !channels[ch].output.audible) {
                    audible = false;
                    break;
                }
                fader(strip, at, n, playing, l, r);
            }
            if (audible)
                for (int i = 0; i < n; ++i) {
                    out[i].l += l[i];
                    out[i].r += r[i];
                }
        }
    }
    if (playing)
        pos = time.at(total);

    float left = 0, right = 0, input = 0;
    const Frame beat = p.beat();
    const float level = amp(p.master);
    for (int i = 0; i < n; ++i) {
        if (in)
            for (float s : in[i])
                input = std::max(input, std::abs(s));
        if (click && playing && !priming) {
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
// Stateless convenience for previews and tests. Streaming callers retain one
// graph for the lifetime of the transport or offline export.
void render(const Project& p, Frame pos, int n, const Input* in, Stereo* out, bool playing, bool click,
            bool restart, Meters* meters, int recordingTrack) {
    MixGraph graph(p, true);
    graph.process(p, {pos}, n, in, out, playing, click, restart, meters, recordingTrack);
}
void Engine::publish(const Project& p, bool rebuild) {
    auto next = std::make_unique<Snapshot>();
    next->project = p;
    // Keep the dry recorder continuous. A latency report arriving during a take
    // is applied after stop, even if the user moves a fader in the meantime.
    next->graph = !rebuild && current && current->graph->matches(p, !sink.load())
                      ? current->graph
                      : std::make_shared<MixGraph>(p, true);
    if (current)
        retired.push_back(std::move(current));
    current = std::move(next);
    live.store(current.get());
    collect();
}
int Engine::latency() const {
    if (!current)
        return 0;
    return current->graph->limited ? -1 : current->graph->latency();
}
bool Engine::refreshLatency(const Project& p) {
    if (!current || sink.load())
        return false;
    bool suspended = false;
    try {
        for (auto& t : p.tracks)
            for (auto& s : t.rack)
                if (s.unit && s.unit->restartRequested.exchange(false)) {
                    if (!suspended)
                        park();
                    suspended = true;
                    s.unit->reactivate();
                }
        if (!suspended && current->graph->matches(p))
            return false;
        publish(p, suspended);
    } catch (...) {
        if (suspended)
            resume();
        throw;
    }
    if (suspended)
        resume();
    return true;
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
void Engine::targetMidi(int index) {
    park();
    int previous = midi.track.load();
    if (current && previous >= 0 && previous < int(current->project.tracks.size()))
        for (auto& s : current->project.tracks[previous].rack)
            if (s.unit && s.unit->instrument)
                s.unit->reset();
    midi.incoming.clear();
    midi.notes = {};
    midi.panic = false;
    midi.track = index;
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
    auto& snapshot = *live.load();
    const Project& p = snapshot.project;
    auto& graph = *snapshot.graph;
    auto* take = sink.load();
    auto seek = target.exchange(-1);
    bool play = playing.load();
    const bool cycling = take && take->cycle;
    const Frame left = cycling ? take->start : p.left, right = cycling ? left + take->cycle : p.right;
    const bool repeat = cycling || (!take && !midiRecording.load() && p.loop && right > left);
    const bool loopChanged = lastLeft != (repeat ? left : 0) || lastRight != (repeat ? right : 0);
    lastLeft = repeat ? left : 0;
    lastRight = repeat ? right : 0;
    if (loopChanged)
        sinceWrap = -1;
    bool restart =
        seek >= 0 || play != running || graph.fresh || (play && graph.latency() && loopChanged);
    running = play;
    if (restart) {
        if (seek >= 0)
            heard = seek;
        cursor = heard;
        pending = play ? graph.latency() : 0;
        sinceWrap = -1;
        graph.reset();
        resetPlugins(p);
    }
    int done = 0;
    while (done < frames) {
        int n = std::min(block, frames - done);
        if (play && repeat) {
            if (cursor >= right) {
                cursor = left;
                if (sinceWrap < 0)
                    sinceWrap = 0;
                restart = true;
                // A delayed final beat can still be in flight on a loop wrap.
                if (!graph.latency())
                    resetPlugins(p);
            }
            if (heard >= right)
                heard = left;
            n = int(std::min<Frame>({n, right - cursor, right - heard}));
        }
        if (pending)
            n = std::min(n, pending);
        const auto* input = in ? in + done : nullptr;
        if (input)
            tuner.send(input, n);
        // Start the dry recording with the audible transport, never with
        // the future frames used to fill a compensated playback pipeline.
        if (take && play && input && !pending)
            take->captureGroup(p, input, n);
        graph.process(p, {cursor, left, right, repeat ? sinceWrap : -1}, n, input, out + done, play,
                      p.click, restart, &meters, -1, pending > 0, false, cycling ? take : nullptr,
                      &midi);
        if (play) {
            cursor += n;
            if (sinceWrap >= 0)
                sinceWrap += n;
            if (pending)
                pending -= n;
            else
                heard += n;
        }
        if (heard >= maxTime && !repeat) {
            heard = cursor = maxTime;
            playing = play = false;
            if (take)
                take->failed = true;
        }
        done += n;
        restart = false;
    }
    if (target.load() < 0)
        position = heard;
    reading.store(false);
    double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    loadPermille = int(1000. * dt * rate / std::max(frames, 1));
#if defined(__SSE__)
    _mm_setcsr(old);
#endif
}
} // namespace fw
