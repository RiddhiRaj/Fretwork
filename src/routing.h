#pragma once
#include "core.h"
#include <bitset>

namespace fw {
// Source clock. Inserts, faders and the master each see the time of the audio
// reaching them, which may still be on the previous pass through a loop.
struct MixTime {
    Frame position, left = 0, right = 0;
    Frame sinceWrap = -1;
    Frame unwrapped(int delay) const {
        if (sinceWrap < 0)
            return position - delay;
        // Audio from the first pass may precede the loop's left edge.
        if (delay > sinceWrap)
            return right - (delay - sinceWrap);
        if (position - delay >= left)
            return position - delay;
        return right - 1 - (left - 1 - position + delay) % (right - left);
    }
    Frame at(int delay) const { return std::max<Frame>(0, unwrapped(delay)); }
    int span(int delay, int n) const {
        Frame t = unwrapped(delay);
        if (t < 0)
            return int(std::min<Frame>(n, -t));
        if (sinceWrap >= 0)
            return int(std::min<Frame>(n, right - t));
        return n;
    }
};

// Only the audio reader mutates delay lines, scratch and monitor processors.
// Each graph can be reused by consecutive immutable project snapshots.
class MixGraph {
    struct Line {
        std::vector<Stereo> data;
        size_t head = 0, filled = 0;
        void reset() { head = filled = 0; }
        Stereo shift(Stereo value) {
            Stereo delayed{};
            if (filled == data.size())
                delayed = data[head];
            else
                ++filled;
            data[head] = value;
            if (++head == data.size())
                head = 0;
            return delayed;
        }
    };
    struct Route {
        int target = -1;
        bool audible = true;
        Line line;
    };
    struct Insert {
        const Plugin* identity = nullptr;
        unsigned latency = 0;
        int key = -1, arrival = 0;
        bool active = false;
        Line signal, detector;
        std::shared_ptr<Plugin> monitor;
    };
    struct Channel {
        bool solo = false, listen = false, downstreamOfMonitor = false, keyed = false;
        bool externalInstrument = false;
        std::bitset<128> held;
        Voice voice{};
        int arrival = 0, finish = 0;
        Route output;
        std::vector<Route> sends;
        std::vector<Insert> rack;
        std::vector<Stereo> audio;
    };
    std::vector<int> order;
    std::vector<Channel> channels;
    void updateSolo(const Project&);
    bool fastMonitor = false;
    int total = 0;
    int liveIndex = -1;
    std::bitset<maxTracks> livePath;

  public:
    bool fresh = true;
    bool limited = false;
    explicit MixGraph(const Project& p, bool realtime = false);
    bool matches(const Project& p, bool checkLatency = true) const;
    bool latencyChanged() const;
    int latency() const { return total; }
    void reset();
    void process(const Project&, MixTime, int n, const Input*, Stereo*, bool playing, bool click,
                 bool restart, Meters* meters = nullptr, int recordingTrack = -1, bool priming = false,
                 bool drain = false, const Recorder* group = nullptr, LiveInput* live = nullptr);
};
} // namespace fw
