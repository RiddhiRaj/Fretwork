#include "window.h"
#include <QTest>
#include <QtWidgets>
namespace fw {
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Mixer UI test line %1  ").arg(__LINE__) + #x);                               \
    } while (false)
struct WindowTest {
    static void run() {
        QTemporaryDir dir;
        CHECK(dir.isValid());
        qputenv("FRETWORK_SESSIONS", dir.path().toUtf8());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir.path());
        QSettings().setValue("driver", "dummy");
        Window w(false);
        w.resize(1380, 910);
        w.show();
        w.activateWindow();
        w.tabs->setCurrentIndex(2);
        w.addBus->click();
        CHECK(w.track().voice == Voice::Bus && w.track().clips.empty());
        w.addReturn->click();
        CHECK(w.track().voice == Voice::Return && w.track().rack.size() == 1);
        w.lowLatency->click();
        CHECK(w.p.lowLatency);
        w.history(false);
        CHECK(!w.p.lowLatency && !w.lowLatency->isChecked());
        w.select(0);
        auto edit = [&](auto fn) {
            std::exception_ptr failure;
            bool seen = false;
            QTimer::singleShot(25, [&] {
                auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                try {
                    CHECK(dialog && dialog->objectName() == "routingEditor");
                    seen = true;
                    fn(*dialog);
                } catch (...) {
                    failure = std::current_exception();
                    if (dialog)
                        dialog->reject();
                }
            });
            w.routingButton->click();
            if (failure)
                std::rethrow_exception(failure);
            CHECK(seen);
        };
        auto setRoutes = [](QDialog& d) {
            auto output = d.findChild<QComboBox*>("outputBus");
            auto enable = d.findChild<QCheckBox*>("send2");
            auto level = d.findChild<QDoubleSpinBox*>("level2");
            auto tap = d.findChild<QComboBox*>("tap2");
            CHECK(enable && output && level && tap);
            output->setCurrentIndex(output->findData(1));
            enable->click();
            level->setValue(-8.5);
            tap->setCurrentIndex(1);
        };
        auto undo = w.undo.size();
        edit([&](auto& d) {
            setRoutes(d);
            d.reject();
        });
        CHECK(w.track().output == -1 && w.track().sends.empty() && w.undo.size() == undo);
        edit([&](QDialog& d) {
            setRoutes(d);
            d.findChild<QPushButton*>("primary")->click();
        });
        CHECK(w.track().output == 1 && w.track().sends[0].pre && w.track().sends[0].db == -8.5f);
        CHECK(w.undo.size() == undo + 1);
        w.history(false);
        CHECK(w.track().output == -1 && w.track().sends.empty());
        w.history(true);
        CHECK(w.track().output == 1 && w.track().sends.size() == 1);
        w.replace(routingDemo(), {}, true);
        w.select(5);
        w.tabs->setCurrentIndex(2);
        w.split->setSizes({480, 272});
        w.view->fit();
        w.seek(w.p.bar() * 3);
        w.togglePlay();
        CHECK(QTest::qWaitFor([&] { return w.peaks[5] > .001f && w.peaks[6] > .0001f; }, 2500));
        QTest::qWait(75);
        CHECK(w.grab().save("routing-mixer.png"));
        w.stop(true);
        edit([](QDialog& d) {
            CHECK(d.grab().save("routing.png"));
            auto key = d.findChild<QComboBox*>("key0");
            auto button = d.findChild<QPushButton*>("primary");
            CHECK(key && key->currentData().toInt() == 3 && button);
            key->setCurrentIndex(key->findData(6));
            CHECK(!button->isEnabled());
            CHECK(d.findChild<QLabel*>("routeStatus")->text().contains("feedback"));
            key->setCurrentIndex(key->findData(0));
            CHECK(button->isEnabled());
            button->click();
        });
        CHECK(w.track().rack.front().sidechain == 0);
        w.history(false);
        CHECK(w.track().rack.front().sidechain == 3);
        w.togglePlay();
        CHECK(QTest::qWaitFor([&] { return w.engine.position > 300; }, 2000));
        w.stop();
    }
};
} // namespace fw
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Fretwork");
    QCoreApplication::setApplicationName("routing-test");
    fw::style();
    try {
        fw::WindowTest::run();
    } catch (const std::exception& e) {
        qCritical() << e.what();
        return 1;
    }
}
