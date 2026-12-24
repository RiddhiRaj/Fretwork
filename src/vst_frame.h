#pragma once
#include "core.h"
#include "vst_view.h"
#include <QSocketNotifier>
#include <QTimer>
#include <cstring>
#include <map>
namespace fw {
class EditorFrame final : public Steinberg::IPlugFrame, public Steinberg::Linux::IRunLoop {
    using Result = Steinberg::tresult;
    using Events = Steinberg::Linux::IEventHandler;
    using Timers = Steinberg::Linux::ITimerHandler;
    using View = Steinberg::IPlugView;
    using Rect = Steinberg::ViewRect;
    std::multimap<Events*, std::unique_ptr<QSocketNotifier>> events;
    std::map<Timers*, std::unique_ptr<QTimer>> timers;
    Plugin& unit;
    View* view = nullptr;
    bool visible = false;

  public:
    explicit EditorFrame(Plugin& p) : unit(p) {}
    Result queryInterface(const Steinberg::TUID id, void** out) override {
        using namespace Steinberg;
        *out = nullptr;
        if (!std::memcmp(id, IPlugFrame_iid, 16) || !std::memcmp(id, FUnknown_iid, 16))
            *out = static_cast<IPlugFrame*>(this);
        if (!std::memcmp(id, Linux::IRunLoop_iid, 16))
            *out = static_cast<Linux::IRunLoop*>(this);
        return *out ? kResultOk : kNoInterface;
    }
    Steinberg::uint32 addRef() override { return 2; }
    Steinberg::uint32 release() override { return 1; }
    Result resizeView(View* sender, Rect* r) override {
        if (!r || !sender || sender != view)
            return Steinberg::kInvalidArgument;
        int64_t w = int64_t(r->right) - r->left, h = int64_t(r->bottom) - r->top;
        if (w <= 0 || h <= 0 || w > 8192 || h > 8192)
            return Steinberg::kInvalidArgument;
        if (unit.resizeView)
            unit.resizeView(int(w), int(h));
        return visible ? view->onSize(r) : Steinberg::kResultOk;
    }
    Result registerTimer(Timers* handler, Steinberg::uint64 ms) override {
        if (!handler || timers.contains(handler))
            return Steinberg::kInvalidArgument;
        auto timer = std::make_unique<QTimer>();
        QObject::connect(timer.get(), &QTimer::timeout, timer.get(), [handler] { handler->onTimer(); });
        timer->start(int(std::clamp<Steinberg::uint64>(ms, 1, INT_MAX)));
        timers.emplace(handler, std::move(timer));
        return Steinberg::kResultOk;
    }
    Result unregisterTimer(Timers* handler) override {
        auto it = timers.find(handler);
        if (it == timers.end())
            return Steinberg::kResultFalse;
        it->second->stop();
        it->second.release()->deleteLater();
        timers.erase(it);
        return Steinberg::kResultOk;
    }
    Result registerEventHandler(Events* handler, int fd) override {
        if (!handler || fd < 0)
            return Steinberg::kInvalidArgument;
        auto notifier = std::make_unique<QSocketNotifier>(fd, QSocketNotifier::Read);
        QObject::connect(notifier.get(), &QSocketNotifier::activated, notifier.get(),
                         [handler, fd] { handler->onFDIsSet(fd); });
        events.emplace(handler, std::move(notifier));
        return Steinberg::kResultOk;
    }
    Result unregisterEventHandler(Events* handler) override {
        auto [begin, end] = events.equal_range(handler);
        if (begin == end)
            return Steinberg::kResultFalse;
        for (auto it = begin; it != end; ++it) {
            it->second->setEnabled(false);
            it->second.release()->deleteLater();
        }
        events.erase(begin, end);
        return Steinberg::kResultOk;
    }
    bool attach(View* created, uintptr_t parent) {
        view = created;
        if (!view)
            return false;
        constexpr auto platform = "X11EmbedWindowID";
        if (view->isPlatformTypeSupported(platform) != Steinberg::kResultOk) {
            detach();
            return false;
        }
        view->setFrame(this);
        Rect r{};
        if (view->getSize(&r) == Steinberg::kResultOk)
            resizeView(view, &r);
        visible = view->attached(reinterpret_cast<void*>(parent), platform) == Steinberg::kResultOk;
        if (!visible) {
            detach();
            return false;
        }
        if (view->getSize(&r) == Steinberg::kResultOk)
            resizeView(view, &r);
        view->onFocus(true);
        return true;
    }
    void detach() {
        if (!view)
            return;
        if (visible) {
            view->onFocus(false);
            view->removed();
        }
        visible = false;
        view->setFrame(nullptr);
        view->release();
        view = nullptr;
        events.clear();
        timers.clear();
    }
};
} // namespace fw
