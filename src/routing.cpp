#include "routing.h"

namespace fw {
namespace {
template <class Transform> void remap(Project& p, Transform map) {
    for (auto& t : p.tracks) {
        if (t.output >= 0)
            t.output = map(t.output);
        for (auto& send : t.sends)
            send.target = map(send.target);
        std::erase_if(t.sends, [](const Send& s) { return s.target < 0; });
        for (auto& s : t.rack)
            if (s.sidechain >= 0)
                s.sidechain = map(s.sidechain);
    }
}
} // namespace
void Project::swapTracks(int a, int b) {
    std::swap(tracks.at(a), tracks.at(b));
    remap(*this, [=](int i) { return i == a ? b : i == b ? a : i; });
}
void Project::removeTrack(int index) {
    if (index < 0 || index >= int(tracks.size()) || tracks.size() == 1)
        fail("Cannot remove this track");
    tracks.erase(tracks.begin() + index);
    remap(*this, [=](int i) { return i == index ? -1 : i - (i > index); });
}

std::vector<int> Project::routingOrder() const {
    const int count = int(tracks.size());
    if (count > maxTracks)
        fail("Too many mixer channels");
    std::array<std::bitset<maxTracks>, maxTracks> upstream{};
    auto valid = [count](int i) { return i >= 0 && i < count; };
    for (int i = 0; i < count; ++i) {
        const auto& t = tracks[i];
        if (t.mixChannel() && (!t.clips.empty() || t.armed || t.monitor))
            fail("Buses and returns cannot hold clips or record input");
        if (t.output != -1) {
            if (!valid(t.output) || tracks[t.output].voice != Voice::Bus)
                fail("Choose a bus or the master output");
            upstream[t.output].set(i);
        }
        std::bitset<maxTracks> destinations;
        for (auto& send : t.sends) {
            if (!valid(send.target) || tracks[send.target].voice != Voice::Return ||
                !std::isfinite(send.db) || send.db < -60 || send.db > 12 || destinations[send.target])
                fail("Invalid or duplicate return send");
            destinations.set(send.target);
            upstream[send.target].set(i);
        }
        for (auto& slot : t.rack) {
            if (slot.unit && slot.unit->instrument && t.mixChannel())
                fail("An instrument needs an instrument track");
            if (slot.sidechain == -1)
                continue;
            if (!valid(slot.sidechain) || (slot.unit && !slot.unit->acceptsSidechain))
                fail("Invalid sidechain source or unsupported insert");
            // Include bypassed and offline inserts so restoring one is always safe.
            upstream[i].set(slot.sidechain);
        }
    }
    std::vector<int> sorted;
    sorted.reserve(count);
    std::bitset<maxTracks> ready;
    while (int(sorted.size()) < count) {
        auto prior = sorted.size();
        for (int i = 0; i < count; ++i)
            if (!ready[i] && (upstream[i] & ~ready).none()) {
                ready.set(i);
                sorted.push_back(i);
            }
        if (prior == sorted.size())
            fail("This routing creates a feedback loop. Check outputs, sends and sidechains.");
    }
    return sorted;
}

MixGraph::MixGraph(const Project& p, bool realtime)
    : order(p.routingOrder()), channels(p.tracks.size()), fastMonitor(realtime && p.lowLatency) {
    for (int i : order) {
        auto& t = p.tracks[i];
        auto& c = channels[i];
        c.voice = t.voice;
        c.listen = t.monitor;
        c.output.target = t.output;
        c.sends.resize(t.sends.size());
        for (size_t j = 0; j < t.sends.size(); ++j)
            c.sends[j].target = t.sends[j].target;
        c.rack.resize(t.rack.size());
        for (size_t j = 0; j < t.rack.size(); ++j) {
            auto& s = t.rack[j];
            auto& step = c.rack[j];
            step.identity = s.unit.get();
            if (!realtime && s.unit && s.unit->failed && !s.bypass)
                fail("Restart or bypass the failed plug-in before export.");
            step.active = s.unit && !s.bypass && !s.unit->failed;
            if (s.unit && !s.bypass && s.unit->instrument)
                c.externalInstrument = true;
            step.latency = step.active ? s.unit->latency.load() : 0;
            step.key = s.sidechain;
            if (step.active && step.key >= 0) {
                channels[step.key].keyed = true;
            }
        }
    }
    auto routes = [](Channel& c, auto fn) {
        fn(c.output);
        for (auto& s : c.sends)
            fn(s);
    };
    updateSolo(p);
    // Bound memory even if a third-party processor reports UINT_MAX.
    constexpr int limit = 10 * rate;
    for (int i : order) {
        auto& c = channels[i];
        if (c.keyed || p.tracks[i].mixChannel())
            c.audio.resize(block);
        int time = c.arrival;
        for (auto& step : c.rack) {
            if (step.active && step.key >= 0)
                time = std::max(time, channels[step.key].finish);
            step.arrival = time;
            time = std::min(limit + 1, time + int(std::min(step.latency, unsigned(limit + 1))));
        }
        c.finish = time;
        routes(c, [&](Route& r) {
            if (r.target >= 0 && (c.listen || c.downstreamOfMonitor))
                channels[r.target].downstreamOfMonitor = true;
            auto& dest = r.target < 0 ? total : channels[r.target].arrival;
            dest = std::max(dest, time);
        });
    }
    size_t samples = 0;
    auto configure = [&](bool allocate) {
        auto prepare = [&](Line& line, int count) {
            if (allocate)
                line.data.resize(count);
            else
                samples += count;
        };
        for (int i : order) {
            auto& c = channels[i];
            int time = c.arrival;
            for (size_t j = 0; j < c.rack.size(); ++j) {
                auto& step = c.rack[j];
                if (!step.active)
                    continue;
                if (step.key >= 0) {
                    prepare(step.signal, step.arrival - time);
                    prepare(step.detector, step.arrival - channels[step.key].finish);
                }
                time = step.arrival + int(step.latency);
                const auto& s = p.tracks[i].rack[j];
                if (allocate && fastMonitor && total && c.listen && s.desc.native() && step.key < 0)
                    step.monitor = makeBuiltin(s.desc.id);
            }
            routes(c, [&](Route& r) {
                prepare(r.line, (r.target < 0 ? total : channels[r.target].arrival) - c.finish);
            });
        }
    };
    if (total <= limit)
        configure(false);
    if (total > limit || samples > 8 * 1024 * 1024) {
        if (!realtime)
            fail("Plug-in compensation exceeds 10 seconds or 64 MiB. Bypass high-latency inserts.");
        limited = true;
        total = 0;
        for (auto& c : channels) {
            c.finish = c.arrival = 0;
            for (auto& s : c.rack)
                s.arrival = 0;
        }
    } else
        configure(true);
}
void MixGraph::updateSolo(const Project& p) {
    std::bitset<maxTracks> soloInputs, soloOutputs, detectors;
    auto routes = [](Channel& c, auto fn) {
        fn(c.output);
        for (auto& s : c.sends)
            fn(s);
    };
    for (int i : order) {
        auto& c = channels[i];
        c.solo = p.tracks[i].solo;
        if (c.solo)
            soloInputs.set(i);
        if (c.keyed)
            detectors.set(i);
        routes(c, [](Route& r) { r.audible = true; });
    }
    // Solo a bus to hear its inputs, or a source to hear its downstream
    // processing. Don't open unrelated siblings on a shared destination.
    if (soloInputs.any()) {
        soloOutputs = soloInputs;
        for (int i : order)
            routes(channels[i], [&](Route& r) {
                if (r.target >= 0 && soloOutputs[i])
                    soloOutputs.set(r.target);
            });
        for (auto it = order.rbegin(); it != order.rend(); ++it) {
            int i = *it;
            routes(channels[i], [&](Route& r) {
                if (r.target < 0)
                    return;
                if (soloInputs[r.target])
                    soloInputs.set(i);
                if (detectors[r.target] && !soloOutputs[r.target])
                    detectors.set(i);
            });
        }
        for (int i : order)
            routes(channels[i], [&](Route& r) {
                r.audible = soloOutputs[i] ||
                            (r.target >= 0 &&
                             (soloInputs[r.target] || (detectors[r.target] && !soloOutputs[r.target])));
            });
    }
}

bool MixGraph::latencyChanged() const {
    for (auto& c : channels)
        for (auto& step : c.rack)
            if (step.active &&
                (step.identity->failed || step.identity->latency.load() != step.latency ||
                 step.identity->restartRequested.load()))
                return true;
    return false;
}
bool MixGraph::matches(const Project& p, bool checkLatency) const {
    if (fastMonitor != p.lowLatency || channels.size() != p.tracks.size())
        return false;
    for (size_t i = 0; i < channels.size(); ++i) {
        auto& t = p.tracks[i];
        auto& c = channels[i];
        if (c.voice != t.voice || c.listen != t.monitor || c.output.target != t.output ||
            c.sends.size() != t.sends.size() || c.rack.size() != t.rack.size())
            return false;
        for (size_t j = 0; j < c.sends.size(); ++j)
            if (c.sends[j].target != t.sends[j].target)
                return false;
        for (size_t j = 0; j < c.rack.size(); ++j) {
            auto& s = t.rack[j];
            auto& step = c.rack[j];
            if (step.identity != s.unit.get() || step.key != s.sidechain ||
                step.active !=
                    bool(s.unit && !s.bypass && (checkLatency ? !s.unit->failed : step.active)) ||
                (checkLatency && step.active && step.latency != s.unit->latency.load()))
                return false;
        }
    }
    return true;
}
void MixGraph::reset() {
    fresh = false;
    for (auto& c : channels) {
        c.held.reset();
        c.output.line.reset();
        for (auto& s : c.sends)
            s.line.reset();
        for (auto& s : c.rack) {
            s.signal.reset();
            s.detector.reset();
            if (s.monitor)
                s.monitor->reset();
        }
    }
}
} // namespace fw
