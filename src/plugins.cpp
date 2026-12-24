#include "plugins.h"
#include "plugin_paths.h"
#include <ladspa/ladspa.h>
#include <lilv/lilv.h>
#ifdef FW_LEGACY_VST
#include <vestige/aeffectx.h>
#endif
#include <QDir>
#include <QSysInfo>
namespace fw {
namespace {
using World = std::unique_ptr<LilvWorld, decltype(&lilv_world_free)>;
using Node = std::unique_ptr<LilvNode, decltype(&lilv_node_free)>;
struct ControlPlugin : Plugin {
    struct Range {
        int index;
        float min, max;
        bool stepped;
    };
    Ports ports;
    std::vector<Range> ranges;
    std::vector<float> controls;
    int latencyPort = -1;
    void updateLatency() {
        if (latencyPort < 0)
            return;
        float frames = controls[latencyPort];
        unsigned value = std::isfinite(frames) && frames > 0
                             ? unsigned(std::round(std::min(frames, float(10 * rate + 1))))
                             : 0;
        if (latency.load(std::memory_order_relaxed) != value)
            latency.store(value, std::memory_order_relaxed);
    }
    void add(int index, const QString& label, float lo, float hi, float def, bool step) {
        if (!std::isfinite(lo))
            lo = 0;
        if (!std::isfinite(hi) || hi <= lo)
            hi = lo + 1;
        float v = std::isfinite(def) ? std::clamp(def, lo, hi) : lo;
        controls[index] = v;
        params.push_back({label, (v - lo) / (hi - lo)});
        ranges.push_back({index, lo, hi, step});
    }
    float* port(bool input) {
        if (input && ports.inputs == 2 && ports.auxiliary < 2) {
            acceptsSidechain = true;
            return ports.in[2 + ports.auxiliary++];
        }
        auto& n = input ? ports.inputs : ports.outputs;
        if (n >= 2)
            fail("Too many audio ports");
        return input ? ports.in[n++] : ports.out[n++];
    }
    virtual void run(int n) = 0;
    void process(float* l, float* r, int n, std::span<const float> p, const Context& ctx) override {
        for (size_t i = 0; i < ranges.size(); ++i) {
            auto& q = ranges[i];
            float f = q.min + (q.max - q.min) * p[i];
            controls[q.index] = q.stepped ? std::round(f) : f;
        }
        ports.prepare(l, r, n, ctx.sidechain);
        run(n);
        updateLatency();
        ports.finish(l, r, n);
    }
};
struct Lv2 final : ControlPlugin {
    World world{lilv_world_new(), lilv_world_free};
    std::unique_ptr<LilvInstance, decltype(&lilv_instance_free)> instance{nullptr, lilv_instance_free};
    explicit Lv2(const Descriptor& d) {
        name = d.name;
        auto uri = [&](const char* s) { return Node(lilv_new_uri(world.get(), s), lilv_node_free); };
        lilv_world_load_all(world.get());
        const auto* p =
            lilv_plugins_get_by_uri(lilv_world_get_all_plugins(world.get()), uri(d.id.toUtf8()).get());
        if (!p)
            fail("LV2 plug-in missing");
        std::unique_ptr<LilvNodes, decltype(&lilv_nodes_free)> required(
            lilv_plugin_get_required_features(p), lilv_nodes_free);
        if (required && lilv_nodes_size(required.get()))
            fail("LV2 requires additional host features");
        auto input = uri(LV2_CORE__InputPort), audio = uri(LV2_CORE__AudioPort),
             control = uri(LV2_CORE__ControlPort);
        auto integer = uri(LV2_CORE__integer), toggle = uri(LV2_CORE__toggled);
        int count = int(lilv_plugin_get_num_ports(p));
        controls.resize(count);
        std::vector<float> lo(count), hi(count), def(count);
        lilv_plugin_get_port_ranges_float(p, lo.data(), hi.data(), def.data());
        instance.reset(lilv_plugin_instantiate(p, rate, nullptr));
        if (!instance)
            fail("Cannot instantiate LV2");
        for (int i = 0; i < count; ++i) {
            auto q = lilv_plugin_get_port_by_index(p, i);
            bool in = lilv_port_is_a(p, q, input.get());
            if (lilv_port_is_a(p, q, audio.get()))
                lilv_instance_connect_port(instance.get(), i, port(in));
            else if (lilv_port_is_a(p, q, control.get())) {
                if (in) {
                    Node label(lilv_port_get_name(p, q), lilv_node_free);
                    add(i,
                        label ? QString::fromUtf8(lilv_node_as_string(label.get()))
                              : QString::number(i),
                        lo[i], hi[i], def[i],
                        lilv_port_has_property(p, q, integer.get()) ||
                            lilv_port_has_property(p, q, toggle.get()));
                }
                lilv_instance_connect_port(instance.get(), i, &controls[i]);
            } else
                fail("LV2 requires unsupported ports");
        }
        ports.validate();
        lilv_instance_activate(instance.get());
        if (lilv_plugin_has_latency(p)) {
            auto port = lilv_plugin_get_latency_port_index(p);
            if (port < controls.size()) {
                latencyPort = int(port);
                run(0);
                updateLatency();
            }
        }
    }
    void reset() override {
        lilv_instance_deactivate(instance.get());
        lilv_instance_activate(instance.get());
    }
    ~Lv2() override { lilv_instance_deactivate(instance.get()); }
    void run(int n) override { lilv_instance_run(instance.get(), n); }
};
using LadFn = const LADSPA_Descriptor* (*)(unsigned long);
struct Ladspa final : ControlPlugin {
    Library lib;
    const LADSPA_Descriptor* desc = nullptr;
    LADSPA_Handle handle = nullptr;
    explicit Ladspa(const Descriptor& d) : lib(d.path) {
        name = d.name;
        auto fn = lib.symbol<LadFn>("ladspa_descriptor");
        if (!fn)
            fail("No LADSPA entry");
        for (int i = 0; i < 4096; ++i) {
            auto q = fn(i);
            if (!q)
                break;
            if (QString::number(q->UniqueID) == d.id) {
                desc = q;
                break;
            }
        }
        if (!desc)
            fail("Missing LADSPA descriptor");
        controls.resize(desc->PortCount);
        std::vector<float*> data;
        for (unsigned i = 0; i < desc->PortCount; ++i) {
            auto f = desc->PortDescriptors[i];
            bool in = LADSPA_IS_PORT_INPUT(f);
            if (LADSPA_IS_PORT_AUDIO(f))
                data.push_back(port(in));
            else {
                data.push_back(&controls[i]);
                if (!in) {
                    if (QString::fromUtf8(desc->PortNames[i])
                            .trimmed()
                            .compare("latency", Qt::CaseInsensitive) == 0)
                        latencyPort = int(i);
                    continue;
                }
                auto& hint = desc->PortRangeHints[i];
                auto h = hint.HintDescriptor;
                float mult = LADSPA_IS_HINT_SAMPLE_RATE(h) ? rate : 1;
                float lo = LADSPA_IS_HINT_BOUNDED_BELOW(h) ? hint.LowerBound * mult : 0;
                float hi = LADSPA_IS_HINT_BOUNDED_ABOVE(h) ? hint.UpperBound * mult : 1;
                float v = 0;
                if (LADSPA_IS_HINT_DEFAULT_MINIMUM(h))
                    v = lo;
                if (LADSPA_IS_HINT_DEFAULT_MAXIMUM(h))
                    v = hi;
                if (LADSPA_IS_HINT_DEFAULT_LOW(h))
                    v = lo + (hi - lo) * .25f;
                if (LADSPA_IS_HINT_DEFAULT_MIDDLE(h))
                    v = (lo + hi) * .5f;
                if (LADSPA_IS_HINT_DEFAULT_HIGH(h))
                    v = lo + (hi - lo) * .75f;
                if (LADSPA_IS_HINT_DEFAULT_1(h))
                    v = 1;
                if (LADSPA_IS_HINT_DEFAULT_100(h))
                    v = 100;
                if (LADSPA_IS_HINT_DEFAULT_440(h))
                    v = 440;
                add(i, desc->PortNames[i], lo, hi, v,
                    LADSPA_IS_HINT_INTEGER(h) || LADSPA_IS_HINT_TOGGLED(h));
            }
        }
        ports.validate();
        handle = desc->instantiate(desc, rate);
        if (!handle)
            fail("Cannot create LADSPA instance");
        for (size_t i = 0; i < data.size(); ++i)
            desc->connect_port(handle, i, data[i]);
        if (desc->activate)
            desc->activate(handle);
        if (latencyPort >= 0) {
            run(1);
            updateLatency();
            reset();
        }
    }
    void reset() override {
        if (desc->activate) {
            if (desc->deactivate)
                desc->deactivate(handle);
            desc->activate(handle);
        }
    }
    ~Ladspa() override {
        if (desc->deactivate)
            desc->deactivate(handle);
        desc->cleanup(handle);
    }
    void run(int n) override { desc->run(handle, n); }
};
#ifdef FW_LEGACY_VST
using LegacyEntry = AEffect* (*)(audioMasterCallback);
LegacyEntry legacyEntry(const Library& lib, const QString& file) {
    if (auto entry = lib.symbol<LegacyEntry>("VSTPluginMain"))
        return entry;
    // Older Linux hosts and DPF use the original "main" alias. Restrict
    // fallback to VST candidates so other types of .so keep their own ABI.
    if (file.endsWith("-vst.so", Qt::CaseInsensitive) || file.contains("/vst/", Qt::CaseInsensitive) ||
        file.contains("/.vst/"))
        return lib.symbol<LegacyEntry>("main");
    return nullptr;
}
struct Legacy final : Plugin {
    Library lib;
    AEffect* fx = nullptr;
    Ports ports;
    VstTimeInfo timing{};
    std::vector<float> last;
    bool opened = false;
    void editorValues(std::span<const float> values) override {
        for (size_t i = 0; i < values.size(); ++i)
            fx->setParameter(fx, int(i), values[i]);
    }
    bool supportsEditor() override { return fx->flags & effFlagsHasEditor; }
    bool attachEditor(uintptr_t parent) override {
        if (!(fx->flags & effFlagsHasEditor))
            return false;
        struct Bounds {
            int16_t top, left, bottom, right;
        };
        Bounds* rect = nullptr;
        call(effEditGetRect, 0, 0, &rect);
        if (rect && resizeView)
            resizeView(rect->right - rect->left, rect->bottom - rect->top);
        opened = call(effEditOpen, 0, 0, reinterpret_cast<void*>(parent)) != 0;
        if (!opened)
            return false;
        rect = nullptr;
        call(effEditGetRect, 0, 0, &rect);
        if (rect && resizeView)
            resizeView(rect->right - rect->left, rect->bottom - rect->top);
        return true;
    }
    void detachEditor() override {
        if (opened)
            call(effEditClose);
        opened = false;
    }
    void idle() override {
        if (opened)
            call(effEditIdle);
    }
    static intptr_t host(AEffect* f, int op, int index, intptr_t value, void* ptr, float param) {
        auto* self = f ? static_cast<Legacy*>(f->user) : nullptr;
        switch (op) {
        case audioMasterAutomate:
            if (self && self->edited)
                self->edited(index, param);
            return 1;
        case audioMasterSizeWindow:
            if (!self || !self->resizeView)
                return 0;
            self->resizeView(index, int(value));
            return 1;
        case audioMasterVersion:
            return 2400;
        case audioMasterGetSampleRate:
            return rate;
        case audioMasterGetBlockSize:
            return block;
        case audioMasterIOChanged:
            if (f && f->user)
                static_cast<Legacy*>(f->user)->updateLatency();
            return 1;
        case audioMasterGetTime:
            return f && f->user ? reinterpret_cast<intptr_t>(&static_cast<Legacy*>(f->user)->timing)
                                : 0;
        case audioMasterGetVendorString:
        case audioMasterGetProductString:
            if (ptr)
                std::strcpy(static_cast<char*>(ptr), "Fretwork");
            return 1;
        default:
            return 0;
        }
    }
    intptr_t call(int opcode, int index = 0, intptr_t value = 0, void* data = nullptr, float arg = 0) {
        return fx->dispatcher(fx, opcode, index, value, data, arg);
    }
    void updateLatency() {
        // VeSTige leaves the ABI's initialDelay and quality fields unnamed.
        int32_t frames = 0;
        std::memcpy(&frames, fx->empty3, sizeof frames);
        latency = unsigned(std::max(0, frames));
    }
    explicit Legacy(const Descriptor& d) : lib(d.path) {
        auto entry = legacyEntry(lib, d.path);
        if (!entry || !(fx = entry(host)) || fx->magic != kEffectMagic)
            fail("Invalid legacy module");
        fx->user = this;
        call(effOpen);
        try {
            ports.inputs = fx->numInputs;
            if (ports.inputs == 3 || ports.inputs == 4) {
                ports.auxiliary = ports.inputs - 2;
                ports.inputs = 2;
                acceptsSidechain = true;
            }
            ports.outputs = fx->numOutputs;
            ports.validate();
            if (!fx->processReplacing || fx->numParams < 0 || fx->numParams > 65536)
                fail("Legacy layout unsupported");
            call(effSetSampleRate, 0, 0, nullptr, rate);
            call(effSetBlockSize, 0, block);
            char label[256]{};
            call(effGetEffectName, 0, 0, label);
            name = *label ? QString::fromUtf8(label) : QFileInfo(d.path).baseName();
            instrument = (fx->flags & effFlagsIsSynth) || !ports.inputs;
            for (int i = 0; i < fx->numParams; ++i) {
                label[0] = 0;
                call(effGetParamName, i, 0, label);
                params.push_back({*label ? QString::fromUtf8(label) : QString::number(i + 1),
                                  fx->getParameter(fx, i)});
            }
            last.assign(params.size(), -1);
            call(effMainsChanged, 0, 1);
            updateLatency();
        } catch (...) {
            call(effClose);
            throw;
        }
    }
    ~Legacy() override {
        detachEditor();
        call(effMainsChanged);
        call(effClose);
    }
    void send(int at, int status, int note, int velocity) {
        VstMidiEvent e{};
        e.type = kVstMidiType;
        e.byteSize = sizeof(e);
        e.deltaFrames = at;
        e.midiData[0] = char(status);
        e.midiData[1] = char(note);
        e.midiData[2] = char(velocity);
        VstEvents m{};
        m.numEvents = 1;
        m.events[0] = reinterpret_cast<VstEvent*>(&e);
        call(effProcessEvents, 0, 0, &m);
    }
    void reset() override {
        if (instrument)
            send(0, 0xb0, 123, 0);
    }
    void process(float* l, float* r, int n, std::span<const float> p, const Context& ctx) override {
        timing.sampleRate = rate;
        timing.samplePos = ctx.position;
        timing.tempo = ctx.tempo;
        timing.ppqPos = ctx.position * double(ctx.tempo) / (60. * rate);
        timing.flags = kVstTempoValid | kVstPpqPosValid | (ctx.playing ? kVstTransportPlaying : 0);
        for (size_t i = 0; i < p.size(); ++i)
            if (p[i] != last[i])
                fx->setParameter(fx, i, last[i] = p[i]);
        for (int i = 0; i < ctx.keys.size; ++i) {
            auto& e = ctx.keys.events[i];
            send(e.at, e.down ? 0x90 : 0x80, e.pitch, int(e.velocity * 127));
        }
        ports.prepare(l, r, n, ctx.sidechain);
        fx->processReplacing(fx, ports.in, ports.out, n);
        ports.finish(l, r, n);
    }
};
#endif
} // namespace
std::vector<Descriptor> scanLV2() {
    World world(lilv_world_new(), lilv_world_free);
    lilv_world_load_all(world.get());
    auto plugins = lilv_world_get_all_plugins(world.get());
    std::vector<Descriptor> list;
    LILV_FOREACH(plugins, it, plugins) {
        auto p = lilv_plugins_get(plugins, it);
        Node name(lilv_plugin_get_name(p), lilv_node_free);
        if (name)
            list.push_back(
                {"LV2", {}, lilv_node_as_uri(lilv_plugin_get_uri(p)), lilv_node_as_string(name.get())});
    }
    return list;
}
std::vector<Descriptor> scanFile(const QString& file) {
    const auto path = pluginBinary(file);
    if (path.endsWith(".clap", Qt::CaseInsensitive))
        return scanClap(path);
    if (path.endsWith(".vst3", Qt::CaseInsensitive) || path.contains(".vst3/"))
        return scanVst(path);
    Library lib(path);
    std::vector<Descriptor> list;
    if (auto fn = lib.symbol<LadFn>("ladspa_descriptor")) {
        for (int i = 0; i < 4096; ++i) {
            auto d = fn(i);
            if (!d)
                break;
            list.push_back({"LADSPA", path, QString::number(d->UniqueID), d->Name});
        }
    }
#ifdef FW_LEGACY_VST
    if (legacyEntry(lib, path)) {
        Descriptor d{"VST2", path, {}, {}};
        Legacy fx(d);
        d.name = fx.name;
        list.push_back(d);
    }
#endif
    if (lib.symbol<void*>("GetPluginFactory"))
        return scanVst(path);
    return list;
}
QStringList pluginFiles(const QStringList& extra) {
    QStringList paths = extra;
    paths << pluginHome() + "/native/usr/lib" << windowsRoots();
    for (QString format : {"vst3", "clap", "vst", "ladspa"}) {
        paths << QDir::homePath() + "/." + format << QDir::homePath() + "/.local/lib/" + format
              << "/usr/lib/" + format << "/usr/local/lib/" + format
              << "/usr/lib/" + QSysInfo::currentCpuArchitecture() + "-linux-gnu/" + format;
        paths += qEnvironmentVariable((format.toUpper() + "_PATH").toLatin1())
                     .split(':', Qt::SkipEmptyParts);
    }
    return discoverPlugins(paths);
}
Slot loadLocal(const Descriptor& d, const QByteArray& state) {
    Slot s;
    s.desc = d;
    s.state = state;
    if (d.native())
        s.unit = makeBuiltin(d.id);
    else if (d.format == "VST3")
        s.unit = makeVst(d, state);
    else if (d.format == "CLAP")
        s.unit = makeClap(d, state);
    else if (d.format == "LV2")
        s.unit = std::make_shared<Lv2>(d);
    else if (d.format == "LADSPA")
        s.unit = std::make_shared<Ladspa>(d);
#ifdef FW_LEGACY_VST
    else if (d.format == "VST2")
        s.unit = std::make_shared<Legacy>(d);
#endif
    else
        fail("Unsupported format " + d.format);
    for (auto& param : s.unit->params)
        s.values.push_back(std::isfinite(param.initial) ? std::clamp(param.initial, 0.f, 1.f) : 0);
    if (!d.native())
        s.unit->parameterScratch.resize(s.values.size());
    return s;
}
} // namespace fw
