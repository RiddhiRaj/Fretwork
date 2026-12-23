#include "window.h"
#include <QTest>
#include <QtWidgets>

#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Automation UI test line %1  ").arg(__LINE__) + #x);                          \
    } while (false)

namespace fw {
struct WindowTest {
    static void drag(QWidget& canvas, QPoint a, QPoint b, Qt::KeyboardModifiers mods = {}) {
        QTest::mousePress(&canvas, Qt::LeftButton, mods, a);
        QMouseEvent move(QEvent::MouseMove, b, Qt::NoButton, Qt::LeftButton, mods);
        QApplication::sendEvent(&canvas, &move);
        QTest::mouseRelease(&canvas, Qt::LeftButton, mods, b);
    }
    static void run() {
        QTemporaryDir tmp;
        CHECK(tmp.isValid());
        qputenv("FRETWORK_SESSIONS", tmp.path().toUtf8());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, tmp.path());
        QSettings().setValue("driver", "dummy");
        Window w;
        w.resize(1380, 910);
        w.show();
        w.activateWindow();
        QTest::qWait(90);
        auto& canvas = *w.view;
        auto click = [&](int x, int y, Qt::MouseButton button = Qt::LeftButton) {
            QTest::mouseClick(&canvas, button, {}, {x, y});
        };
        constexpr int top = Arrangement::ruler + Arrangement::row, left = Arrangement::sidebar;
        constexpr int row = Arrangement::laneHeight;
        auto x = [&](int beat) { return left + qRound(beat * canvas.scale); };
        auto key = [&](int k) { QTest::keyClick(&w, Qt::Key(k)); };
        auto menuChoice = [&](int px, int py, QString label) {
            bool matched = false;
            QTimer guard;
            guard.setSingleShot(true);
            QObject::connect(&guard, &QTimer::timeout, &w, [&] {
                auto menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
                if (!menu)
                    return;
                for (auto* item : menu->actions()) {
                    if (item->text() != label)
                        continue;
                    matched = true;
                    item->trigger();
                    break;
                }
                menu->close();
            });
            guard.start(35);
            click(px, py);
            CHECK(matched);
        };
        key(Qt::Key_A);
        CHECK(canvas.showingAutomation(0) && w.automationButton->isChecked() && !w.dirty);
        click(x(4), top + 55);
        CHECK(w.dirty && w.track().volume.points.size() == 2);
        CHECK(w.track().volume.points.at(0).frame == 0 && w.track().volume.points.at(0).value == 0);
        CHECK(w.track().volume.points.at(1).frame == 4 * w.p.beat());
        int depth = w.undo.size();
        drag(canvas, {x(4), top + 55}, {x(6), top + 75});
        CHECK(w.track().volume.points.at(1).frame == 6 * w.p.beat());
        CHECK(int(w.undo.size()) == depth + 1);
        drag(canvas, {x(6), top + 75}, {x(8), top + 40}, Qt::ShiftModifier);
        CHECK(w.track().volume.points.at(1).frame == 6 * w.p.beat());
        click(x(6), top + 40, Qt::RightButton);
        CHECK(w.track().volume.points.size() == 1);
        w.history(false);
        CHECK(w.track().volume.points.size() == 2);
        click(40, top + 82);
        CHECK(!w.track().volume.enabled);
        click(40, top + 82);
        CHECK(w.track().volume.enabled);
        QTimer::singleShot(35, &w, [] {
            if (auto box = qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
                box->setDoubleValue(-6.75);
                box->accept();
            }
        });
        QTest::mouseDClick(&canvas, Qt::LeftButton, {}, {x(6), top + 40});
        CHECK(w.track().volume.points.at(1).value == -6.75f);
        menuChoice(111, top + 76, "Smooth");
        CHECK(w.track().volume.shape == Automation::Smooth);
        menuChoice(187, top + 76, "Pan");
        click(x(6), top + row + 11);
        CHECK(w.track().balance.points.size() == 2 && w.track().balance.points.back().value == 1);
        QWidget* drive = nullptr;
        for (auto* widget : w.contents->findChildren<QWidget*>())
            if (widget->toolTip().startsWith("Drive "))
                drive = widget;
        CHECK(drive);
        depth = int(w.undo.size());
        QContextMenuEvent menu(QContextMenuEvent::Mouse, {12, 12}, drive->mapToGlobal({12, 12}));
        QApplication::sendEvent(drive, &menu);
        CHECK(int(w.undo.size()) == depth + 1);
        CHECK(w.track().rack[0].automation.size() == 1 &&
              w.track().rack[0].automation[0].name == "Drive");
        click(x(3), top + 2 * row + 70);
        CHECK(w.track().rack[0].automation.size() == 1);
        CHECK(w.track().rack[0].automation[0].curve.points.size() == 2);
        click(211, top + 2 * row + 18);
        CHECK(w.track().rack[0].automation.empty());
        w.history(false);
        CHECK(w.track().rack[0].automation.size() == 1);
        // A clip below the expanded rows must still receive the intended click.
        click(x(1), top + 3 * row + 25);
        CHECK(w.sel.track == 1 && w.clip() && w.clip()->sample);
        w.replace(automationDemo(), {}, true);
        CHECK(!canvas.showingAutomation(0));
        w.activateWindow();
        QTest::qWait(50);
        key(Qt::Key_A);
        CHECK(canvas.showingAutomation(0));
        canvas.fit();
        w.seek(5 * w.p.beat());
        canvas.setFocus();
        QTest::qWait(80);
        auto gain = w.contents->findChild<QSlider*>("trackGain");
        auto pan = w.contents->findChild<QSlider*>("trackPan");
        CHECK(gain && pan && gain->value() == -20 && pan->value() == 37);
        CHECK(w.track().db == 0 && w.track().pan == 0 && w.undo.empty());
        CHECK(w.grab().save("automation.png"));
        auto shot = canvas.grab().toImage();
        auto pixel = [&](int x, int y) {
            return shot.pixelColor(QPoint(x, y) * shot.devicePixelRatioF());
        };
        CHECK(pixel(1, top + 20).rgb() == color(0).darker(132).rgb());
        CHECK(pixel(1, top + row + 20).rgb() == color(1).darker(132).rgb());
        CHECK(pixel(1, top + 2 * row + 20).rgb() == color(2).darker(132).rgb());
        CHECK(pixel(1, top + 3 * row + 20).rgb() == color(5).darker(132).rgb());
        CHECK(!w.dirty);
        click(40, top + 82);
        w.pulse();
        CHECK(gain->value() == 0);
        w.history(false);
        auto historySize = w.undo.size();
        w.automationButton->click();
        CHECK(!canvas.showingAutomation(0) && historySize == w.undo.size() &&
              w.track().volume.active());
        click(185, Arrangement::ruler + 14);
        CHECK(canvas.showingAutomation(0));
        key(Qt::Key_Space);
        CHECK(QTest::qWaitFor([&] { return w.engine.position > 5 * w.p.beat() + 1000; }, 1500));
        key(Qt::Key_Escape);
        CHECK(!w.engine.playing);
    }
};
} // namespace fw
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Fretwork");
    QCoreApplication::setApplicationName("automation-test");
    fw::style();
    try {
        fw::WindowTest::run();
    } catch (const std::exception& e) {
        qCritical() << e.what();
        return 1;
    }
}
