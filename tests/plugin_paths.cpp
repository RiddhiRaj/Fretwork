#include "plugin_paths.h"
#include "core.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <iostream>
using namespace fw;
#define CHECK(x)                                                                                       \
    do {                                                                                               \
        if (!(x))                                                                                      \
            fail(QString("Plug-in path test %1   ").arg(__LINE__) + #x);                               \
    } while (false)
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        CHECK(argc == 4);
        QTemporaryDir dir;
        CHECK(dir.isValid());
        auto home = dir.filePath("Audio plug-ins");
        qputenv("FRETWORK_PLUGIN_HOME", home.toUtf8());
        qputenv("HOME", dir.path().toUtf8());
        CHECK(pluginHome() == home);
        auto linux = app.arguments()[1];
        auto legacy = app.arguments()[2];
        auto binary = app.arguments()[3];
        // Mimic the two yabridge layouts without requiring Wine or a GUI.
        auto roots = windowsRoots();
        auto bundle = roots.at(0) + "/Vendor/Pad.vst3";
        auto lib = bundle + "/Contents/x86_64-linux/Pad.so";
        auto win = bundle + "/Contents/x86_64-win/Pad.vst3";
        auto raw = home + "/wine/drive_c/Program Files/Common Files/VST3/Pad.vst3";
        auto dll = home + "/wine/drive_c/Program Files/VstPlugins/Pad.dll";
        auto other = home + "/unrelated/Pad.dll";
        auto v2 = roots.at(1) + "/Pad.so";
        for (auto name : {lib, win, raw, dll, other, v2})
            CHECK(QDir().mkpath(QFileInfo(name).absolutePath()));
        for (auto name : {raw, dll, other})
            writeBytes(name, "MZ test placeholder");
        CHECK(QFile::link(linux, lib));
        CHECK(QFile::link(linux, QFileInfo(lib).absolutePath() + "/helper.so"));
        CHECK(QFile::link(raw, win));
        CHECK(QFile::link(legacy, v2));
        CHECK(QFile::link(dll, roots.at(1) + "/Pad.dll"));
        auto files = discoverPlugins(roots);
        CHECK(files.size() == 2 && files.contains(lib) && files.contains(v2));
        CHECK(windowsBinary(raw) && !windowsBinary(bundle));
        CHECK(pluginBinary(bundle) == lib && pluginBinary(raw) == lib);
        CHECK(pluginBinary(dll) == v2);
        bool refused = false;
        try {
            pluginBinary(other);
        } catch (const std::exception&) {
            refused = true;
        }
        CHECK(refused && windowsWrapper(lib) && !windowsWrapper(linux));
        auto check = [&](QString command, QString source, bool success) {
            QProcess test;
            test.start(binary, {command, source});
            CHECK(test.waitForFinished(10000) && test.exitStatus() == QProcess::NormalExit);
            auto output = test.readAllStandardOutput() + test.readAllStandardError();
            if ((test.exitCode() == 0) != success)
                fail(QString::fromLocal8Bit(output));
            return output;
        };
        CHECK(check("--check-vst", raw, true).contains("Windows VST3"));
        CHECK(check("--check-vst", bundle, true).contains("DSP OK"));
        CHECK(check("--probe", other, false).contains("needs a Linux wrapper"));
#ifdef FW_LEGACY_VST
        CHECK(check("--probe", dll, true).contains("VST2"));
#endif
        qunsetenv("DISPLAY");
        CHECK(check("--check-vst-gui", raw, false).contains("Editor did not open"));
        auto descriptor = scanFile(raw).at(0);
        CHECK(descriptor.path == lib && descriptor.format == "VST3");
        Project p;
        p.tracks[0].rack.push_back(load(descriptor));
        auto project = dir.filePath("test.fret");
        writeProject(p, project);
        QStringList warnings;
        auto safe = readProject(project, false, warnings);
        CHECK(!safe.tracks[0].rack[0].unit && safe.tracks[0].rack[0].desc.path == lib);
        auto trusted = readProject(project, true, warnings);
        CHECK(trusted.tracks[0].rack[0].unit && trusted.tracks[0].rack[0].desc.path == lib);
        std::cout << "Passed Linux bundles, Windows wrapper selection, diagnostics, saved paths and "
                     "safe mode\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
