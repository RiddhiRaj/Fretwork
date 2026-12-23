#include "crepe.h"
#include "pitch_canvas.h"
#include "window.h"
#include <QTest>
#include <QtWidgets>

#define CHECK(expr)                                                                                    \
    do {                                                                                               \
        if (!(expr))                                                                                   \
            throw std::runtime_error(#expr);                                                           \
    } while (false)
namespace fw {
struct WindowTest {
    static QPushButton* button(QDialog& editor, QString name) {
        auto b = editor.findChild<QPushButton*>(name);
        CHECK(b);
        return b;
    }
    static void ready(QDialog& editor) {
        CHECK(QTest::qWaitFor([&] { return button(editor, "primary")->isEnabled(); }, 20000));
    }
    static void interact(Window& w, const std::function<void(QDialog&)>& steps) {
        std::exception_ptr failure;
        bool shown = false;
        QTimer::singleShot(0, &w, [&] {
            auto d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!d)
                return;
            shown = true;
            try {
                CHECK(d->objectName() == "vocalEditor");
                steps(*d);
            } catch (...) {
                failure = std::current_exception();
            }
            if (d->isVisible())
                d->reject();
        });
        w.editVocals();
        CHECK(shown);
        if (failure)
            std::rethrow_exception(failure);
    }
    static void drag(PitchCanvas& canvas, int index, int amount, Qt::KeyboardModifiers mods = {}) {
        QPoint p = canvas.bounds(index).center().toPoint();
        QPoint end = p - QPoint(0, qRound(amount * canvas.pitchHeight()));
        QTest::mousePress(&canvas, Qt::LeftButton, mods, p);
        QMouseEvent move(QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton, mods);
        QApplication::sendEvent(&canvas, &move);
        QTest::mouseRelease(&canvas, Qt::LeftButton, mods, end);
        CHECK(canvas.current == index);
    }
    static void run() {
        QTemporaryDir tmp;
        CHECK(tmp.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, tmp.path());
        qputenv("FRETWORK_SESSIONS", tmp.path().toUtf8());
        QSettings().setValue("driver", "dummy");
        Window w(false);
        w.show();
        w.replace(vocalDemo());
        w.select(0, 0);
        auto sample = w.clip()->sample;
        CHECK(w.device.active());
        w.engine.seek(3100);
        interact(w, [&](QDialog& editor) {
            ready(editor);
            auto canvas = dynamic_cast<PitchCanvas*>(editor.findChild<QWidget*>("pitchCanvas"));
            CHECK(canvas);
            CHECK(!w.clip()->vocal);
            button(editor, "previewPlay")->click();
            CHECK(QTest::qWaitFor([&] { return w.engine.position > 1000; }, 3000));
            button(editor, "original")->click();
            CHECK(w.engine.playing && button(editor, "original")->isChecked());
            button(editor, "original")->click();
            button(editor, "previewPlay")->click();
            CHECK(!w.engine.playing);
            drag(*canvas, 2, 2);
            CHECK(!button(editor, "primary")->isEnabled());
            ready(editor);
            button(editor, "loopNote")->click();
            CHECK(w.engine.position > rate && w.engine.position < rate * 2);
            button(editor, "loopNote")->click();
            auto at = canvas->bounds(2).center().y();
            button(editor, "vocalUndo")->click();
            CHECK(canvas->bounds(2).center().y() > at + canvas->pitchHeight());
            button(editor, "vocalRedo")->click();
            CHECK(std::abs(canvas->bounds(2).center().y() - at) < 1);
            auto style = editor.findChild<QComboBox*>("pitchStyle");
            auto scale = editor.findChild<QComboBox*>("pitchScale");
            CHECK(style && scale);
            style->activated(1);
            scale->activated(1);
            CHECK(editor.findChild<QSlider*>("Formants")->value() == -85);
            QTest::mouseClick(canvas, Qt::LeftButton, {}, canvas->bounds(2).center().toPoint());
            CHECK(button(editor, "splitNote")->isEnabled());
            button(editor, "splitNote")->click();
            CHECK(button(editor, "mergeNote")->isEnabled());
            button(editor, "mergeNote")->click();
            CHECK(!button(editor, "mergeNote")->isEnabled());
            button(editor, "bypassNote")->click();
            CHECK(button(editor, "bypassNote")->isChecked());
            button(editor, "bypassNote")->click();
            drag(*canvas, 5, -1);
            ready(editor);
            CHECK(editor.grab().save("vocal-editor.png"));
            button(editor, "primary")->click();
        });
        CHECK(!w.engine.playing && w.engine.position == 3100);
        CHECK(w.dirty && w.clip()->sample == sample && w.clip()->vocal);
        auto layer = w.clip()->vocal;
        CHECK(layer->edit.notes.size() == 8);
        CHECK(layer->edit.notes[2].manual == 64 && layer->edit.notes[5].manual == 63);
        CHECK(layer->edit.scale == Scale::Major && layer->edit.formant == -85);
        w.history(false);
        CHECK(!w.track().clips[0].vocal);
        w.history(true);
        CHECK(w.track().clips[0].vocal == layer);
        interact(w, [&](QDialog& editor) {
            CHECK(button(editor, "primary")->isEnabled());
            auto canvas = dynamic_cast<PitchCanvas*>(editor.findChild<QWidget*>("pitchCanvas"));
            auto initial = canvas->bounds(1).center().y();
            drag(*canvas, 1, 1, Qt::ShiftModifier);
            ready(editor);
            auto moved = (initial - canvas->bounds(1).center().y()) / canvas->pitchHeight();
            CHECK(moved > .22 && moved < .28);
            QTest::mouseDClick(canvas, Qt::LeftButton, {}, canvas->bounds(1).center().toPoint());
            CHECK(std::abs(canvas->bounds(1).center().y() - initial) < .1);
            button(editor, "cancelTuning")->click();
        });
        CHECK(w.clip()->vocal == layer);
        interact(w, [](QDialog& editor) { button(editor, "removeTuning")->click(); });
        CHECK(!w.clip()->vocal && w.clip()->sample == sample);
        auto silent = std::make_shared<Sample>();
        silent->audio.resize(rate);
        silent->index();
        w.clip()->sample = silent;
        w.clip()->length = rate;
        interact(w, [](QDialog& editor) {
            auto msg = editor.findChild<QLabel*>("analysisProgress");
            CHECK(msg && QTest::qWaitFor([&] { return msg->text().contains("No sustained"); }, 5000));
            CHECK(!button(editor, "primary")->isEnabled());
        });
        w.replace(vocalDemo());
        interact(w, [](QDialog& editor) { editor.reject(); });
        CHECK(!w.dirty && !w.clip()->vocal);
        // A short clip keeps the optional CPU test small, even without CUDA.
        w.clip()->length = rate;
        interact(w, [&](QDialog& editor) {
            ready(editor);
            auto detector = editor.findChild<QComboBox*>("pitchDetector");
            auto canvas = dynamic_cast<PitchCanvas*>(editor.findChild<QWidget*>("pitchCanvas"));
            CHECK(detector && canvas && detector->currentIndex() == 0);
            drag(*canvas, 0, 1);
            ready(editor);
            detector->activated(1);
            if (!fullPitchInstalled()) {
                CHECK(detector->currentIndex() == 0 && button(editor, "primary")->isEnabled());
                CHECK(editor.findChild<QLabel*>("vocalStatus")->text().contains("install-crepe-full"));
                return;
            }
            CHECK(!button(editor, "primary")->isEnabled());
            button(editor, "cancelScan")->click();
            ready(editor);
            CHECK(detector->currentIndex() == 0);
            detector->activated(1);
            ready(editor);
            CHECK(detector->currentIndex() == 1);
            CHECK(detector->currentText().contains("CPU") || detector->currentText().contains("GPU"));
            button(editor, "vocalUndo")->click();
            CHECK(detector->currentIndex() == 0);
            button(editor, "vocalRedo")->click();
            ready(editor);
            CHECK(detector->currentIndex() == 1);
            button(editor, "primary")->click();
        });
        if (fullPitchInstalled()) {
            CHECK(w.clip()->vocal && w.clip()->vocal->edit.model == PitchModel::Full);
            CHECK(w.clip()->vocal->edit.notes.front().manual == 58);
        }
        // Simulate a worker that fails before initialization. The saved preference
        // must never prevent a new take from opening in the built-in detector.
        QTemporaryDir broken;
        CHECK(broken.isValid());
        CHECK(QFile::link("/bin/false", broken.filePath("fretwork-crepe-full")));
        QFile weights(broken.filePath("crepe-full.f32"));
        CHECK(weights.open(QIODevice::WriteOnly) && weights.resize(88977312));
        weights.close();
        qputenv("FRETWORK_PITCH_DIR", broken.path().toUtf8());
        QSettings().setValue("useFullPitch", true);
        w.replace(vocalDemo());
        w.select(0, 0);
        w.clip()->length = rate;
        interact(w, [](QDialog& editor) {
            ready(editor);
            CHECK(editor.findChild<QComboBox*>("pitchDetector")->currentIndex() == 0);
        });
        CHECK(!w.dirty && !w.clip()->vocal);
    }
};
} // namespace fw
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("Fretwork");
    QCoreApplication::setApplicationName("vocal-test");
    fw::style();
    try {
        fw::WindowTest::run();
    } catch (const std::exception& ex) {
        qCritical() << "Failed:" << ex.what();
        return 1;
    }
}
