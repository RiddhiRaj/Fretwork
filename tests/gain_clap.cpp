#include <clap/entry.h>
#include <clap/ext/audio-ports.h>
#include <clap/ext/params.h>
#include <clap/ext/state.h>
#include <clap/factory/plugin-factory.h>
#include <cstring>
namespace {
const clap_plugin_descriptor_t desc{
    CLAP_VERSION, "org.fretwork.test", "Gain", "Fretwork", "", "", "", "1", "", nullptr};
const clap_plugin_audio_ports_t audio{
    [](const clap_plugin_t*, bool) { return 1u; },
    [](const clap_plugin_t*, uint32_t, bool, clap_audio_port_info_t* p) {
        p->channel_count = 2;
        return true;
    }};
const clap_plugin_params_t params{[](const clap_plugin_t*) { return 1u; },
                                  [](const clap_plugin_t*, uint32_t, clap_param_info_t* p) {
                                      p->id = 13;
                                      p->default_value = .5;
                                      p->min_value = 0;
                                      p->max_value = 1;
                                      std::strcpy(p->name, "Gain");
                                      return true;
                                  },
                                  [](const clap_plugin_t*, clap_id, double* v) {
                                      *v = .5;
                                      return true;
                                  },
                                  nullptr,
                                  nullptr,
                                  nullptr};
const clap_plugin_state_t state{[](const clap_plugin_t* p, const clap_ostream_t* out) {
                                    return out->write(out, p->plugin_data, sizeof(float)) ==
                                           sizeof(float);
                                },
                                [](const clap_plugin_t* p, const clap_istream_t* in) {
                                    return in->read(in, p->plugin_data, sizeof(float)) == sizeof(float);
                                }};
const clap_plugin_t* create(const clap_plugin_factory_t*, const clap_host_t*, const char*) {
    auto* p = new clap_plugin_t{};
    p->desc = &desc;
    p->plugin_data = new float(.5f);
    p->init = [](const clap_plugin_t*) { return true; };
    p->destroy = [](const clap_plugin_t* p) {
        delete static_cast<float*>(p->plugin_data);
        delete p;
    };
    p->activate = [](const clap_plugin_t*, double rate, uint32_t, uint32_t) { return rate == 48000; };
    p->deactivate = [](const clap_plugin_t*) {};
    p->start_processing = [](const clap_plugin_t*) { return true; };
    p->stop_processing = [](const clap_plugin_t*) {};
    p->reset = [](const clap_plugin_t*) {};
    p->get_extension = [](const clap_plugin_t*, const char* id) -> const void* {
        if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))
            return &audio;
        if (!std::strcmp(id, CLAP_EXT_STATE))
            return &state;
        if (!std::strcmp(id, CLAP_EXT_PARAMS))
            return &params;
        return nullptr;
    };
    p->process = [](const clap_plugin_t* p, const clap_process_t* d) -> clap_process_status {
        auto& gain = *static_cast<float*>(p->plugin_data);
        auto ev = d->in_events;
        if (ev->size(ev)) {
            auto first = ev->get(ev, 0);
            if (first->type == CLAP_EVENT_PARAM_VALUE) {
                auto change = reinterpret_cast<const clap_event_param_value_t*>(first);
                if (change->param_id == 13)
                    gain = change->value;
            }
        }
        for (int ch = 0; ch < 2; ++ch)
            for (uint32_t i = 0; i < d->frames_count; ++i)
                d->audio_outputs->data32[ch][i] = gain * d->audio_inputs->data32[ch][i];
        return CLAP_PROCESS_CONTINUE;
    };
    return p;
}
const clap_plugin_factory_t factory{[](const clap_plugin_factory_t*) { return 1u; },
                                    [](const clap_plugin_factory_t*, uint32_t) { return &desc; },
                                    create};
} // namespace
extern "C" const clap_plugin_entry_t clap_entry{CLAP_VERSION, [](const char*) { return true; }, [] {},
                                                [](const char* id) -> const void* {
                                                    return !std::strcmp(id, CLAP_PLUGIN_FACTORY_ID)
                                                               ? &factory
                                                               : nullptr;
                                                }};
