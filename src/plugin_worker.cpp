#include "bridge.h"
#include "plugin_paths.h"
#include <QCoreApplication>
#include <QSocketNotifier>
#include <QTimer>
#include <sys/mman.h>
#include <sys/prctl.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
namespace {
using namespace fw;
bool reply(int fd, bool ok) {
    return ::write(fd, ok ? "Y" : "N", 1) == 1;
}
struct Editor {
    Plugin& unit;
    Display* display = nullptr;
    Window window = 0;
    Atom closeMessage = 0;
    bool attached = false;
    std::unique_ptr<QSocketNotifier> events;
    explicit Editor(Plugin& p) : unit(p) {}
    void close() {
        if (attached)
            unit.detachEditor();
        attached = false;
        unit.resizeView = {};
        if (window)
            XDestroyWindow(display, window);
        window = 0;
        if (display)
            XFlush(display);
    }
    ~Editor() {
        close();
        events.reset();
        if (display)
            XCloseDisplay(display);
    }
    void drain() {
        if (!display)
            return;
        while (XPending(display)) {
            XEvent event;
            XNextEvent(display, &event);
            if (event.xany.window == window && event.type == ClientMessage &&
                Atom(event.xclient.data.l[0]) == closeMessage)
                close();
        }
    }
    // Only the explicit GUI diagnostic requests this. Inspect a mapped
    // child of the editor, without retaining or exporting any pixels.
    EditorStatus status() {
        if (!window || !attached)
            return {};
        Window root, parent, *children = nullptr;
        unsigned size = 0;
        if (!XQueryTree(display, window, &root, &parent, &children, &size))
            return {};
        EditorStatus result;
        for (unsigned i = 0; i < size; ++i) {
            XWindowAttributes info{};
            if (!XGetWindowAttributes(display, children[i], &info) || info.map_state != IsViewable ||
                info.c_class != InputOutput || info.width < 32 || info.height < 32 ||
                info.width > 8192 || info.height > 8192)
                continue;
            result = {info.width, info.height, false};
            int w = std::min(info.width, 640), h = std::min(info.height, 480);
            auto img = XGetImage(display, children[i], (info.width - w) / 2, (info.height - h) / 2, w,
                                 h, AllPlanes, ZPixmap);
            if (img) {
                auto first = XGetPixel(img, 0, 0);
                for (int y = 0; y < h && !result.painted; y += 6)
                    for (int x = 0; x < w; x += 6)
                        if (XGetPixel(img, x, y) != first) {
                            result.painted = true;
                            break;
                        }
                XDestroyImage(img);
            }
            if (result.painted)
                break;
        }
        if (children)
            XFree(children);
        return result;
    }
    bool open() {
        if (window) {
            XMapRaised(display, window);
            XFlush(display);
            return true;
        }
        if (!display) {
            display = XOpenDisplay(nullptr);
            if (!display)
                return false;
            events =
                std::make_unique<QSocketNotifier>(ConnectionNumber(display), QSocketNotifier::Read);
            QObject::connect(events.get(), &QSocketNotifier::activated, events.get(),
                             [this] { drain(); });
            closeMessage = XInternAtom(display, "WM_DELETE_WINDOW", False);
        }
        window =
            XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 640, 420, 0, 0, 0x171c23);
        XStoreName(display, window, unit.name.toUtf8().constData());
        XSetWMProtocols(display, window, &closeMessage, 1);
        XSync(display, False);
        unit.resizeView = [this](int w, int h) {
            if (window && w > 0 && h > 0 && w <= 8192 && h <= 8192) {
                XResizeWindow(display, window, unsigned(w), unsigned(h));
                XFlush(display);
            }
        };
        attached = unit.attachEditor(window);
        if (!attached) {
            close();
            return false;
        }
        XMapRaised(display, window);
        XFlush(display);
        return true;
    }
};
void audioLoop(int fd, int out, BridgePage& page, Plugin& plug) {
    char message;
    while (true) {
        auto n = ::read(fd, &message, 1);
        if (n < 0 && errno == EINTR)
            continue;
        if (n != 1)
            return;
        if (message == 'R')
            plug.reset();
        else if (message == 'P') {
            Context ctx{page.position, page.tempo, page.playing, page.keys};
            if (page.keyed)
                ctx.sidechain = {page.key, size_t(page.frames)};
            plug.process(page.l, page.r, page.frames, {page.values, plug.params.size()}, ctx);
            if (plug.failed) {
                reply(out, false);
                return;
            }
            page.latency = plug.latency.load();
            if (plug.restartRequested.exchange(false))
                page.restart = true;
        } else
            return;
        if (!reply(out, true))
            return;
    }
}
} // namespace
int main(int argc, char** argv) {
    if (argc != 6)
        return 2;
    XInitThreads();
    int memory = atoi(argv[1]), audio = atoi(argv[2]), control = atoi(argv[3]);
    int audioOut = atoi(argv[4]), controlOut = atoi(argv[5]);
    const auto parent = getppid();
    struct stat st {};
    if (fstat(memory, &st) || st.st_size != sizeof(BridgePage) || fcntl(memory, F_GET_SEALS) < 0 ||
        fstat(control, &st) || !S_ISFIFO(st.st_mode) || fstat(audio, &st) || !S_ISFIFO(st.st_mode))
        return 2;
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) || parent != getppid())
        return 2;
    rlimit limit{0, 0};
    setrlimit(RLIMIT_CORE, &limit);
    void* ptr = mmap(nullptr, sizeof(BridgePage), PROT_READ | PROT_WRITE, MAP_SHARED, memory, 0);
    if (ptr == MAP_FAILED)
        return 2;
    ::close(memory);
    auto& page = *static_cast<BridgePage*>(ptr);
    QCoreApplication app(argc, argv);
    try {
        QDataStream in(page.get());
        Descriptor d;
        QByteArray state;
        in >> d.format >> d.path >> d.id >> d.name >> state;
        if (in.status() != QDataStream::Ok || d.native())
            fail("Invalid plug-in request");
        preparePluginEnvironment(d.path);
        auto slot = loadLocal(d, state);
        auto& plug = *slot.unit;
        if (plug.params.size() > BridgePage::maxParams)
            fail("Too many parameters");
        QByteArray info;
        QDataStream out(&info, QIODevice::WriteOnly);
        out << plug.name << plug.instrument << plug.acceptsSidechain << int(plug.params.size());
        for (size_t i = 0; i < plug.params.size(); ++i) {
            auto& param = plug.params[i];
            out << param.name << param.initial;
            page.edits[i] = -1;
        }
        plug.edited = [&](int i, float v) {
            if (i >= 0 && i < int(plug.params.size()) && std::isfinite(v)) {
                page.edits[i] = std::clamp(v, 0.f, 1.f);
                page.changes = true;
            }
        };
        page.put(info);
        page.latency = plug.latency.load();
        Editor editor(plug);
        QSocketNotifier commands(control, QSocketNotifier::Read);
        QObject::connect(&commands, &QSocketNotifier::activated, &app, [&] {
            char cmd;
            if (::read(control, &cmd, 1) != 1 || cmd == 'Q') {
                app.quit();
                return;
            }
            bool success = true;
            try {
                if (cmd == 'E') {
                    plug.editorValues({page.values, plug.params.size()});
                    success = editor.open();
                } else if (cmd == 'V')
                    success = plug.supportsEditor();
                else if (cmd == 'G') {
                    auto status = editor.status();
                    QByteArray data;
                    QDataStream stream(&data, QIODevice::WriteOnly);
                    stream << status.width << status.height << status.painted;
                    page.put(data);
                } else if (cmd == 'C')
                    editor.close();
                else if (cmd == 'S')
                    page.put(plug.state());
                else if (cmd == 'A') {
                    plug.reactivate();
                    page.latency = plug.latency.load();
                } else
                    success = false;
            } catch (...) {
                success = false;
            }
            reply(controlOut, success);
        });
        QTimer idle;
        QObject::connect(&idle, &QTimer::timeout, &app, [&] {
            editor.drain();
            plug.idle();
            if (plug.restartRequested.exchange(false))
                page.restart = true;
        });
        idle.start(16);
        std::thread worker([&] { audioLoop(audio, audioOut, page, plug); });
        reply(controlOut, true);
        app.exec();
        worker.join();
        plug.edited = {};
    } catch (const std::exception& e) {
        page.put(QByteArray(e.what()).left(4096));
        reply(controlOut, false);
        return 1;
    }
    return 0;
}
