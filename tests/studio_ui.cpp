#include "live_midi.h"
#include "warp.h"
#include "window.h"
#include <QTest>
#include <QtWidgets>
#include <unistd.h>
namespace fw {
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Studio UI line %1   ").arg(__LINE__) + #x);                                  \
    } while (false)
void midiCheck() {
    MidiPerformance m;
    int cc = -1, value = -1;
    std::vector<float> events;
    m.note = [&](int p, float v) {
        CHECK(p == 62);
        events.push_back(v);
    };
    m.control = [&](int c, int v) {
        cc = c;
        value = v;
    };
    m.begin(107);
    m.input(0x96, 62, 80, 117);
    m.input(0xb6, 64, 127, 120);
    m.input(0x86, 62, 0, 212);
    CHECK(events.size() == 1);
    m.input(0xb6, 64, 0, 217);
    m.input(0xb6, 7, 82, 300);
    m.input(0x90, 62, 127, 310);
    m.input(0x90, 62, 0, 510);
    auto clip = m.finish(650);
    CHECK(cc == 7 && value == 82 && clip.start == 107 && clip.length == 543);
    CHECK(clip.notes.size() == 2 && clip.notes[0].start == 10 && clip.notes[0].length == 100);
    CHECK(clip.notes[1].length == 200 && events.size() == 4 && events[1] == 0);
}
Project fixture() {
    Project p;
    p.name = "Restored session";
    auto src = std::make_shared<Sample>();
    src->audio.resize(rate * 2);
    for (int i = 0; i < rate * 2; ++i) {
        float v = .72f * std::exp(-(i % 11500) / 3450.f) * std::sin(i * .55f) *
                  (.68f + .31f * std::cos(i * .006f));
        src->audio[i] = {v, v};
    }
    src->index();
    Clip c;
    c.name = "Reference";
    c.length = src->frames();
    c.sample = src;
    p.tracks[0].clips.push_back(c);
    return p;
}
struct WindowTest {
    static void run() {
        QTemporaryDir dir;
        CHECK(dir.isValid());
        qputenv("FRETWORK_SESSIONS", dir.path().toUtf8());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir.path());
        QSettings().setValue("driver", "dummy");
        midiCheck();
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {"--crash-session"});
        CHECK(child.waitForFinished(10000) && child.exitCode() == 0);
        Window w;
        w.show();
        w.activateWindow();
        CHECK(w.p.name == "Restored session" && w.path.isEmpty() && w.dirty &&
              w.p.tracks[0].clips[0].length == rate * 2);
        CHECK(!w.p.tracks[0].rack[0].unit);
        Recovery other;
        CHECK(other.latest().isEmpty());
        CHECK(w.recovery.checkpoint(w.p).isEmpty());
        QDir recoveryRoot(Recovery::root());
        CHECK(QTest::qWaitFor(
            [&] {
                for (auto& dir : recoveryRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                    auto file = recoveryRoot.filePath(dir + "/Autosave.fret");
                    if (w.recovery.owns(file) && QFileInfo::exists(file)) {
                        CHECK(!w.recovery.owns(recoveryRoot.filePath(dir + "/Personal.fret")));
                        return true;
                    }
                }
                return false;
            },
            2000));
        w.path = dir.filePath("recovered.fret");
        CHECK(w.save());
        CHECK(other.latest().isEmpty());
        w.replace(fixture());
        w.select(0, 0);
        auto drive = [&](QString name, auto start, auto visit) {
            std::exception_ptr failure;
            bool visited = false;
            QTimer::singleShot(60, [&] {
                auto d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                try {
                    CHECK(d && d->objectName() == name);
                    visited = true;
                    visit(*d);
                } catch (...) {
                    failure = std::current_exception();
                    if (d)
                        d->reject();
                }
            });
            start();
            if (failure)
                std::rethrow_exception(failure);
            CHECK(visited);
        };
        drive(
            "pluginPicker", [&] { w.insert(); },
            [&](QDialog& picker) {
                auto windows = picker.findChild<QPushButton*>("windowsPlugins");
                CHECK(windows);
                drive(
                    "windowsSetup", [&] { windows->click(); },
                    [](QDialog& bridge) {
                        CHECK(bridge.findChild<QPushButton*>("scanWrappers"));
                        bridge.reject();
                    });
                picker.reject();
            });
        CHECK(w.p.tracks[0].rack.empty());
        drive(
            "warpDialog", [&] { w.warpClip(); },
            [](QDialog& d) {
                auto canvas = d.findChild<QWidget*>("warpCanvas");
                CHECK(canvas);
                d.findChild<QDoubleSpinBox*>("duration")->setValue(2.5);
                auto point = canvas->rect().center();
                QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, point);
                QMouseEvent move(QEvent::MouseMove, point + QPoint(72, 3), Qt::NoButton, Qt::LeftButton,
                                 Qt::NoModifier);
                QCoreApplication::sendEvent(canvas, &move);
                QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, point + QPoint(72, 3));
                CHECK(d.grab().save("warp.png"));
                d.findChild<QPushButton*>("primary")->click();
            });
        CHECK(w.clip()->warp && w.clip()->warp->markers.size() == 3 &&
              w.clip()->length == rate * 5 / 2);
        w.history(false);
        CHECK(!w.p.tracks[0].clips[0].warp);
        w.addTrack(Voice::Drums);
        auto bank = std::make_shared<PadBank>();
        (*bank)[0].name = "Reference";
        (*bank)[0].sample = w.p.tracks[0].clips[0].sample;
        w.track().pads = bank;
        drive(
            "sampleEditor", [&] { w.sampleEditor(); },
            [](QDialog& d) {
                auto grid = d.findChild<QWidget*>("steps");
                CHECK(grid);
                QTest::mouseClick(grid, Qt::LeftButton, Qt::NoModifier, {151, 30});
                d.findChild<QDoubleSpinBox*>("padGain")->setValue(-6.5);
                d.findChild<QPushButton*>("patternPlay")->click();
                QTest::qWait(100);
                CHECK(d.grab().save("steps.png"));
                d.findChild<QPushButton*>("primary")->click();
            });
        CHECK(w.clip()->notes.size() == 1 && w.clip()->notes[0].pitch == 36 &&
              w.track().pad(36)->db == -6.5f);
        drive(
            "liveMidi", [&] { w.liveMidi(); },
            [&](QDialog& d) {
                auto rec = d.findChild<QPushButton*>("midiRecord");
                CHECK(rec);
                rec->click();
                CHECK(QTest::qWaitFor([&] { return w.engine.position.load() > 500; }, 2000));
                QTest::keyPress(&d, Qt::Key_A);
                QTest::qWait(60);
                CHECK(d.grab().save("live-midi.png"));
                QTest::keyRelease(&d, Qt::Key_A);
                rec->click();
                d.accept();
            });
        CHECK(w.track().clips.size() == 2 && w.clip()->notes.size() == 1 &&
              w.clip()->notes[0].pitch == 36 && w.clip()->notes[0].length > 100);
        w.addTrack(Voice::Sampler);
        w.track().pads = bank;
        drive(
            "sampleEditor", [&] { w.sampleEditor(); },
            [](QDialog& d) {
                auto root = d.findChild<QSpinBox*>("sampleRoot");
                CHECK(root && root->isVisible());
                root->setValue(67);
                d.findChild<QPushButton*>("previewPad")->click();
                d.reject();
            });
        CHECK(w.track().pad(60)->root == 60);
        w.replace(Project());
        w.addTrack(Voice::Audio);
        for (int i = 0; i < 2; ++i) {
            w.p.tracks[i].input = i;
            w.p.tracks[i].armed = true;
        }
        w.config.driver = "dummy";
        w.config.channels = 2;
        w.device.open(w.config);
        auto undo = w.undo.size();
        w.recording();
        CHECK(w.take && w.take->linked.size() == 1);
        CHECK(QTest::qWaitFor([&] { return w.take && w.take->frames > 4096; }, 2000));
        w.startDrops = w.device.dropouts();
        w.stop();
        CHECK(w.undo.size() == undo + 1);
        CHECK(w.p.tracks[0].clips.size() == 1 && w.p.tracks[1].clips.size() == 1);
        auto a = w.p.tracks[0].clips[0], b = w.p.tracks[1].clips[0];
        CHECK(a.start == b.start && a.length == b.length && a.sample != b.sample);
        w.history(false);
        CHECK(w.p.tracks[0].clips.empty() && w.p.tracks[1].clips.empty());
    }
};
} // namespace fw
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Fretwork");
    QCoreApplication::setApplicationName("studio-test");
    fw::style();
    try {
        if (app.arguments().contains("--crash-session")) {
            fw::Recovery recovery;
            auto project = fw::fixture();
            fw::Slot stub;
            stub.desc = {"VST3", "/not-a-real-plugin", "fixture", "Offline processor"};
            project.tracks[0].rack.push_back(stub);
            recovery.changed();
            if (!recovery.checkpoint(project).isEmpty())
                return 1;
            for (int i = 0; i < 500; ++i) {
                QDir root(fw::Recovery::root());
                for (auto& dir : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                    if (QFileInfo::exists(root.filePath(dir + "/Autosave.fret")))
                        _exit(0);
                QThread::msleep(10);
            }
            return 2;
        }
        fw::WindowTest::run();
    } catch (const std::exception& e) {
        qCritical() << e.what();
        return 1;
    }
}
