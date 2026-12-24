#include "fixture_delay.h"
#include <cstdint>
#include <cstring>
#include <ladspa/ladspa.h>
#include <lv2/core/lv2.h>
#ifdef FW_LEGACY_VST
#include <vestige/aeffectx.h>
#endif
struct Gain {
    static constexpr int count = FixtureDelay::frames ? 8 : 5;
    float* ports[count]{};
    FixtureDelay delay;
    void process(unsigned long count) {
        if constexpr (FixtureDelay::frames)
            *ports[7] = FixtureDelay::frames;
        for (int c = 0; c < 2; ++c)
            for (unsigned long i = 0; i < count; ++i) {
                float key = FixtureDelay::frames ? ports[c + 5][i] : 0;
                ports[c + 2][i] = delay.tick(c, ports[c][i] * ports[4][0], key);
            }
    }
};
extern "C" const LADSPA_Descriptor* ladspa_descriptor(unsigned long n) {
    static LADSPA_PortDescriptor flags[]{9, 9, 10, 10, 5, 9, 9, 6};
    static const char* names[]{"left", "right", "out1", "out2", "Gain", "Key L", "Key R", "latency"};
    static LADSPA_PortRangeHint hints[8]{
        {},
        {},
        {},
        {},
        {LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_MIDDLE, 0, 1}};
    static LADSPA_Descriptor d{};
    d.Name = "Gain";
    d.Label = "gain";
    d.UniqueID = 420711;
    d.PortCount = Gain::count;
    d.PortNames = names;
    d.PortDescriptors = flags;
    d.PortRangeHints = hints;
    d.instantiate = [](const LADSPA_Descriptor*, unsigned long) -> void* { return new Gain; };
    d.connect_port = [](void* h, unsigned long i, float* p) { static_cast<Gain*>(h)->ports[i] = p; };
    d.activate = [](void* h) { static_cast<Gain*>(h)->delay = {}; };
    d.run = [](void* h, unsigned long n) { static_cast<Gain*>(h)->process(n); };
    d.cleanup = [](void* h) { delete static_cast<Gain*>(h); };
    return n ? nullptr : &d;
}
extern "C" const LV2_Descriptor* lv2_descriptor(uint32_t n) {
    static LV2_Descriptor d{};
    d.URI = FixtureDelay::frames ? "urn:fretwork:routed" : "urn:fretwork:gain";
    d.instantiate = [](const LV2_Descriptor*, double, const char*, const LV2_Feature* const*) -> void* {
        return new Gain;
    };
    d.connect_port = [](void* h, uint32_t i, void* p) {
        static_cast<Gain*>(h)->ports[i] = static_cast<float*>(p);
    };
    d.activate = [](void* h) { static_cast<Gain*>(h)->delay = {}; };
    d.run = [](void* h, uint32_t n) { static_cast<Gain*>(h)->process(n); };
    d.cleanup = [](void* h) { delete static_cast<Gain*>(h); };
    return n ? nullptr : &d;
}
#ifdef FW_LEGACY_VST
extern "C" AEffect* VSTPluginMain(audioMasterCallback host) {
    if (host(nullptr, audioMasterVersion, 0, 0, nullptr, 0) < 2400)
        return nullptr;
    auto* fx = new AEffect{};
    fx->magic = kEffectMagic;
    fx->numInputs = 2 * FixtureDelay::buses;
    fx->numOutputs = 2;
    fx->ptr3 = new FixtureDelay;
    int32_t latency = FixtureDelay::frames;
    std::memcpy(fx->empty3, &latency, sizeof latency);
    fx->numParams = 1;
    fx->flags |= effFlagsHasEditor;
    fx->ptr1 = reinterpret_cast<void*>(host);
    fx->unknown_float = .5f;
    fx->dispatcher = [](AEffect* f, int code, int, intptr_t, void* ptr, float) -> intptr_t {
        if (code == effEditGetRect) {
            static int16_t bounds[]{0, 0, 240, 400};
            *static_cast<int16_t**>(ptr) = bounds;
        }
        if (code == effEditOpen && ptr)
            reinterpret_cast<audioMasterCallback>(f->ptr1)(f, audioMasterAutomate, 0, 0, nullptr,
                                                           .375f);
        if (code == effGetParamName || code == effGetEffectName)
            std::strcpy(static_cast<char*>(ptr), "Gain");
        if (code == effMainsChanged)
            *static_cast<FixtureDelay*>(f->ptr3) = {};
        if (code == effClose) {
            delete static_cast<FixtureDelay*>(f->ptr3);
            delete f;
        }
        return 1;
    };
    fx->getParameter = [](AEffect* f, int) { return f->unknown_float; };
    fx->setParameter = [](AEffect* f, int, float v) { f->unknown_float = v; };
    fx->processReplacing = [](AEffect* f, float** in, float** out, int n) {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i) {
                float key = FixtureDelay::frames ? in[c + 2][i] : 0;
                out[c][i] =
                    static_cast<FixtureDelay*>(f->ptr3)->tick(c, in[c][i] * f->unknown_float, key);
            }
    };
    return fx;
}
#endif
