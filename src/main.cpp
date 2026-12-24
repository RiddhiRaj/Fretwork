#include "crepe.h"
#include "plugin_paths.h"
#include "vocal.h"
#include "window.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QThread>
#include <iostream>

namespace {
int checkPlugin(const QString& file, bool gui) {
    using namespace fw;
    auto path = pluginBinary(file);
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(), {"--probe", path});
    if (!child.waitForFinished(windowsWrapper(path) ? 45000 : 10000)) {
        child.kill();
        child.waitForFinished(500);
        fail("Probe timed out or could not start");
    }
    auto out = child.readAllStandardOutput();
    int index = out.lastIndexOf("FRETWORK:");
    if (child.exitStatus() != QProcess::NormalExit || child.exitCode() || index < 0)
        fail("Probe failed. " + QString::fromLocal8Bit(child.readAllStandardError().right(1000)));
    auto items = QJsonDocument::fromJson(out.mid(index + 9).split('\n').first()).array();
    if (items.empty())
        fail("No supported plug-in found in " + path);
    int failures = 0;
    for (const auto item : items) {
        auto row = item.toArray();
        if (row.size() != 4 || row[1].toString() != path)
            fail("Invalid probe response");
        Descriptor d{row[0].toString(), path, row[2].toString(), row[3].toString()};
        std::cout << (windowsWrapper(path) ? "Windows " : "Linux ") << d.format.toStdString() << "  "
                  << d.name.toStdString() << std::endl;
        try {
            auto slot = load(d);
            auto& plugin = *slot.unit;
            Frame pos = 0;
            auto process = [&] {
                // Nonmusical calibration impulse in memory. No device or project is opened.
                float l[128]{}, r[128]{};
                if (!pos && !plugin.instrument)
                    l[0] = r[0] = .01f;
                Keys keys;
                plugin.process(l, r, 128, slot.values, {pos, 120, true, keys});
                pos += 128;
                if (plugin.failed)
                    fail("Worker stopped during processing");
                for (int k = 0; k < 128; ++k)
                    if (!std::isfinite(l[k]) || !std::isfinite(r[k]))
                        fail("Non-finite output");
            };
            for (int n = 0; n < 32; ++n)
                process();
            std::cout << "  DSP OK  " << slot.values.size() << " parameters  " << plugin.latency
                      << " frames of latency" << std::endl;
            bool editor = plugin.supportsEditor();
            if (plugin.failed)
                fail("Worker stopped while checking editor support");
            if (!editor) {
                std::cout << "  No compatible editor reported. Use generic controls." << std::endl;
                continue;
            }
            std::cout << "  X11 editor interface available" << std::endl;
            if (gui) {
                for (int round = 0; round < 2; ++round) {
                    if (!plugin.showEditor(slot.values))
                        fail("Editor did not open. Check the plug-in and X11 display.");
                    QElapsedTimer elapsed;
                    elapsed.start();
                    EditorStatus status;
                    do {
                        QThread::msleep(100);
                        process();
                        plugin.collectEdits(slot.values);
                        if (elapsed.elapsed() >= 650)
                            status = plugin.editorStatus();
                    } while (!status.painted && elapsed.elapsed() < 4200);
                    plugin.closeEditor();
                    process();
                    if (!status.width)
                        fail("No visible embedded editor detected");
                    if (!status.painted)
                        fail("Editor content could not be confirmed. Inspect it manually.");
                    std::cout << (round ? "  Editor reopened" : "  Editor opened") << "  "
                              << status.width << " x " << status.height << "  painted" << std::endl;
                }
            }
        } catch (const std::exception& e) {
            std::cerr << "  CHECK FAILED  " << e.what() << std::endl;
            ++failures;
        }
    }
    return failures ? 1 : 0;
}
int checkPitch() {
    using namespace fw;
    Sample tone;
    tone.audio.resize(rate / 2);
    for (int i = 0; i < int(tone.audio.size()); ++i) {
        double phase = 2. * pi * 220 * i / rate;
        float s = float(.24 * std::sin(phase) + .1 * std::sin(2 * phase));
        tone.audio[i] = {s, s};
    }
    for (auto model : {PitchModel::Tiny, PitchModel::Full}) {
        if (model == PitchModel::Full && !fullPitchInstalled()) {
            std::cout << "CREPE Full is optional. Install it with tools/install-crepe-full.\n";
            continue;
        }
        VocalJob job;
        auto edit = detectVoice(tone, 0, tone.audio.size(), job, model);
        if (edit.notes.empty() || std::abs(edit.notes.front().center - 57) > .2)
            fail("Pitch check failed on the 220 Hz test tone");
        double hz = 440 * std::exp2((edit.notes.front().center - 69) / 12.);
        std::cout << (model == PitchModel::Full ? "CREPE Full" : "CREPE Tiny")
                  << (job.device == PitchDevice::GPU ? " on GPU" : " on CPU") << " measured " << hz
                  << " Hz" << std::endl;
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    using namespace fw;
    QCoreApplication::setOrganizationName("Fretwork");
    QCoreApplication::setApplicationName("Fretwork");
    QCoreApplication::setApplicationVersion(FRETWORK_VERSION);
    try {
        const QString cmd = argc > 1 ? QString::fromLocal8Bit(argv[1]) : "";
        if (cmd == "--version" && argc == 2) {
            std::cout << "Fretwork " << FRETWORK_VERSION << '\n';
            return 0;
        }
        if (cmd == "--check-pitch" && argc == 2) {
            QCoreApplication app(argc, argv);
            return checkPitch();
        }
        if ((cmd == "--check-vst" || cmd == "--check-vst-gui") && argc == 3) {
            QCoreApplication app(argc, argv);
            return checkPlugin(app.arguments()[2], cmd == "--check-vst-gui");
        }
        if (cmd == "--devices") {
            QCoreApplication app(argc, argv);
            Engine engine;
            Device device(engine);
            for (const auto& driver : device.drivers()) {
                if (driver.isEmpty() || driver == "jack")
                    continue;
                std::cout << driver.toStdString() << "\n";
                try {
                    device.select(driver);
                    for (bool input : {true, false}) {
                        std::cout << (input ? "  Capture" : "  Playback") << "\n";
                        auto devices = device.names(input);
                        if (devices.empty())
                            std::cout << "    No named devices\n";
                        for (auto& name : devices)
                            std::cout << "    " << name.toStdString() << "\n";
                    }
                } catch (const std::exception& e) {
                    std::cout << "  " << e.what() << "\n";
                }
            }
            std::cout << "JACK ports can be routed by the running graph manager.\n";
            return 0;
        }
        if (cmd == "--probe" && argc == 3) {
            QCoreApplication app(argc, argv);
            auto path = app.arguments()[2];
            if (path != "@lv2") {
                path = pluginBinary(path);
                preparePluginEnvironment(path);
            }
            auto result = path == "@lv2" ? scanLV2() : scanFile(path);
            QJsonArray rows;
            for (auto& d : result)
                rows.append(QJsonArray{d.format, d.path, d.id, d.name});
            std::cout << "FRETWORK:" << QJsonDocument(rows).toJson(QJsonDocument::Compact).constData()
                      << std::endl;
            return 0;
        }
        if ((cmd == "--render" && argc == 4) || (cmd == "--render-demo" && argc == 3)) {
            QCoreApplication app(argc, argv);
            QStringList warnings;
            auto p = cmd == "--render-demo" ? demo() : readProject(app.arguments()[2], false, warnings);
            if (!warnings.empty())
                fail("Offline CLI refuses external plug-ins. Use the desktop exporter for trusted "
                     "projects.");
            QString file = app.arguments().last();
            if (QFileInfo::exists(file))
                fail("Output already exists");
            bounce(p, file, 0, p.end());
            return 0;
        }
        if (cmd.startsWith("-") && cmd != "--blank") {
            std::cerr << "Usage: fretwork [--blank | --devices | --version | session.fret]\n"
                      << "       fretwork --render session.fret new.wav\n"
                      << "       fretwork --check-pitch\n"
                      << "       fretwork --check-vst FILE | --check-vst-gui FILE\n"
                      << "       fretwork --render-demo new.flac\n";
            return cmd == "--help" ? 0 : 2;
        }
        QApplication app(argc, argv);
        fw::style();
        Window window(cmd.isEmpty(), cmd == "--blank" ? QString() : cmd);
        window.show();
        return app.exec();
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
