#include "bridge.h"
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <chrono>
#include <iostream>
using namespace fw;
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Worker line %1  ").arg(__LINE__) + #x);                                      \
    } while (false)
void editor(const Descriptor& d, int w, int h) {
    auto fx = loadLocal(d, {}).unit;
    int width = 0, height = 0;
    float value = 0;
    fx->resizeView = [&](int x, int y) {
        width = x;
        height = y;
    };
    fx->edited = [&](int i, float v) {
        CHECK(i == 0);
        value = v;
    };
    for (int i = 0; i < 2; ++i) {
        CHECK(fx->attachEditor(123));
        CHECK(width == w && height == h && value == .375f);
        fx->idle();
        fx->detachEditor();
        width = height = 0;
        value = 0;
    }
    // The regular headless suite verifies that losing the display does not
    // take the DSP offline. A desktop run also exercises X11 and IPC together.
    auto isolated = load(d);
    bool display = qEnvironmentVariableIntValue("FRETWORK_TEST_X11") == 1;
    for (int i = 0; i < 2; ++i) {
        CHECK(isolated.unit->showEditor(isolated.values) == display);
        if (display) {
            CHECK(isolated.unit->collectEdits(isolated.values));
            CHECK(isolated.values.at(0) == .375f);
            isolated.values[0] = .5f;
        }
        isolated.unit->closeEditor();
        CHECK(!isolated.unit->failed);
    }
}
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (qEnvironmentVariableIntValue("FRETWORK_TEST_X11") != 1)
        qunsetenv("DISPLAY");
    try {
        CHECK(argc == 3);
        auto d = scanFile(app.arguments().at(1)).at(0);
        editor(d, 480, 320);
#ifdef FW_LEGACY_VST
        auto list = scanFile(app.arguments().at(2));
        auto it = std::find_if(list.begin(), list.end(), [](auto& x) { return x.format == "VST2"; });
        CHECK(it != list.end());
        editor(*it, 400, 240);
#endif
        QTemporaryDir dir;
        CHECK(dir.isValid());
        Project p;
        p.master = 0;
        auto sample = std::make_shared<Sample>();
        sample->audio.assign(2400, {.2f, -.2f});
        sample->index();
        Clip c;
        c.sample = sample;
        c.length = 2400;
        p.tracks[0].clips = {c};
        auto& rack = p.tracks[0].rack;
        rack = {load(d), load(d)};
        Engine e;
        e.publish(p);
        e.playing = true;
        Stereo out[128];
        e.process(nullptr, out, 128);
        CHECK(out[0].l == .05f);
        for (float fault : {0.f, 1.f}) {
            rack[0].values[0] = fault;
            e.publish(p);
            auto start = std::chrono::steady_clock::now();
            e.process(nullptr, out, 128);
            CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(450));
            CHECK(rack[0].unit->failed && !rack[1].unit->failed && out[0].l == .1f);
            rack[0].unit->idle();
            CHECK(e.refreshLatency(p));
            e.process(nullptr, out, 128);
            CHECK(out[0].l == .1f);
            rack[0] = load(d);
            e.publish(p);
            e.process(nullptr, out, 128);
            CHECK(out[0].l == .05f);
        }
        auto file = dir.filePath("safe.wav");
        writeBytes(file, "original");
        rack[0].values[0] = 0;
        bool rejected = false;
        try {
            bounce(p, file, 0, 2400);
        } catch (...) {
            rejected = true;
        }
        QFile f(file);
        CHECK(f.open(QIODevice::ReadOnly));
        CHECK(rejected && f.readAll() == "original");
        std::cout << "Editor handshake, crash, timeout, restart and export preservation passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
