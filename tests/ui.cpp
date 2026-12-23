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
// An offscreen dialog still starts a nested event loop. Never leave it waiting
// for a click, and only accept the specific warning under test.
class DialogGuard final : public QObject {
  public:
    QString takePath;
    bool sawDropout = false;
    bool unexpected = false;

    bool eventFilter(QObject* target, QEvent* event) override {
        if (event->type() != QEvent::Show)
            return false;
        auto* dialog = qobject_cast<QDialog*>(target);
        if (!dialog || !dialog->isModal())
            return false;
        auto* box = qobject_cast<QMessageBox*>(dialog);
        if (box && box->button(QMessageBox::Ok) && !takePath.isEmpty() &&
            box->objectName() == "recordingDropout" && box->text().contains(takePath)) {
            sawDropout = true;
            QTimer::singleShot(0, box, [box] { box->button(QMessageBox::Ok)->click(); });
        } else {
            unexpected = true;
            qCritical().noquote() << "Unexpected dialog:" << dialog->windowTitle()
                                  << (box ? box->text() : dialog->metaObject()->className());
            QTimer::singleShot(0, dialog, &QDialog::reject);
        }
        return false;
    }
};

struct WindowTest {
    static int run() {
        DialogGuard dialogs;
        qApp->installEventFilter(&dialogs);
        QTemporaryDir dir;
        CHECK(dir.isValid());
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
        CHECK(QTest::qWaitFor([&] { return w.engine.position > 0; }, 3000));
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
        CHECK(w.device.driver() == "dummy");
        CHECK(w.device.captureActive());
        // SDL's dummy capture and playback threads run on independent clocks.
        // Exercise both an ordinary take and a guaranteed dropout notification.
        for (bool forceDropout : {false, true}) {
            w.recording();
            CHECK(w.take);
            CHECK(QTest::qWaitFor([&] { return !w.take || w.take->frames >= 8192; }, 3000));
            CHECK(w.take && !w.take->failed);
            const auto frames = w.take->frames.load();
            if (forceDropout)
                --w.startDrops; // Simulate one additional drop since recording began.
            dialogs.sawDropout = false;
            dialogs.takePath = w.take->path;
            w.stop();
            dialogs.takePath.clear();
            CHECK(!dialogs.unexpected);
            CHECK(!forceDropout || dialogs.sawDropout);
            CHECK(!w.take && w.clip() && w.clip()->sample);
            CHECK(w.clip()->length >= frames);
        }
        const auto lastLength = w.clip()->length;
        const auto projectFile = dir.filePath("test.fret");
        w.path = projectFile;
        CHECK(w.save());
        w.replace(Project());
        w.open(projectFile);
        CHECK(!dialogs.unexpected);
        CHECK(w.path == projectFile);
        CHECK(w.track().clips.size() == 2);
        CHECK(w.track().clips.back().length == lastLength);
        CHECK(w.track().clips.back().sample);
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
