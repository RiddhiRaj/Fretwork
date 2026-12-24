#include "fixture_delay.h"
#include <cstring>
#include <pluginterfaces/base/ibstream.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>
using namespace Steinberg;
using namespace Steinberg::Vst;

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
    tresult initialize(FUnknown* ctx) override { return ctx ? kResultOk : kResultFalse; }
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
    tresult setComponentHandler(IComponentHandler*) override { return kResultOk; }
    IPlugView* createView(FIDString) override { return nullptr; }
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
        if (!ready || !d.processContext || d.numInputs != FixtureDelay::buses || d.numOutputs != 1)
            return kResultFalse;
        if (auto* changes = d.inputParameterChanges; changes && changes->getParameterCount()) {
            auto* q = changes->getParameterData(0);
            int32 at;
            double v;
            if (q->getParameterId() == 50 && q->getPoint(0, at, v) == kResultOk)
                gain = v;
        }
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
