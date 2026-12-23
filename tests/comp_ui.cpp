#include "take_canvas.h"
#include "window.h"
#include <QTest>
#include <QtWidgets>

#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Comp editor test line %1   ").arg(__LINE__) + #x);                           \
    } while (false)
namespace fw {
struct WindowTest {
    static QPushButton* button(QDialog& d, QString name) {
        auto b = d.findChild<QPushButton*>(name);
        CHECK(b);
        return b;
    }
    static void drag(QWidget& canvas, int x0, int x1, int y) {
        QTest::mousePress(&canvas, Qt::LeftButton, {}, {x0, y});
        QMouseEvent move(QEvent::MouseMove, QPoint(x1, y), Qt::NoButton, Qt::LeftButton, {});
        QApplication::sendEvent(&canvas, &move);
        QTest::mouseRelease(&canvas, Qt::LeftButton, {}, {x1, y});
    }
    static void inspect(Window& w, const std::function<void(QDialog&, TakeCanvas&)>& test) {
        bool seen = false;
        std::exception_ptr failure;
        QTimer guard;
        guard.setSingleShot(true);
        QObject::connect(&guard, &QTimer::timeout, &w, [&] {
            auto d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!d)
                return;
            seen = true;
            try {
                auto canvas = dynamic_cast<TakeCanvas*>(d->findChild<QWidget*>("takeCanvas"));
                CHECK(canvas);
                test(*d, *canvas);
            } catch (...) {
                failure = std::current_exception();
            }
            if (d->isVisible())
                d->reject();
        });
        w.activateWindow();
        CHECK(QTest::qWaitFor([&] { return w.isActiveWindow(); }, 1000));
        guard.start(35);
        QTest::keyClick(&w, Qt::Key_C);
        CHECK(seen);
        if (failure)
            std::rethrow_exception(failure);
    }
    static void run() {
        QTemporaryDir tmp;
        CHECK(tmp.isValid());
        qputenv("FRETWORK_SESSIONS", tmp.path().toUtf8());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, tmp.path());
        QSettings().setValue("driver", "dummy");
        Window w(false);
        w.resize(1250, 780);
        w.show();
        w.activateWindow();
        w.replace(compDemo());
        w.select(0, 0);
        w.engine.seek(1201);
        QTest::qWait(80);
        CHECK(w.device.active());
        auto before = w.clip()->sample;
        CHECK(before->takes->edit.lanes.size() == 4);
        inspect(w, [&](QDialog& d, TakeCanvas& canvas) {
            CHECK(!button(d, "primary")->isEnabled());
            CHECK(canvas.hasFocus());
            QTest::keyClick(&canvas, Qt::Key_Space);
            CHECK(w.engine.playing);
            QTest::keyClick(&canvas, Qt::Key_Space);
            CHECK(!w.engine.playing);
            auto bars = canvas.findChildren<QScrollBar*>();
            auto canPan = [&] {
                return std::any_of(bars.begin(), bars.end(), [](auto* bar) {
                    return bar->orientation() == Qt::Horizontal && bar->isVisible();
                });
            };
            CHECK(!canPan());
            button(d, "compIn")->click();
            CHECK(canPan());
            button(d, "compFit")->click();
            CHECK(!canPan());
            int sidebar = TakeCanvas::sidebar;
            auto x = [&](int beat) {
                return sidebar + qRound((canvas.width() - 10 - sidebar) * beat / 16.);
            };
            auto y = [](int row) { return TakeCanvas::top + row * TakeCanvas::row + 44; };
            QTest::mouseClick(&canvas, Qt::LeftButton, {}, {52, y(1) + 24});
            CHECK(canvas.listening == 1 && w.engine.playing);
            CHECK(QTest::qWaitFor([&] { return w.engine.position > 2000; }, 2500));
            button(d, "playComp")->click();
            CHECK(canvas.listening == -1);
            button(d, "compSolo")->click();
            CHECK(button(d, "compSolo")->isChecked());
            button(d, "compPlay")->click();
            CHECK(!w.engine.playing);
            d.findChild<QComboBox*>("compSnap")->setCurrentIndex(4);
            drag(canvas, x(6), x(4), y(1));
            CHECK(button(d, "primary")->isEnabled());
            button(d, "loopSwipe")->click();
            CHECK(w.engine.position == 4 * w.p.beat());
            CHECK(canvas.loopStart == 4 * w.p.beat() && canvas.loopEnd == 6 * w.p.beat());
            button(d, "loopSwipe")->click();
            button(d, "undoComp")->click();
            CHECK(!button(d, "primary")->isEnabled());
            button(d, "redoComp")->click();
            drag(canvas, x(12), x(11), TakeCanvas::ruler + 45);
            auto fade = d.findChild<QSpinBox*>("crossfade");
            fade->setValue(15);
            CHECK(w.clip()->sample == before);
            button(d, "compHome")->click();
            canvas.setFocus();
            QTest::qWait(50);
            auto shot = canvas.grab().toImage();
            auto pixel = [&](int x, int y) {
                return shot.pixelColor(QPoint(x, y) * shot.devicePixelRatioF());
            };
            CHECK(pixel(1, TakeCanvas::top + 20) == color(0));
            CHECK(pixel(sidebar + 30, TakeCanvas::ruler + 10) == color(0));
            CHECK(pixel(x(14), TakeCanvas::ruler + 10) == color(3));
            CHECK(d.grab().save("comp-editor.png"));
            button(d, "primary")->click();
        });
        CHECK(w.engine.position == 1201 && !w.engine.playing);
        auto edited = w.clip()->sample;
        CHECK(edited != before && w.dirty);
        auto& e = edited->takes->edit;
        CHECK(e.fadeMs == 15);
        CHECK(e.parts.size() == 7 && e.parts[2].lane == 1 && e.parts[2].begin == 4 * w.p.beat());
        CHECK(e.parts.back().begin == 11 * w.p.beat());
        CHECK(before->takes->edit.parts.size() == 5);
        w.history(false);
        CHECK(w.track().clips[0].sample == before);
        w.history(true);
        w.select(0, 0);
        CHECK(w.clip()->sample == edited);
        inspect(w, [](QDialog& d, TakeCanvas& canvas) {
            QTest::mouseClick(&canvas, Qt::LeftButton, {}, {120, TakeCanvas::top + 65});
            CHECK(button(d, "primary")->isEnabled());
            button(d, "cancelComp")->click();
        });
        CHECK(w.clip()->sample == edited);
        // Check import alignment without a file chooser or physical devices.
        auto wav = tmp.filePath("riff.wav");
        auto shortWav = tmp.filePath("ending.wav");
        bounce(w.p, wav, 0, rate);
        bounce(w.p, shortWav, 0, rate / 4);
        w.replace(Project());
        w.importTakes({wav, shortWav});
        CHECK(w.clip()->sample->takes->edit.lanes.size() == 2);
        CHECK(w.clip()->length == rate);
        inspect(w, [&](QDialog& d, TakeCanvas& canvas) {
            // A short alternate should replace only the audio it covers.
            QTest::mouseClick(&canvas, Qt::LeftButton, {},
                              {120, TakeCanvas::top + TakeCanvas::row + 65});
            button(d, "loopSwipe")->click();
            CHECK(canvas.loopStart == 0 && canvas.loopEnd == rate / 4);
            button(d, "primary")->click();
        });
        auto& parts = w.clip()->sample->takes->edit.parts;
        CHECK(parts.size() == 2 && parts.front().lane == 1 && parts.back().begin == rate / 4 &&
              parts.back().lane == 0);
        w.replace(Project());
        w.config.driver = "dummy";
        w.config.channels = 2;
        w.device.open(w.config);
        CHECK(w.device.captureActive());
        w.recordTakes();
        CHECK(!w.take);
        w.p.loop = true;
        w.p.left = 900;
        w.p.right = w.p.left + 7203;
        w.modified();
        QTimer closeWarning;
        QObject::connect(&closeWarning, &QTimer::timeout, &w, [] {
            if (auto dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                if (dialog->objectName() == "recordingDropout")
                    dialog->accept();
                else
                    dialog->reject();
            }
        });
        closeWarning.start(15);
        int previous = 0;
        for (int pass = 0; pass < 2; ++pass) {
            w.activateWindow();
            CHECK(QTest::qWaitFor([&] { return w.isActiveWindow(); }, 1000));
            QTest::keyClick(&w, Qt::Key_R, Qt::ShiftModifier);
            CHECK(w.take && w.take->cycle == 7203);
            CHECK(QTest::qWaitFor([&] { return w.take && w.take->frames >= 16000; }, 3000));
            w.stop();
            CHECK(!w.take && w.clip() && w.clip()->sample->takes);
            CHECK(w.track().clips.size() == 1 && w.clip()->length == 7203 && w.clip()->start == 900);
            auto& comp = w.clip()->sample->takes->edit;
            CHECK(int(comp.lanes.size()) >= previous + 3);
            previous = comp.lanes.size();
            CHECK(w.engine.position == 900);
        }
        w.history(false);
        CHECK(int(w.track().clips.front().sample->takes->edit.lanes.size()) < previous);
    }
};
} // namespace fw
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Fretwork");
    QCoreApplication::setApplicationName("comp-test");
    fw::style();
    try {
        fw::WindowTest::run();
    } catch (const std::exception& e) {
        qCritical() << e.what();
        return 1;
    }
}
