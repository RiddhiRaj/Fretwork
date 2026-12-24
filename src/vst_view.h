#pragma once
#include <pluginterfaces/base/funknown.h>
// Linux view and event-loop ABI for the bundled Steinberg interfaces.
// https://github.com/steinbergmedia/vst3_pluginterfaces/blob/master/gui/iplugview.h
namespace Steinberg {
struct ViewRect {
    int32 left, top, right, bottom;
};
class IPlugFrame;
class IPlugView : public FUnknown {
  public:
    virtual tresult isPlatformTypeSupported(FIDString) = 0;
    virtual tresult attached(void*, FIDString) = 0;
    virtual tresult removed() = 0;
    virtual tresult onWheel(float) = 0;
    virtual tresult onKeyDown(char16, int16, int16) = 0;
    virtual tresult onKeyUp(char16, int16, int16) = 0;
    virtual tresult getSize(ViewRect*) = 0;
    virtual tresult onSize(ViewRect*) = 0;
    virtual tresult onFocus(TBool) = 0;
    virtual tresult setFrame(IPlugFrame*) = 0;
    virtual tresult canResize() = 0;
    virtual tresult checkSizeConstraint(ViewRect*) = 0;
};
class IPlugFrame : public FUnknown {
  public:
    virtual tresult resizeView(IPlugView*, ViewRect*) = 0;
};
DECLARE_CLASS_IID(IPlugFrame, 0x367FAF01, 0xAFA94693, 0x8D4DA2A0, 0xED0882A3)
namespace Linux {
class IEventHandler : public FUnknown {
  public:
    virtual void onFDIsSet(int) = 0;
};
class ITimerHandler : public FUnknown {
  public:
    virtual void onTimer() = 0;
};
class IRunLoop : public FUnknown {
  public:
    virtual tresult registerEventHandler(IEventHandler*, int) = 0;
    virtual tresult unregisterEventHandler(IEventHandler*) = 0;
    virtual tresult registerTimer(ITimerHandler*, uint64) = 0;
    virtual tresult unregisterTimer(ITimerHandler*) = 0;
};
DECLARE_CLASS_IID(IRunLoop, 0x18C35366, 0x97764F1A, 0x9C5B8385, 0x7A871389)
} // namespace Linux
} // namespace Steinberg
