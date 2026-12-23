#include <cstdint>
#include <cstring>
#include <ladspa/ladspa.h>
#include <lv2/core/lv2.h>
#ifdef FW_LEGACY_VST
#include <vestige/aeffectx.h>
#endif
struct Gain {
    float* ports[5]{};
    void process(unsigned long count) {
        for (int c = 0; c < 2; ++c)
            for (unsigned long i = 0; i < count; ++i)
                ports[c + 2][i] = ports[c][i] * ports[4][0];
    }
};
extern "C" const LADSPA_Descriptor* ladspa_descriptor(unsigned long n) {
    static LADSPA_PortDescriptor flags[]{9, 9, 10, 10, 5};
    static const char* names[]{"left", "right", "out1", "out2", "Gain"};
    static LADSPA_PortRangeHint hints[5]{
        {},
        {},
        {},
        {},
        {LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_MIDDLE, 0, 1}};
    static LADSPA_Descriptor d{};
    d.Name = "Gain";
    d.Label = "gain";
    d.UniqueID = 420711;
    d.PortCount = 5;
    d.PortNames = names;
    d.PortDescriptors = flags;
    d.PortRangeHints = hints;
    d.instantiate = [](const LADSPA_Descriptor*, unsigned long) -> void* { return new Gain; };
    d.connect_port = [](void* h, unsigned long i, float* p) { static_cast<Gain*>(h)->ports[i] = p; };
    d.run = [](void* h, unsigned long n) { static_cast<Gain*>(h)->process(n); };
    d.cleanup = [](void* h) { delete static_cast<Gain*>(h); };
    return n ? nullptr : &d;
}
extern "C" const LV2_Descriptor* lv2_descriptor(uint32_t n) {
    static LV2_Descriptor d{};
    d.URI = "urn:fretwork:gain";
    d.instantiate = [](const LV2_Descriptor*, double, const char*, const LV2_Feature* const*) -> void* {
        return new Gain;
    };
    d.connect_port = [](void* h, uint32_t i, void* p) {
        static_cast<Gain*>(h)->ports[i] = static_cast<float*>(p);
    };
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
    fx->numInputs = fx->numOutputs = 2;
    fx->numParams = 1;
    fx->unknown_float = .5f;
    fx->dispatcher = [](AEffect* f, int code, int, intptr_t, void* ptr, float) -> intptr_t {
        if (code == effGetParamName || code == effGetEffectName)
            std::strcpy(static_cast<char*>(ptr), "Gain");
        if (code == effClose)
            delete f;
        return 1;
    };
    fx->getParameter = [](AEffect* f, int) { return f->unknown_float; };
    fx->setParameter = [](AEffect* f, int, float v) { f->unknown_float = v; };
    fx->processReplacing = [](AEffect* f, float** in, float** out, int n) {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < n; ++i)
                out[c][i] = in[c][i] * f->unknown_float;
    };
    return fx;
}
#endif
