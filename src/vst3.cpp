#include "plugins.h"
#include "vst_frame.h"
#include "vst_messages.h"
#include <map>
#include <pluginterfaces/base/ibstream.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstevents.h>
#include <pluginterfaces/vst/ivsthostapplication.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>

namespace fw {
namespace {
using namespace Steinberg;
using namespace Steinberg::Vst;

// These are owned by the host, with a lifetime enclosing each plug-in or process call.
template <class Interface, const char* iid> struct Borrowed : Interface {
    tresult queryInterface(const TUID id, void** obj) override {
        if (!std::memcmp(id, iid, 16) || !std::memcmp(id, FUnknown_iid, 16)) {
            *obj = static_cast<Interface*>(this);
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 addRef() override { return 2; }
    uint32 release() override { return 1; }
};
struct StateStream : Borrowed<IBStream, IBStream_iid> {
    QByteArray data;
    int32 cursor = 0;
    bool overflow = false;
    tresult read(void* buffer, int32 size, int32* count) override {
        if (size < 0 || !buffer)
            return kInvalidArgument;
        auto n = std::min(size, std::max(0, data.size() - cursor));
        if (count)
            *count = n;
        if (!n)
            return size ? kResultFalse : kResultOk;
        std::memcpy(buffer, data.constData() + cursor, n);
        cursor += n;
        return kResultOk;
    }
    tresult write(void* buffer, int32 size, int32* count) override {
        if (count)
            *count = 0;
        if (size < 0 || !buffer)
            return kInvalidArgument;
        if (size > maxState - cursor) {
            overflow = true;
            return kResultFalse;
        }
        if (cursor + size > data.size())
            data.append(QByteArray(cursor + size - data.size(), 0));
        std::memcpy(data.data() + cursor, buffer, size);
        cursor += size;
        if (count)
            *count = size;
        return kResultOk;
    }
    tresult seek(int64 pos, int32 mode, int64* result) override {
        if (mode < 0 || mode > 2 || pos > maxState || pos < -maxState)
            return kInvalidArgument;
        auto next = pos + (mode == kIBSeekCur ? cursor : mode == kIBSeekEnd ? data.size() : 0);
        if (next < 0 || next > maxState)
            return kInvalidArgument;
        cursor = int32(next);
        if (result)
            *result = cursor;
        return kResultOk;
    }
    tresult tell(int64* result) override {
        if (!result)
            return kInvalidArgument;
        *result = cursor;
        return kResultOk;
    }
};
struct Host : Borrowed<IHostApplication, IHostApplication_iid> {
    tresult getName(String128 dest) override {
        std::copy_n(u"Fretwork", 9, dest);
        return kResultOk;
    }
    tresult createInstance(TUID cid, TUID iid, void** out) override {
        return vst::createInstance(cid, iid, out);
    }
};
struct Handler : Borrowed<IComponentHandler, IComponentHandler_iid> {
    std::atomic<bool>* restart = nullptr;
    tresult beginEdit(ParamID) override { return kResultOk; }
    std::function<void(ParamID, float)> change;
    tresult performEdit(ParamID id, ParamValue v) override {
        if (change)
            change(id, v);
        return kResultOk;
    }
    tresult endEdit(ParamID) override { return kResultOk; }
    tresult restartComponent(int32 flags) override {
        if (!(flags & kLatencyChanged) || !restart)
            return kNotImplemented;
        *restart = true;
        return kResultOk;
    }
};
struct Queue final : Borrowed<IParamValueQueue, IParamValueQueue_iid> {
    ParamID id = 0;
    ParamValue value = 0;
    int32 offset = 0;
    bool valid = true;
    ParamID getParameterId() override { return id; }
    int32 getPointCount() override { return valid ? 1 : 0; }
    tresult getPoint(int32 i, int32& at, ParamValue& v) override {
        if (i || !valid)
            return kInvalidArgument;
        at = offset;
        v = value;
        return kResultOk;
    }
    // Only the last output value per block is needed by the controller.
    tresult addPoint(int32 at, ParamValue v, int32& index) override {
        if (!std::isfinite(v) || at < 0)
            return kInvalidArgument;
        index = 0;
        offset = at;
        value = v;
        valid = true;
        return kResultOk;
    }
};
struct Changes : Borrowed<IParameterChanges, IParameterChanges_iid> {
    std::vector<Queue> queues;
    int count = 0;
    int32 getParameterCount() override { return count; }
    IParamValueQueue* getParameterData(int32 i) override {
        return i >= 0 && i < count ? &queues[i] : nullptr;
    }
    IParamValueQueue* addParameterData(const ParamID& id, int32& index) override {
        for (index = 0; index < count; ++index)
            if (queues[index].id == id)
                return &queues[index];
        if (count >= int(queues.size()))
            return nullptr;
        auto& q = queues[count++];
        q.id = id;
        q.valid = false;
        return &q;
    }
};
struct Events : Borrowed<IEventList, IEventList_iid> {
    const Keys* keys = nullptr;
    int32 getEventCount() override { return keys->size; }
    tresult getEvent(int32 i, Event& e) override {
        if (i < 0 || i >= keys->size)
            return kInvalidArgument;
        auto& k = keys->events[i];
        e = {};
        e.sampleOffset = k.at;
        if (k.down) {
            e.type = Event::kNoteOnEvent;
            e.noteOn = {0, int16(k.pitch), 0, k.velocity, 0, -1};
        } else {
            e.type = Event::kNoteOffEvent;
            e.noteOff = {0, int16(k.pitch), 0, -1, 0};
        }
        return kResultOk;
    }
    tresult addEvent(Event&) override { return kNotImplemented; }
};
struct Module {
    Library lib;
    Host host;
    IPluginFactory* factory = nullptr;
    explicit Module(const QString& path) : lib(path) {
        auto get = lib.symbol<IPluginFactory* (*)()>("GetPluginFactory");
        if (!get)
            fail("No VST3 factory");
        auto init = lib.symbol<bool (*)(void*)>("ModuleEntry");
        if (init && !init(lib.handle))
            fail("VST3 module initialization failed");
        factory = get();
        if (!factory)
            fail("Missing factory");
        IPluginFactory3* f = nullptr;
        if (factory->queryInterface(IPluginFactory3_iid, reinterpret_cast<void**>(&f)) == kResultOk &&
            f) {
            f->setHostContext(&host);
            f->release();
        }
    }
    ~Module() {
        factory->release();
        if (auto exit = lib.symbol<bool (*)()>("ModuleExit"))
            exit();
    }
};
std::shared_ptr<Module> acquire(const QString& file) {
    static std::map<QString, std::weak_ptr<Module>> modules;
    auto& ref = modules[file];
    if (auto old = ref.lock())
        return old;
    auto module = std::make_shared<Module>(file);
    ref = module;
    return module;
}
struct Vst final : Plugin {
    std::shared_ptr<Module> module;
    Handler handler;
    EditorFrame frame{*this};
    void editorValues(std::span<const float> values) override {
        if (controller)
            for (size_t i = 0; i < ids.size(); ++i)
                controller->setParamNormalized(ids[i], values[i]);
    }
    bool supportsEditor() override {
        auto* view = controller ? controller->createView("editor") : nullptr;
        if (!view)
            return false;
        bool ok = view->isPlatformTypeSupported("X11EmbedWindowID") == kResultOk;
        view->release();
        return ok;
    }
    bool attachEditor(uintptr_t parent) override {
        return controller && frame.attach(controller->createView("editor"), parent);
    }
    void detachEditor() override { frame.detach(); }
    IComponent* component = nullptr;
    IAudioProcessor* processor = nullptr;
    IEditController* controller = nullptr;
    bool separate = false, initialized = false, active = false, started = false;
    Ports ports;
    Changes changes, outputs;
    struct Update {
        ParamID id;
        ParamValue value;
    };
    Ring<Update, 4096> updates;
    void idle() override {
        Update next;
        for (int n = 0; n < 4096 && updates.pop(next); ++n)
            if (controller && std::binary_search(controllerIds.begin(), controllerIds.end(), next.id))
                controller->setParamNormalized(next.id, next.value);
    }
    Events events;
    std::vector<ParamID> ids, controllerIds;
    std::vector<float> last;
    IConnectionPoint *fromComponent = nullptr, *fromController = nullptr;
    QByteArray state() override {
        StateStream stream;
        auto result = component->getState(&stream);
        if (stream.overflow)
            fail(name + " state exceeds 8 MiB");
        return result == kResultOk ? stream.data : QByteArray{};
    }
    void init(const Descriptor& d, const QByteArray& state) {
        handler.restart = &restartRequested;
        handler.change = [this](ParamID id, float val) {
            auto it = std::find(ids.begin(), ids.end(), id);
            if (edited && it != ids.end())
                edited(int(it - ids.begin()), val);
        };
        name = d.name;
        module = acquire(d.path);
        auto* factory = module->factory;
        QByteArray cid = QByteArray::fromHex(d.id.toLatin1());
        if (cid.size() != 16 ||
            factory->createInstance(cid.constData(), IComponent_iid,
                                    reinterpret_cast<void**>(&component)) != kResultOk ||
            !component)
            fail("Could not create VST3 component");
        if (component->initialize(&module->host) != kResultOk)
            fail("VST3 initialize failed");
        initialized = true;
        component->queryInterface(IAudioProcessor_iid, reinterpret_cast<void**>(&processor));
        if (!processor || processor->canProcessSampleSize(kSample32) != kResultOk)
            fail("Expected a float32 processor");
        component->queryInterface(IEditController_iid, reinterpret_cast<void**>(&controller));
        if (!controller) {
            TUID id{};
            if (component->getControllerClassId(id) == kResultOk &&
                factory->createInstance(id, IEditController_iid,
                                        reinterpret_cast<void**>(&controller)) == kResultOk &&
                controller) {
                if (controller->initialize(&module->host) != kResultOk)
                    fail("Could not initialize VST3 controller");
                separate = true;
            }
        }
        if (controller)
            controller->setComponentHandler(&handler);
        if (separate) {
            component->queryInterface(IConnectionPoint_iid, reinterpret_cast<void**>(&fromComponent));
            controller->queryInterface(IConnectionPoint_iid, reinterpret_cast<void**>(&fromController));
            if (fromComponent && fromController) {
                fromComponent->connect(fromController);
                fromController->connect(fromComponent);
            }
        }
        StateStream stream;
        if (!state.isEmpty()) {
            stream.data = state;
            if (component->setState(&stream) != kResultOk)
                fail("Could not restore VST3 state");
        } else if (separate)
            stream.data = this->state();
        if (controller) {
            if (!stream.data.isEmpty()) {
                stream.cursor = 0;
                controller->setComponentState(&stream);
            }
            int count = std::min(controller->getParameterCount(), 65536);
            for (int i = 0; i < count; ++i) {
                ParameterInfo info{};
                if (controller->getParameterInfo(i, info) != kResultOk)
                    continue;
                controllerIds.push_back(info.id);
                if (info.flags & (ParameterInfo::kIsReadOnly | ParameterInfo::kIsHidden))
                    continue;
                info.title[127] = 0;
                ids.push_back(info.id);
                params.push_back({QString::fromUtf16(reinterpret_cast<const ushort*>(info.title)),
                                  float(controller->getParamNormalized(info.id))});
            }
            last.assign(ids.size(), -1);
            std::sort(controllerIds.begin(), controllerIds.end());
            changes.queues.resize(ids.size());
            outputs.queues.resize(std::clamp(count, 64, 4096));
        }
        auto channels = [&](BusDirection dir) {
            auto count = component->getBusCount(kAudio, dir);
            if (count < 1)
                return 0;
            BusInfo info{};
            if (component->getBusInfo(kAudio, dir, 0, info) != kResultOk)
                fail("No VST3 bus info");
            for (int i = 0; i < count; ++i) {
                BusInfo aux{};
                bool side = i == 1 && dir == kInput &&
                            component->getBusInfo(kAudio, dir, i, aux) == kResultOk &&
                            aux.busType == kAux && aux.channelCount >= 1 && aux.channelCount <= 2;
                auto status = component->activateBus(kAudio, dir, i, i == 0 || side);
                if (side && status == kResultOk)
                    ports.auxiliary = aux.channelCount;
            }
            return info.channelCount;
        };
        ports.inputs = channels(kInput);
        ports.outputs = channels(kOutput);
        ports.validate();
        acceptsSidechain = ports.auxiliary > 0;
        instrument = ports.inputs == 0;
        if (component->getBusCount(kEvent, kInput) > 0)
            component->activateBus(kEvent, kInput, 0, true);
        ProcessSetup setup{kRealtime, kSample32, block, rate};
        if (processor->setupProcessing(setup) != kResultOk || component->setActive(true) != kResultOk)
            fail("VST3 activation failed");
        active = true;
        latency = processor->getLatencySamples();
    }
    void reactivate() override {
        reset();
        component->setActive(false);
        active = component->setActive(true) == kResultOk;
        latency = active ? processor->getLatencySamples() : 0;
        if (!active)
            fail(name + " could not restart after a latency change");
    }
    ~Vst() override {
        frame.detach();
        if (started)
            processor->setProcessing(false);
        if (active)
            component->setActive(false);
        if (fromComponent && fromController) {
            fromComponent->disconnect(fromController);
            fromController->disconnect(fromComponent);
        }
        if (fromComponent)
            fromComponent->release();
        if (fromController)
            fromController->release();
        if (controller) {
            controller->setComponentHandler(nullptr);
            if (separate)
                controller->terminate();
            controller->release();
        }
        if (processor)
            processor->release();
        if (initialized)
            component->terminate();
        if (component)
            component->release();
    }
    void reset() override {
        if (started)
            processor->setProcessing(false);
        started = false;
    }
    void process(float* l, float* r, int n, std::span<const float> v, const Context& ctx) override {
        if (!active)
            return;
        if (!started) {
            processor->setProcessing(true);
            started = true;
        }
        changes.count = 0;
        for (size_t i = 0; i < ids.size(); ++i) {
            if (v[i] == last[i])
                continue;
            auto& q = changes.queues[changes.count++];
            q.id = ids[i];
            q.value = last[i] = v[i];
            if (separate)
                updates.push({q.id, q.value});
        }
        events.keys = &ctx.keys;
        ProcessContext time{};
        time.state = ProcessContext::kTempoValid | ProcessContext::kTimeSigValid |
                     ProcessContext::kProjectTimeMusicValid;
        if (ctx.playing)
            time.state |= ProcessContext::kPlaying;
        time.sampleRate = rate;
        time.projectTimeSamples = ctx.position;
        time.projectTimeMusic = ctx.position * double(ctx.tempo) / (60. * rate);
        time.timeSigNumerator = time.timeSigDenominator = 4;
        time.tempo = ctx.tempo;
        ports.prepare(l, r, n, ctx.sidechain);
        AudioBusBuffers in[2], out;
        in[0].numChannels = ports.inputs;
        in[0].channelBuffers32 = ports.in;
        in[1].numChannels = ports.auxiliary;
        in[1].channelBuffers32 = ports.in + 2;
        if (ctx.sidechain.empty())
            in[1].silenceFlags = (1u << ports.auxiliary) - 1;
        out.numChannels = ports.outputs;
        out.channelBuffers32 = ports.out;
        ProcessData data;
        data.processMode = kRealtime;
        data.numSamples = n;
        data.numInputs = ports.auxiliary ? 2 : ports.inputs ? 1 : 0;
        data.numOutputs = 1;
        data.inputs = in;
        data.outputs = &out;
        data.inputEvents = &events;
        data.inputParameterChanges = &changes;
        outputs.count = 0;
        data.outputParameterChanges = &outputs;
        data.processContext = &time;
        if (processor->process(data) == kResultOk) {
            ports.finish(l, r, n);
            for (int i = 0; i < outputs.count; ++i) {
                auto& q = outputs.queues[i];
                if (q.valid)
                    updates.push({q.id, q.value});
            }
        } else
            failed = true;
    }
};
} // namespace
std::vector<Descriptor> scanVst(const QString& file) {
    auto mod = acquire(file);
    auto factory = mod->factory;
    std::vector<Descriptor> result;
    auto n = std::min(factory->countClasses(), 4096);
    for (int i = 0; i < n; ++i) {
        PClassInfo info{};
        if (factory->getClassInfo(i, &info) == kResultOk &&
            std::strcmp(info.category, kVstAudioEffectClass) == 0)
            result.push_back(
                {"VST3", file, QString::fromLatin1(QByteArray(info.cid, 16).toHex()), info.name});
    }
    return result;
}
std::shared_ptr<Plugin> makeVst(const Descriptor& d, const QByteArray& state) {
    auto unit = std::make_shared<Vst>();
    unit->init(d, state);
    return unit;
}
} // namespace fw
