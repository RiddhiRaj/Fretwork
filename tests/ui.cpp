#include "window.h"
#include <QTest>
#include <QtWidgets>
#include <iostream>
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x)) {                                                                                    \
            std::cerr << "failed: " << #x << " (line " << __LINE__ << ")\n";                           \
            return 1;                                                                                  \
        }                                                                                              \
    } while (false)
namespace fw {
struct WindowTest {
    static int run() {
        QTemporaryDir dir;
        qputenv("FRETWORK_SESSIONS", dir.path().toUtf8());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir.path());
        QSettings().setValue("driver", "dummy");
        Window w;
        w.resize(1380, 910);
        w.show();
        w.activateWindow();
        QTest::qWait(280);
        CHECK(w.grab().save("session.png"));
        CHECK(w.device.active());
        CHECK(!w.device.captureActive());
        QTest::keyClick(&w, Qt::Key_Space);
        QTest::qWait(150);
        CHECK(w.engine.position > 0);
        QTest::keyClick(&w, Qt::Key_Escape);
        QTest::qWait(40);
        CHECK(!w.engine.playing);
        QTest::mouseClick(w.view, Qt::LeftButton, Qt::NoModifier, {300, WindowTest::bassY()});
        CHECK(w.clip() && !w.clip()->sample);
        w.tabs->setCurrentIndex(1);
        QTest::qWait(40);
        CHECK(w.roll);
        int n = w.clip()->notes.size();
        QTest::mouseClick(w.roll, Qt::LeftButton, Qt::NoModifier, {125, 50});
        CHECK(int(w.clip()->notes.size()) != n);
        QTest::qWait(30);
        w.grab().save("notes.png");
        w.tabs->setCurrentIndex(2);
        QTest::qWait(30);
        w.grab().save("mixer.png");
        w.tabs->setCurrentIndex(0);
        QTest::keyClick(&w, Qt::Key_D, Qt::ControlModifier);
        CHECK(w.track().clips.size() == 5);
        QTest::keyClick(&w, Qt::Key_Z, Qt::ControlModifier);
        CHECK(w.track().clips.size() == 4);
        w.replace(Project());
        w.resize(1080, 700);
        QTest::qWait(100);
        w.grab().save("empty.png");
        w.config.driver = "dummy";
        w.config.channels = 2;
        w.device.open(w.config);
        CHECK(w.device.captureActive());
        w.recording();
        QTest::qWait(180);
        CHECK(w.take && w.take->frames > 0);
        w.stop();
        CHECK(!w.take && w.clip() && w.clip()->sample);
        CHECK(w.clip()->length > 0);
        w.path = dir.filePath("test.fret");
        CHECK(w.save());
        w.open(w.path);
        CHECK(w.track().clips.size() == 1);
        return 0;
    }
    static int bassY() { return Arrangement::ruler + 2 * Arrangement::row + 24; }
};
} // namespace fw
int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("SDL_AUDIODRIVER", "dummy");
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Fretwork");
    QCoreApplication::setApplicationName("test");
    fw::style();
    return fw::WindowTest::run();
}
