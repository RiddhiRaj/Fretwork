#include "device.h"
#include <SDL2/SDL.h>
#include <jack/jack.h>

namespace fw {
struct Device::Impl {
    Engine& engine;
    explicit Impl(Engine& e) : engine(e) {}
    QString backend;
    int channels = 0;
    std::atomic<int> period{0}, missed{0};
    SDL_AudioDeviceID input = 0, output = 0;
    Ring<Input, 32768> ring;
    bool ready = false;
    jack_client_t* client = nullptr;
    jack_port_t* ins[maxInputs]{};
    jack_port_t* outs[2]{};
    std::atomic<bool> offline{false};
    static void capture(void* opaque, Uint8* bytes, int len) {
        auto& d = *static_cast<Impl*>(opaque);
        auto* samples = reinterpret_cast<float*>(bytes);
        const int frames = len / (sizeof(float) * d.channels);
        Input in{};
        for (int i = 0; i < frames; ++i) {
            std::copy_n(samples + i * d.channels, d.channels, in.data());
            if (!d.ring.push(in)) {
                ++d.missed;
                break;
            }
        }
    }
    static void playback(void* opaque, Uint8* bytes, int len) {
        auto& d = *static_cast<Impl*>(opaque);
        auto* dst = reinterpret_cast<Stereo*>(bytes);
        const int count = len / sizeof(Stereo);
        Input in[block];
        if (d.channels) {
            if (!d.ready && d.ring.size() >= size_t(count))
                d.ready = true;
            if (d.ring.size() > size_t(6 * count)) {
                ++d.missed;
                while (d.ring.size() > size_t(2 * count) && d.ring.pop(in[0])) {
                }
            }
        }
        for (int offset = 0; offset < count; offset += block) {
            int n = std::min(block, count - offset);
            if (d.channels)
                for (int i = 0; i < n; ++i) {
                    if (!d.ready || !d.ring.pop(in[i])) {
                        if (d.ready)
                            ++d.missed;
                        d.ready = false;
                        in[i] = {};
                    }
                }
            d.engine.process(d.channels ? in : nullptr, dst + offset, n);
        }
    }
    static int jackProcess(jack_nframes_t count, void* opaque) {
        auto& d = *static_cast<Impl*>(opaque);
        const float* src[maxInputs];
        for (int i = 0; i < d.channels; ++i)
            src[i] = static_cast<float*>(jack_port_get_buffer(d.ins[i], count));
        float* l = static_cast<float*>(jack_port_get_buffer(d.outs[0], count));
        float* r = static_cast<float*>(jack_port_get_buffer(d.outs[1], count));
        d.period = int(count);
        Input in[block]{};
        Stereo out[block];
        for (int offset = 0; offset < int(count); offset += block) {
            int n = std::min(block, int(count) - offset);
            for (int i = 0; i < d.channels; ++i)
                for (int j = 0; j < n; ++j)
                    in[j][i] = src[i][offset + j];
            d.engine.process(d.channels ? in : nullptr, out, n);
            for (int j = 0; j < n; ++j) {
                l[j + offset] = out[j].l;
                r[j + offset] = out[j].r;
            }
        }
        return 0;
    }
    void jackOpen() {
        client = jack_client_open("Fretwork", JackNoStartServer, nullptr);
        if (!client)
            fail("Could not connect to JACK. Start JACK or use a PipeWire JACK client library.");
        if (jack_get_sample_rate(client) != rate)
            fail("Please set the JACK server to 48000 Hz");
        for (int i = 0; i < channels; ++i) {
            ins[i] = jack_port_register(client, ("in_" + std::to_string(i + 1)).c_str(),
                                        JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0);
            if (!ins[i])
                fail("Could not register a JACK capture port");
        }
        for (int i = 0; i < 2; ++i) {
            outs[i] = jack_port_register(client, i ? "right" : "left", JACK_DEFAULT_AUDIO_TYPE,
                                         JackPortIsOutput, 0);
            if (!outs[i])
                fail("Could not register a JACK playback port");
        }
        jack_on_shutdown(client, [](void* data) { static_cast<Impl*>(data)->offline = true; }, this);
        jack_set_xrun_callback(
            client,
            [](void* data) {
                ++static_cast<Impl*>(data)->missed;
                return 0;
            },
            this);
        period = int(jack_get_buffer_size(client));
        if (jack_set_process_callback(client, jackProcess, this) || jack_activate(client))
            fail("JACK activation failed");
        for (bool capture : {false, true}) {
            auto ports =
                jack_get_ports(client, nullptr, JACK_DEFAULT_AUDIO_TYPE,
                               JackPortIsPhysical | (capture ? JackPortIsOutput : JackPortIsInput));
            if (!ports)
                continue;
            for (int i = 0; i < (capture ? channels : 2) && ports[i]; ++i) {
                if (capture)
                    jack_connect(client, ports[i], jack_port_name(ins[i]));
                else
                    jack_connect(client, jack_port_name(outs[i]), ports[i]);
            }
            jack_free(ports);
        }
    }
};
Device::Device(Engine& e) : impl(std::make_unique<Impl>(e)) {}
Device::~Device() {
    close();
}
void Device::close() {
    auto& d = *impl;
    if (d.client) {
        jack_client_close(d.client);
        d.client = nullptr;
    }
    if (d.output)
        SDL_CloseAudioDevice(d.output);
    if (d.input)
        SDL_CloseAudioDevice(d.input);
    if (SDL_GetCurrentAudioDriver())
        SDL_AudioQuit();
    d.input = d.output = 0;
    d.channels = 0;
    d.ready = false;
    d.ring.clear();
    d.offline = false;
    d.backend.clear();
    d.missed = 0;
    d.period = 0;
}
QStringList Device::drivers() const {
    QStringList names{""};
    for (int i = 0; i < SDL_GetNumAudioDrivers(); ++i) {
        auto driver = QString(SDL_GetAudioDriver(i));
        if (driver == "pipewire" || driver == "alsa" || driver == "pulseaudio")
            names << driver;
    }
    return names << "jack";
}
void Device::select(const QString& driver) {
    close();
    if (driver == "jack") {
        impl->backend = driver;
        return;
    }
    if (SDL_AudioInit(driver.isEmpty() ? nullptr : driver.toUtf8().constData()))
        fail(SDL_GetError());
    impl->backend = SDL_GetCurrentAudioDriver();
}
QStringList Device::names(bool capture) const {
    QStringList out;
    if (impl->backend != "jack" && !impl->backend.isEmpty())
        for (int i = 0; i < SDL_GetNumAudioDevices(capture); ++i)
            out << QString::fromUtf8(SDL_GetAudioDeviceName(i, capture));
    return out;
}
void Device::open(AudioConfig config) {
    select(config.driver);
    auto& d = *impl;
    d.channels = std::clamp(config.channels, 0, maxInputs);
    try {
        if (d.backend == "jack") {
            d.jackOpen();
            return;
        }
        SDL_AudioSpec spec{}, got{};
        spec.freq = rate;
        spec.format = AUDIO_F32SYS;
        spec.samples = config.buffer;
        spec.userdata = impl.get();
        spec.channels = 2;
        spec.callback = Impl::playback;
        d.output = SDL_OpenAudioDevice(
            config.output.isEmpty() ? nullptr : config.output.toUtf8().constData(), 0, &spec, &got, 0);
        if (!d.output)
            fail("Playback: " + QString(SDL_GetError()));
        d.period = got.samples;
        if (d.channels) {
            spec.channels = d.channels;
            spec.callback = Impl::capture;
            d.input = SDL_OpenAudioDevice(config.input.isEmpty() ? nullptr
                                                                 : config.input.toUtf8().constData(),
                                          1, &spec, &got, 0);
            if (!d.input)
                fail("Capture: " + QString(SDL_GetError()));
            SDL_PauseAudioDevice(d.input, 0);
        }
        SDL_PauseAudioDevice(d.output, 0);
    } catch (...) {
        close();
        throw;
    }
}
bool Device::active() const {
    auto& d = *impl;
    return d.client ? !d.offline.load()
                    : (d.output && SDL_GetAudioDeviceStatus(d.output) == SDL_AUDIO_PLAYING);
}
bool Device::captureActive() const {
    auto& d = *impl;
    return active() && d.channels &&
           (d.client || (d.input && SDL_GetAudioDeviceStatus(d.input) == SDL_AUDIO_PLAYING));
}
QString Device::driver() const {
    return impl->backend;
}
int Device::buffer() const {
    return impl->period.load();
}
int Device::dropouts() const {
    return impl->missed.load();
}
} // namespace fw
