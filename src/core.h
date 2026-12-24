#pragma once
#include <QStringList>
#include <QVector>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <vector>

namespace fw {
using Frame = int64_t;
constexpr int rate = 48000;
constexpr int block = 512;
constexpr int maxTracks = 96;
constexpr int maxInputs = 8;
constexpr int maxState = 8 * 1024 * 1024;
constexpr Frame maxTime = Frame{rate} * 60 * 60 * 12;
constexpr Frame maxSample = Frame{rate} * 60 * 40;
constexpr float pi = 3.14159265358979323846f;
constexpr int peakStep = 128;
inline float amp(float db) {
    return db <= -60 ? 0.f : std::exp2(db / 6.02059991f);
}
[[noreturn]] inline void fail(const QString& message) {
    throw std::runtime_error(message.toStdString());
}
struct Stereo {
    float l = 0, r = 0;
};
static_assert(sizeof(Stereo) == 2 * sizeof(float));
using Input = std::array<float, maxInputs>;
struct TakeStack;
struct Sample {
    QString id;
    std::vector<Stereo> audio;
    std::vector<float> peaks;
    std::shared_ptr<const TakeStack> takes;
    Frame frames() const;
    std::span<const Stereo> region(Frame from, Frame length, std::vector<Stereo>& storage) const;
    void index();
    float peak(Frame from, Frame to) const;
};
struct Note {
    Frame start, length;
    int pitch;
    float velocity;
};
struct Warp {
    std::shared_ptr<const Sample> source;
    std::vector<std::pair<Frame, Frame>> markers;
};
struct Pad {
    std::shared_ptr<const Sample> sample;
    QString name;
    int root = 60;
    float db = 0, tune = 0;
    Frame first = 0, end = 0;
    bool reverse = false;
    Frame duration(int pitch, bool drum) const;
    void play(const Note&, Frame offset, int count, float* l, float* r, bool drum) const;
};
using PadBank = std::array<Pad, 16>;
struct VocalLayer;
struct Clip {
    QString name;
    Frame start = 0, length = 0, offset = 0;
    std::shared_ptr<const Sample> sample;
    std::vector<Note> notes;
    float gain = 0;
    Frame fadeIn = 0, fadeOut = 0;
    std::shared_ptr<const VocalLayer> vocal;
    std::shared_ptr<const Warp> warp;
    Frame end() const { return start + length; }
};
struct Key {
    int at, pitch;
    float velocity;
    bool down;
};
struct Keys {
    std::array<Key, 256> events;
    int size = 0;
    void push(Key e, bool keepOrder = false);
};
// Points use session frames and the control's own units (dB, pan, or 0..1).
struct Automation {
    enum Shape { Linear, Smooth, Hold };
    struct Point {
        Frame frame;
        float value;
        bool operator==(const Point&) const = default;
    };
    QVector<Point> points;
    Shape shape = Linear;
    bool enabled = true;
    bool active() const { return enabled && !points.empty(); }
    int put(Frame frame, float value);
    float at(Frame frame, float fallback) const;
    void fill(Frame frame, std::span<float> output, float fallback) const;
};
struct ParameterLane {
    int parameter;
    Automation curve;
    QString name;
};
struct Context {
    Frame position;
    float tempo;
    bool playing;
    const Keys& keys;
    std::span<const ParameterLane> automation{};
    std::span<const Stereo> sidechain{};
    bool wetOnly = false;
};
struct Param {
    QString name;
    float initial;
};
struct EditorStatus {
    int width = 0, height = 0;
    bool painted = false;
};
struct Plugin {
    QString name;
    std::vector<Param> params;
    std::vector<float> parameterScratch;
    bool instrument = false, acceptsSidechain = false;
    std::atomic<unsigned> latency{0};
    std::atomic<bool> restartRequested{false};
    std::atomic<bool> failed{false};
    // Worker callbacks and host commands for native interfaces.
    std::function<void(int, float)> edited;
    std::function<void(int, int)> resizeView;
    virtual bool attachEditor(uintptr_t) { return false; }
    virtual void detachEditor() {}
    bool failureReported = false;
    virtual bool showEditor(std::span<const float>) { return false; }
    virtual bool supportsEditor() { return false; }
    virtual EditorStatus editorStatus() { return {}; }
    virtual void closeEditor() {}
    virtual void editorValues(std::span<const float>) {}
    virtual bool collectEdits(std::vector<float>&) { return false; }
    virtual void reactivate() {}
    virtual ~Plugin() = default;
    virtual void process(float* l, float* r, int n, std::span<const float> values,
                         const Context& context) = 0;
    virtual void reset() {}
    virtual void idle() {}
    virtual QByteArray state() { return {}; }
};
struct Descriptor {
    QString format, path, id, name;
    bool native() const { return format == "Built-in"; }
};
struct Slot {
    Descriptor desc;
    std::shared_ptr<Plugin> unit;
    std::vector<float> values;
    bool bypass = false;
    QByteArray state;
    std::vector<ParameterLane> automation;
    int sidechain = -1;
    void process(float* l, float* r, int n, const Context&) const;
};
enum class Voice { Audio, Keys, Bass, Kit, Bus, Return, Drums, Sampler };
struct Send {
    int target;
    float db = -12;
    bool pre = false;
    bool operator==(const Send&) const = default;
};
struct Track {
    QString name = "Audio 1";
    Voice voice = Voice::Audio;
    int color = 0, input = 0; // Negative values select stereo pairs, -1 for 1+2, -2 for 3+4, etc.
    bool monitor = false, mute = false, solo = false, armed = false;
    float db = 0, pan = 0;
    std::vector<Clip> clips;
    std::vector<Slot> rack;
    Automation volume, balance;
    int output = -1; // -1 is the stereo master
    std::vector<Send> sends;
    std::shared_ptr<const PadBank> pads;
    bool sampled() const { return voice == Voice::Sampler || voice == Voice::Drums; }
    const Pad* pad(int pitch) const {
        int i = voice == Voice::Drums ? pitch - 36 : 0;
        return sampled() && pads && i >= 0 && i < 16 ? &(*pads)[i] : nullptr;
    }
    bool mixChannel() const { return voice == Voice::Bus || voice == Voice::Return; }
    bool instrument() const { return voice != Voice::Audio && !mixChannel(); }
    bool hasAutomation() const;
    int inputsNeeded() const { return input < 0 ? -2 * input : input + 1; }
    Stereo source(const Input& in) const {
        int right = inputsNeeded() - 1;
        return {in[input < 0 ? right - 1 : right], in[right]};
    }
};
struct Project {
    QString name = "Untitled";
    int tempo = 120;
    float master = -3;
    bool loop = false, click = false, lowLatency = false;
    Frame left = 0, right = 8 * rate;
    std::vector<Track> tracks{Track{}};
    Frame beat() const { return std::llround(60. * rate / tempo); }
    Frame bar() const { return beat() * 4; }
    Frame end() const;
    Frame automationEnd() const;
    void setTempo(int bpm);
    std::vector<int> routingOrder() const;
    void swapTracks(int a, int b);
    void removeTrack(int index);
};
struct Selection {
    int track = 0, clip = -1;
};
void splitClip(Track&, int index, Frame cut);
Project demo();
Project vocalDemo();
Project compDemo();
Project automationDemo();
Project routingDemo();
std::shared_ptr<Sample> readAudio(const QString&);
void writeBytes(const QString& path, const QByteArray& bytes);
std::vector<Track> readMidi(const QString&, Frame beat, Frame start);
void writeMidi(const Project&, const QString&);
void writeProject(const Project&, const QString&);
Project readProject(const QString&, bool trusted, QStringList& warnings);
void bounce(const Project&, const QString&, Frame first, Frame end,
            const std::function<bool(double)>& progress = {}, Frame tail = 0);
QString sessionsDir();

std::vector<Descriptor> builtins();
std::vector<Descriptor> scanFile(const QString&);
std::vector<Descriptor> scanLV2();
std::vector<Descriptor> scanVst(const QString&);
std::vector<Descriptor> scanClap(const QString&);
std::shared_ptr<Plugin> makeVst(const Descriptor&, const QByteArray&);
std::shared_ptr<Plugin> makeClap(const Descriptor&, const QByteArray&);
std::shared_ptr<Plugin> makeBuiltin(const QString&);
Slot load(const Descriptor&, const QByteArray& state = {});
QStringList pluginFiles(const QStringList& extra = {});
class Recorder;
struct Meters {
    std::array<std::atomic<float>, maxTracks> tracks{};
    std::atomic<float> left{0}, right{0}, input{0};
};
void render(const Project&, Frame pos, int n, const Input* in, Stereo* output, bool playing, bool click,
            bool restart, Meters* meters = nullptr, int recordingTrack = -1);
void resetPlugins(const Project&);

template <class T, size_t capacity> class Ring {
    static_assert((capacity & (capacity - 1)) == 0);
    std::vector<T> data = std::vector<T>(capacity);
    alignas(64) std::atomic<size_t> head{0};
    alignas(64) std::atomic<size_t> tail{0};

  public:
    bool push(const T& v) {
        const auto i = head.load(std::memory_order_relaxed);
        if (i - tail.load(std::memory_order_acquire) >= capacity)
            return false;
        data[i & (capacity - 1)] = v;
        head.store(i + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& v) {
        const auto i = tail.load(std::memory_order_relaxed);
        if (i == head.load(std::memory_order_acquire))
            return false;
        v = data[i & (capacity - 1)];
        tail.store(i + 1, std::memory_order_release);
        return true;
    }
    size_t size() const { return head.load() - tail.load(); }
    void clear() { head = tail = 0; }
};
// Single-note detector. Only the decimator runs in the audio callback.
class Tuner {
    Ring<float, 8192> samples;
    std::atomic<int> channel{maxInputs};
    int count = 0;
    float sum = 0;

  public:
    void listen(int input);
    void stop() { channel = maxInputs; }
    void send(const Input* in, int n);
    float frequency();
};

// One publisher on the application thread, one reader in the output callback.
// Retire old sessions and their last plug-in references only on the application thread.
struct LiveInput {
    std::atomic<int> track{-1};
    Ring<Key, 512> incoming;
    std::atomic<bool> panic{false};
    std::array<Note, 128> notes{};
    void send(int pitch, float velocity) {
        if (pitch >= 0 && pitch < 128 &&
            !incoming.push({0, pitch, std::clamp(velocity, 0.f, 1.f), velocity > 0}))
            panic = true;
    }
};
class MixGraph;
class Engine {
    struct Snapshot {
        Project project;
        std::shared_ptr<MixGraph> graph;
    };
    std::unique_ptr<Snapshot> current;
    std::vector<std::unique_ptr<Snapshot>> retired;
    std::atomic<Snapshot*> live{nullptr};
    std::atomic<bool> reading{false}, parked{false};
    std::atomic<Frame> target{-1};
    std::atomic<Recorder*> sink{nullptr};
    Frame cursor = 0, heard = 0;
    int pending = 0;
    Frame sinceWrap = -1, lastLeft = 0, lastRight = 0;
    bool running = false;

  public:
    Meters meters;
    Tuner tuner;
    LiveInput midi;
    std::atomic<bool> midiRecording{false};
    void targetMidi(int track);
    std::atomic<Frame> position{0};
    std::atomic<bool> playing{false};
    std::atomic<int> loadPermille{0};
    void publish(const Project&, bool rebuild = false);
    int latency() const;
    bool refreshLatency(const Project&);
    void collect();
    void park();
    void resume() { parked = false; }
    void seek(Frame f) { target = position = std::clamp(f, Frame(0), maxTime); }
    void startTake(Recorder&);
    void captureState(Project&);
    void stopTake();
    void process(const Input* in, Stereo* out, int frames);
};

class Recorder {
    struct Writer;
    Ring<Stereo, 262144> ring;
    std::unique_ptr<Writer> worker;

  public:
    const QString path;
    // The first armed track owns the synchronized writers for the same take.
    std::vector<std::unique_ptr<Recorder>> linked;
    bool includes(int index) const {
        return index == track || std::any_of(linked.begin(), linked.end(),
                                             [index](auto& item) { return item->track == index; });
    }
    const int track;
    const Frame start;
    const Frame cycle;
    std::atomic<bool> failed{false};
    std::atomic<Frame> frames{0};
    Recorder(QString file, int track, Frame start, Frame cycle = 0);
    ~Recorder();
    void captureGroup(const Project&, const Input*, int n);
    void capture(const Track&, const Input*, int n);
    void finish();
};
} // namespace fw
