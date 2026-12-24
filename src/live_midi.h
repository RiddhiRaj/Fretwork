#pragma once
#include "core.h"
namespace fw {
// One keyboard or controller, on the GUI thread. Timestamps use the audible
// transport, so recording never includes the PDC prefill.
struct MidiPerformance {
    struct Held {
        Frame start = -1;
        float velocity = 0;
        bool deferred = false;
    };
    std::array<Held, 128> held{};
    bool sustain = false;
    Frame start = -1;
    Clip take;
    std::function<void(int, float)> note;
    std::function<void(int, int)> control;
    void input(int status, int data, int value, Frame at);
    void panic(Frame at);
    void begin(Frame at);
    Clip finish(Frame at);
};
} // namespace fw
