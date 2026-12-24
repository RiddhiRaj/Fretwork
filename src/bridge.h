#pragma once
#include "core.h"
#include <QDataStream>
#include <cstring>

namespace fw {
Slot loadLocal(const Descriptor&, const QByteArray&);
// Only one side owns each audio buffer at a time. A pipe byte hands ownership
// to the other process. Parameters from the editor use independent atomics.
struct BridgePage {
    static constexpr int maxParams = 65536, capacity = maxState + 256 * 1024;
    int frames = 0;
    Frame position = 0;
    float tempo = 120;
    bool playing = false, keyed = false;
    Keys keys;
    alignas(64) float l[block], r[block];
    Stereo key[block];
    float values[maxParams];
    std::atomic<unsigned> latency{0};
    std::atomic<bool> restart{false}, changes{false};
    std::atomic<float> edits[maxParams];
    int size = 0;
    char bytes[capacity];
    void put(const QByteArray& data) {
        if (data.size() > capacity)
            fail("Plug-in metadata too large");
        size = data.size();
        std::memcpy(bytes, data.constData(), size);
    }
    QByteArray get() const {
        int length = size;
        if (length < 0 || length > capacity)
            fail("Invalid plug-in worker reply");
        return QByteArray(bytes, length);
    }
};
static_assert(std::atomic<unsigned>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
} // namespace fw
