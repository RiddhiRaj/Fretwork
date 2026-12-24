#include "plugins.h"
#include <clap/entry.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/latency.h>
#include <clap/ext/note-ports.h>
#include <clap/ext/params.h>
#include <clap/ext/state.h>
#include <clap/factory/plugin-factory.h>
#include <map>
namespace fw {
namespace {
struct Module {
    Library lib;
    const clap_plugin_entry_t* entry;
    const clap_plugin_factory_t* factory;
    explicit Module(const QString& path) : lib(path) {
        entry = lib.symbol<const clap_plugin_entry_t*>("clap_entry");
        if (!entry || !clap_version_is_compatible(entry->clap_version) || !entry->init(path.toUtf8()))
            fail("CLAP initialization failed");
        factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
        if (!factory) {
            entry->deinit();
            fail("Missing CLAP factory");
        }
    }
    ~Module() { entry->deinit(); }
};
std::shared_ptr<Module> acquire(const QString& path) {
    static std::map<QString, std::weak_ptr<Module>> cache;
    auto& ref = cache[path];
    if (auto old = ref.lock())
        return old;
    auto mod = std::make_shared<Module>(path);
    ref = mod;
    return mod;
}
struct Clap final : Plugin {
    std::shared_ptr<Module> module;
    const clap_plugin_t* plug = nullptr;
    std::atomic<bool> callback{false};
    bool active = false, started = false, midi = false;
    clap_host_t host{
        CLAP_VERSION,
        this,
        "Fretwork",
        "Fretwork",
        "",
        "0.1.0",
        [](const clap_host_t*, const char* id) -> const void* {
            // Activation always queries the final reported latency.
            static const clap_host_latency_t hostLatency{[](const clap_host_t*) {}};
            return !std::strcmp(id, CLAP_EXT_LATENCY) ? &hostLatency : nullptr;
        },
        [](const clap_host_t* h) { static_cast<Clap*>(h->host_data)->restartRequested = true; },
        [](const clap_host_t*) {},
        [](const clap_host_t* h) { static_cast<Clap*>(h->host_data)->callback = true; }};
    Ports ports;
    std::vector<clap_param_info_t> info;
    std::vector<float> last;
    std::vector<clap_event_param_value_t> moves;
    std::array<clap_event_note_t, 256> notes;
    std::array<clap_event_midi_t, 256> bytes;
    std::vector<const clap_event_header_t*> events;
    uint32_t count = 0;
    const clap_plugin_state_t* persistence = nullptr;
    QByteArray state() override {
        if (!persistence)
            return {};
        QByteArray blob;
        clap_ostream_t out{&blob,
                           [](const clap_ostream_t* stream, const void* ptr, uint64_t len) -> int64_t {
                               auto& data = *static_cast<QByteArray*>(stream->ctx);
                               if (len > uint64_t(maxState - data.size()))
                                   return -1;
                               data.append(static_cast<const char*>(ptr), int(len));
                               return int64_t(len);
                           }};
        if (!persistence->save(plug, &out))
            fail(name + " could not save its CLAP state");
        return blob;
    }
    void init(const Descriptor& d, const QByteArray& state) {
        name = d.name;
        module = acquire(d.path);
        auto factory = module->factory;
        plug = factory->create_plugin(factory, &host, d.id.toUtf8());
        if (!plug || !plug->init(plug))
            fail("CLAP plug-in initialization failed");
        persistence =
            static_cast<const clap_plugin_state_t*>(plug->get_extension(plug, CLAP_EXT_STATE));
        if (!state.isEmpty()) {
            struct Reader {
                const QByteArray& bytes;
                int pos = 0;
            };
            Reader rd{state};
            clap_istream_t in{&rd,
                              [](const clap_istream_t* stream, void* ptr, uint64_t len) -> int64_t {
                                  auto& r = *static_cast<Reader*>(stream->ctx);
                                  auto n = std::min<uint64_t>(len, r.bytes.size() - r.pos);
                                  if (n)
                                      std::memcpy(ptr, r.bytes.constData() + r.pos, n);
                                  r.pos += int(n);
                                  return int64_t(n);
                              }};
            if (!persistence || !persistence->load(plug, &in))
                fail("Could not restore CLAP state");
        }
        auto audio = static_cast<const clap_plugin_audio_ports_t*>(
            plug->get_extension(plug, CLAP_EXT_AUDIO_PORTS));
        if (!audio)
            fail("No audio ports");
        auto channels = [&](bool input) {
            auto n = audio->count(plug, input);
            if (!n)
                return 0;
            clap_audio_port_info_t port{};
            if (n > (input ? 2u : 1u) || !audio->get(plug, 0, input, &port))
                fail("Expected a CLAP main bus and at most one auxiliary input");
            if (input && n == 2) {
                clap_audio_port_info_t aux{};
                if (!audio->get(plug, 1, true, &aux) || (aux.flags & CLAP_AUDIO_PORT_IS_MAIN) ||
                    aux.channel_count < 1 || aux.channel_count > 2)
                    fail("Expected a mono or stereo auxiliary input");
                ports.auxiliary = int(aux.channel_count);
            }
            return int(port.channel_count);
        };
        ports.inputs = channels(true);
        ports.outputs = channels(false);
        ports.validate();
        acceptsSidechain = ports.auxiliary > 0;
        instrument = !ports.inputs;
        auto keyPorts = static_cast<const clap_plugin_note_ports_t*>(
            plug->get_extension(plug, CLAP_EXT_NOTE_PORTS));
        clap_note_port_info_t kp{};
        if (keyPorts && keyPorts->count(plug, true) && keyPorts->get(plug, 0, true, &kp))
            midi = !(kp.supported_dialects & CLAP_NOTE_DIALECT_CLAP);
        auto controls =
            static_cast<const clap_plugin_params_t*>(plug->get_extension(plug, CLAP_EXT_PARAMS));
        if (controls) {
            auto n = std::min(65536u, controls->count(plug));
            for (uint32_t i = 0; i < n; ++i) {
                clap_param_info_t param{};
                if (!controls->get_info(plug, i, &param) || (param.flags & CLAP_PARAM_IS_READONLY) ||
                    param.max_value <= param.min_value)
                    continue;
                double value = param.default_value;
                controls->get_value(plug, param.id, &value);
                info.push_back(param);
                params.push_back(
                    {QString::fromUtf8(param.name),
                     float((value - param.min_value) / (param.max_value - param.min_value))});
            }
        }
        last.assign(info.size(), -1);
        moves.resize(info.size());
        events.resize(info.size() + notes.size());
        reactivate();
    }
    void reactivate() override {
        if (started)
            plug->stop_processing(plug);
        started = false;
        if (active)
            plug->deactivate(plug);
        active = plug->activate(plug, rate, 1, block);
        auto delay =
            static_cast<const clap_plugin_latency_t*>(plug->get_extension(plug, CLAP_EXT_LATENCY));
        latency = active && delay ? delay->get(plug) : 0;
        if (!active)
            fail("Could not activate CLAP plug-in");
    }
    ~Clap() override {
        if (started)
            plug->stop_processing(plug);
        if (active)
            plug->deactivate(plug);
        if (plug)
            plug->destroy(plug);
    }
    void idle() override {
        if (callback.exchange(false))
            plug->on_main_thread(plug);
    }
    void reset() override {
        if (active)
            plug->reset(plug);
    }
    void process(float* l, float* r, int n, std::span<const float> p, const Context& ctx) override {
        if (!active)
            return;
        if (!started) {
            started = plug->start_processing(plug);
            if (!started)
                return;
        }
        count = 0;
        for (size_t i = 0; i < p.size(); ++i) {
            if (last[i] == p[i])
                continue;
            last[i] = p[i];
            auto& a = info[i];
            double value = a.min_value + p[i] * (a.max_value - a.min_value);
            if (a.flags & CLAP_PARAM_IS_STEPPED)
                value = std::round(value);
            auto& ev = moves[i];
            ev = {{sizeof(ev), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0},
                  a.id,
                  a.cookie,
                  -1,
                  -1,
                  -1,
                  -1,
                  value};
            events[count++] = &ev.header;
        }
        if (instrument)
            for (int i = 0; i < ctx.keys.size; ++i) {
                auto& k = ctx.keys.events[i];
                if (midi) {
                    auto& ev = bytes[i];
                    ev = {{sizeof(ev), uint32_t(k.at), 0, CLAP_EVENT_MIDI, 0},
                          0,
                          {uint8_t(k.down ? 0x90 : 0x80), uint8_t(k.pitch), uint8_t(k.velocity * 127)}};
                    events[count++] = &ev.header;
                } else {
                    auto& ev = notes[i];
                    ev = {{sizeof(ev), uint32_t(k.at), 0,
                           uint16_t(k.down ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF), 0},
                          -1,
                          0,
                          0,
                          int16_t(k.pitch),
                          k.velocity};
                    events[count++] = &ev.header;
                }
            }
        clap_input_events_t inputs{this,
                                   [](const auto* a) { return static_cast<Clap*>(a->ctx)->count; },
                                   [](const auto* a, uint32_t i) {
                                       auto* c = static_cast<Clap*>(a->ctx);
                                       return i < c->count ? c->events[i] : nullptr;
                                   }};
        clap_output_events_t outputs{nullptr,
                                     [](const auto*, const clap_event_header_t*) { return false; }};
        ports.prepare(l, r, n, ctx.sidechain);
        clap_audio_buffer_t in[2]{{ports.in, nullptr, uint32_t(ports.inputs), 0, 0},
                                  {ports.in + 2, nullptr, uint32_t(ports.auxiliary), 0, 0}};
        clap_audio_buffer_t out{ports.out, nullptr, uint32_t(ports.outputs), 0, 0};
        clap_event_transport_t time{};
        time.header = {sizeof(time), 0, 0, CLAP_EVENT_TRANSPORT, 0};
        time.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE |
                     CLAP_TRANSPORT_HAS_TIME_SIGNATURE;
        if (ctx.playing)
            time.flags |= CLAP_TRANSPORT_IS_PLAYING;
        time.tempo = ctx.tempo;
        time.tsig_num = time.tsig_denom = 4;
        time.song_pos_beats =
            clap_beattime(double(ctx.position) * ctx.tempo * CLAP_BEATTIME_FACTOR / (60 * rate));
        clap_process_t data{-1, uint32_t(n), &time,
                            in, &out,        ports.auxiliary ? 2u : ports.inputs ? 1u : 0u,
                            1,  &inputs,     &outputs};
        if (plug->process(plug, &data) != CLAP_PROCESS_ERROR)
            ports.finish(l, r, n);
    }
};
} // namespace
std::vector<Descriptor> scanClap(const QString& file) {
    auto module = acquire(file);
    auto factory = module->factory;
    std::vector<Descriptor> list;
    auto count = std::min(4096u, factory->get_plugin_count(factory));
    for (uint32_t i = 0; i < count; ++i) {
        auto d = factory->get_plugin_descriptor(factory, i);
        if (d && d->id && d->name)
            list.push_back({"CLAP", file, d->id, d->name});
    }
    return list;
}
std::shared_ptr<Plugin> makeClap(const Descriptor& d, const QByteArray& state) {
    auto unit = std::make_shared<Clap>();
    unit->init(d, state);
    return unit;
}
} // namespace fw
