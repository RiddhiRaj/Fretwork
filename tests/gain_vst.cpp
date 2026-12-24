#include "fixture_delay.h"
#include <cstring>
#include <pluginterfaces/base/ibstream.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>
using namespace Steinberg;
using namespace Steinberg::Vst;

#ifdef TEST_HOST
#include "vst_view.h"
#include <cstdlib>
#include <pluginterfaces/vst/ivsthostapplication.h>
#include <unistd.h>
struct TestView final : IPlugView {
    unsigned refs = 1;
    IPlugFrame* frame = nullptr;
    IComponentHandler* handler = nullptr;
    tresult queryInterface(const TUID, void** out) override {
        *out = nullptr;
        return kNoInterface;
    }
    uint32 addRef() override { return ++refs; }
    uint32 release() override {
        auto left = --refs;
        if (!left)
            delete this;
        return left;
    }
    tresult setFrame(IPlugFrame* f) override {
        frame = f;
        return kResultOk;
    }
    tresult isPlatformTypeSupported(FIDString type) override {
        return std::strcmp(type, "X11EmbedWindowID") ? kResultFalse : kResultOk;
    }
    tresult attached(void* parent, FIDString type) override {
        if (!parent || !frame || !handler || isPlatformTypeSupported(type) != kResultOk)
            return kResultFalse;
        Linux::IRunLoop* loop = nullptr;
        if (frame->queryInterface(Linux::IRunLoop_iid, reinterpret_cast<void**>(&loop)) != kResultOk ||
            !loop)
            return kResultFalse;
        loop->release();
        ViewRect bounds{0, 0, 480, 320};
        frame->resizeView(this, &bounds);
        handler->beginEdit(50);
        handler->performEdit(50, .375);
        handler->endEdit(50);
        return kResultOk;
    }
    tresult removed() override { return kResultOk; }
    tresult onWheel(float) override { return kResultFalse; }
    tresult onKeyDown(char16, int16, int16) override { return kResultFalse; }
    tresult onKeyUp(char16, int16, int16) override { return kResultFalse; }
    tresult getSize(ViewRect* r) override {
        *r = {0, 0, 480, 320};
        return kResultOk;
    }
    tresult onSize(ViewRect*) override { return kResultOk; }
    tresult onFocus(TBool) override { return kResultOk; }
    tresult canResize() override { return kResultFalse; }
    tresult checkSizeConstraint(ViewRect*) override { return kResultFalse; }
};
#endif
struct Gain final : IComponent, IAudioProcessor, IEditController {
    unsigned refs = 1;
    float gain = .5f;
    FixtureDelay delay;
    bool ready = false;
    tresult queryInterface(const TUID id, void** obj) override {
        if (!std::memcmp(id, IComponent_iid, 16) || !std::memcmp(id, FUnknown_iid, 16))
            *obj = static_cast<IComponent*>(this);
        else if (!std::memcmp(id, IAudioProcessor_iid, 16))
            *obj = static_cast<IAudioProcessor*>(this);
        else if (!std::memcmp(id, IEditController_iid, 16))
            *obj = static_cast<IEditController*>(this);
        else {
            *obj = nullptr;
            return kNoInterface;
        }
        addRef();
        return kResultOk;
    }
    uint32 addRef() override { return ++refs; }
    uint32 release() override {
        auto result = --refs;
        if (!result)
            delete this;
        return result;
    }
    tresult initialize(FUnknown* ctx) override {
#ifdef TEST_HOST
        IHostApplication* host = nullptr;
        if (!ctx ||
            ctx->queryInterface(IHostApplication_iid, reinterpret_cast<void**>(&host)) != kResultOk)
            return kResultFalse;
        IMessage* message = nullptr;
        TUID iid;
        std::memcpy(iid, IMessage_iid, 16);
        auto ok = host->createInstance(iid, iid, reinterpret_cast<void**>(&message));
        host->release();
        if (ok != kResultOk || !message)
            return kResultFalse;
        message->setMessageID("edit");
        auto a = message->getAttributes();
        a->addRef();
        a->setInt("param", 50);
        a->setFloat("value", .25);
        a->setString("text", u"test");
        a->setBinary("data", "abc", 3);
        message->release();
        int64 id = 0;
        double value = 0;
        TChar text[3]{};
        uint32 size = 0;
        const void* bytes = nullptr;
        bool passed = a->getInt("param", id) == kResultOk && id == 50 &&
                      a->getFloat("value", value) == kResultOk && value == .25 &&
                      a->getString("text", text, sizeof(text)) == kResultOk && text[1] == 'e' &&
                      text[2] == 0 && a->getBinary("data", bytes, size) == kResultOk && size == 3 &&
                      !std::memcmp(bytes, "abc", 3);
        a->release();
        if (!passed)
            return kResultFalse;
#endif
        return ctx ? kResultOk : kResultFalse;
    }
    tresult terminate() override { return kResultOk; }
    tresult getControllerClassId(TUID) override { return kResultFalse; }
    tresult setIoMode(IoMode) override { return kResultOk; }
    int32 getBusCount(MediaType t, BusDirection d) override {
        return t == kAudio ? (d == kInput ? FixtureDelay::buses : 1) : 0;
    }
    tresult getBusInfo(MediaType, BusDirection, int32 index, BusInfo& b) override {
        b.busType = index == 0 ? kMain : kAux;
        b.channelCount = 2;
        return kResultOk;
    }
    tresult getRoutingInfo(RoutingInfo&, RoutingInfo&) override { return kNotImplemented; }
    tresult activateBus(MediaType, BusDirection, int32, TBool) override { return kResultOk; }
    tresult setActive(TBool) override { return kResultOk; }
    tresult setState(IBStream* s) override {
        int32 n = 0;
        return s->read(&gain, sizeof gain, &n) == kResultOk && n == sizeof gain ? kResultOk
                                                                                : kResultFalse;
    }
    tresult getState(IBStream* s) override { return s->write(&gain, sizeof gain); }
    tresult setComponentState(IBStream*) override { return kNotImplemented; }
    int32 getParameterCount() override { return 1; }
    tresult getParameterInfo(int32, ParameterInfo& p) override {
        p.id = 50;
        p.defaultNormalizedValue = .5;
        std::memcpy(p.title, u"Gain", 10);
        return kResultOk;
    }
    tresult getParamStringByValue(ParamID, ParamValue, String128) override { return kNotImplemented; }
    tresult getParamValueByString(ParamID, TChar*, ParamValue&) override { return kNotImplemented; }
    ParamValue normalizedParamToPlain(ParamID, ParamValue v) override { return v; }
    ParamValue plainParamToNormalized(ParamID, ParamValue v) override { return v; }
    ParamValue getParamNormalized(ParamID) override { return gain; }
    tresult setParamNormalized(ParamID, ParamValue v) override {
        gain = v;
        return kResultOk;
    }
    IComponentHandler* handler = nullptr;
    tresult setComponentHandler(IComponentHandler* h) override {
        handler = h;
        return kResultOk;
    }
    IPlugView* createView(FIDString type) override {
#ifdef TEST_HOST
        if (std::strcmp(type, "editor"))
            return nullptr;
        auto* view = new TestView;
        view->handler = handler;
        return view;
#else
        (void)type;
        return nullptr;
#endif
    }
    tresult setBusArrangements(SpeakerArrangement*, int32, SpeakerArrangement*, int32) override {
        return kResultOk;
    }
    tresult getBusArrangement(BusDirection, int32, SpeakerArrangement&) override {
        return kNotImplemented;
    }
    tresult canProcessSampleSize(int32 s) override { return s == kSample32 ? kResultOk : kResultFalse; }
    uint32 getLatencySamples() override { return FixtureDelay::frames; }
    tresult setupProcessing(ProcessSetup& s) override {
        return s.sampleRate == 48000 ? kResultOk : kResultFalse;
    }
    tresult setProcessing(TBool s) override {
        if (!s)
            delay = {};
        ready = s;
        return kResultOk;
    }
    uint32 getTailSamples() override { return 0; }
    tresult process(ProcessData& d) override {
#ifdef TEST_HOST
        int32 index = 0;
        auto* queue =
            d.outputParameterChanges ? d.outputParameterChanges->addParameterData(53, index) : nullptr;
        if (!queue || queue->addPoint(0, .33, index) != kResultOk)
            std::abort();
#endif
        if (!ready || !d.processContext || d.numInputs != FixtureDelay::buses || d.numOutputs != 1)
            return kResultFalse;
        if (auto* changes = d.inputParameterChanges; changes && changes->getParameterCount()) {
            auto* q = changes->getParameterData(0);
            int32 at;
            double v;
            if (q->getParameterId() == 50 && q->getPoint(0, at, v) == kResultOk)
                gain = v;
        }
#ifdef TEST_HOST
        if (gain == 0)
            std::abort();
        if (gain == 1)
            usleep(800000);
#endif
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < d.numSamples; ++i)
                d.outputs[0].channelBuffers32[ch][i] =
                    delay.tick(ch, gain * d.inputs[0].channelBuffers32[ch][i],
                               FixtureDelay::frames ? d.inputs[1].channelBuffers32[ch][i] : 0);
        return kResultOk;
    }
};
struct Factory final : IPluginFactory {
    tresult queryInterface(const TUID, void** obj) override {
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 addRef() override { return 2; }
    uint32 release() override { return 1; }
    tresult getFactoryInfo(PFactoryInfo*) override { return kNotImplemented; }
    int32 countClasses() override { return 1; }
    tresult getClassInfo(int32, PClassInfo* info) override {
        std::memcpy(info->cid, "fretwork-gain-01", 16);
        std::strcpy(info->name, "Gain");
        std::strcpy(info->category, kVstAudioEffectClass);
        return kResultOk;
    }
    tresult createInstance(FIDString id, FIDString iid, void** obj) override {
        if (std::memcmp(id, "fretwork-gain-01", 16) || std::memcmp(iid, IComponent_iid, 16))
            return kNoInterface;
        *obj = static_cast<IComponent*>(new Gain);
        return kResultOk;
    }
};
extern "C" IPluginFactory* GetPluginFactory() {
    static Factory f;
    return &f;
}
extern "C" bool ModuleEntry(void*) {
    return true;
}
extern "C" bool ModuleExit() {
    return true;
}
