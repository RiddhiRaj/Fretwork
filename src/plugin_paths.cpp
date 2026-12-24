#include "plugin_paths.h"
#include "core.h"
#include <QCoreApplication>
#include <QDirIterator>
#include <QFile>
#include <QSet>
#include <QStandardPaths>
#include <QSysInfo>
namespace fw {
namespace {
QString moduleDir() {
    return QSysInfo::currentCpuArchitecture() + "-linux";
}
bool named(const QString& path, const char* suffix) {
    return path.endsWith(suffix, Qt::CaseInsensitive);
}
QByteArray header(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.read(4) : QByteArray();
}
// Preserve wrapper paths. Several yabridge instances can point to one library.
QString linuxModule(const QString& path) {
    if (QFileInfo(path).isDir() && named(path, ".vst3")) {
        auto name = QFileInfo(path).completeBaseName();
        QDir bin(path + "/Contents/" + moduleDir());
        auto list = bin.entryList({"*.so"}, QDir::Files);
        if (list.contains(name + ".so"))
            return bin.absoluteFilePath(name + ".so");
        if (list.size() == 1)
            return bin.absoluteFilePath(list.first());
        return {};
    }
    return path;
}
bool inside(const QString& path, const QString& root) {
    return QDir::cleanPath(path).startsWith(root + '/');
}
} // namespace
QString pluginHome() {
    auto root = qEnvironmentVariable("FRETWORK_PLUGIN_HOME");
    if (!root.isEmpty() && QDir::isAbsolutePath(root))
        return QDir::cleanPath(root);
    QDir bin(QCoreApplication::applicationDirPath());
    if (bin.exists("CMakeCache.txt") && bin.exists("../tools/fetch-vst-pack"))
        return QDir::cleanPath(bin.absoluteFilePath("../.fretwork-local/plugins"));
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/fretwork/plugins";
}
QStringList windowsRoots() {
    QStringList paths;
    for (const auto& home : {pluginHome() + "/bridge", QDir::homePath()})
        for (auto format : {"vst3", "vst", "clap"})
            paths << home + "/." + format + "/yabridge";
    return paths;
}
bool windowsWrapper(const QString& file) {
    return file.contains("/yabridge/") || file.contains("/yabridge-win/");
}
bool windowsBinary(const QString& file) {
    if (named(file, ".dll"))
        return true;
    if (named(file, ".vst3") && QFileInfo(file).isDir())
        return linuxModule(file).isEmpty() && (QDir(file + "/Contents/x86_64-win").exists() ||
                                               QDir(file + "/Contents/x86-win").exists());
    return (named(file, ".vst3") || named(file, ".clap")) && header(file).startsWith("MZ");
}
QStringList discoverPlugins(const QStringList& paths) {
    QSet<QString> found;
    for (const auto& dir : paths) {
        if (dir.isEmpty())
            continue;
        QDirIterator it(dir, {"*.so", "*.clap", "*.vst3"},
                        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const auto path = it.next();
            if (it.fileInfo().isDir() && !named(path, ".vst3"))
                continue;
            auto resolved = linuxModule(path);
            if (resolved.isEmpty() || found.contains(resolved))
                continue;
            // A VST3 bundle may also contain Windows targets, helper libraries
            // and resource files. Only probe the main module for this CPU.
            int bundle = resolved.lastIndexOf(".vst3/Contents/", -1, Qt::CaseInsensitive);
            if (bundle >= 0 && linuxModule(resolved.left(bundle + 5)) != resolved)
                continue;
            if (QFileInfo(resolved).isFile() && header(resolved) == QByteArray::fromHex("7f454c46"))
                found.insert(resolved);
        }
    }
    auto result = found.values();
    result.sort(Qt::CaseInsensitive);
    return result;
}
QString pluginBinary(const QString& file) {
    auto path = QFileInfo(file).absoluteFilePath();
    if (!windowsBinary(path)) {
        auto module = linuxModule(path);
        if (module.isEmpty())
            fail("No Linux VST3 module for this CPU in " + file);
        return module;
    }
    // Match the actual source of the wrapper, never an unrelated plug-in
    // with the same name in another Wine prefix.
    const auto wanted = QFileInfo(path).canonicalFilePath();
    if (wanted.isEmpty())
        fail("Windows plug-in is missing: " + file);
    for (const auto& root : windowsRoots()) {
        QDirIterator it(root, {"*.dll", "*.vst3", "*.clap-win"},
                        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            auto link = it.next();
            auto target = it.fileInfo().canonicalFilePath();
            if (!it.fileInfo().isSymLink() || target.isEmpty() ||
                (target != wanted && !(named(wanted, ".vst3") && inside(target, wanted))))
                continue;
            QString wrapper;
            if (named(link, ".dll"))
                wrapper = link.chopped(4) + ".so";
            else if (named(link, ".vst3")) {
                int bundle = link.indexOf(".vst3/Contents/", 0, Qt::CaseInsensitive);
                wrapper = linuxModule(bundle < 0 ? link : link.left(bundle + 5));
            } else if (named(link, ".clap-win"))
                wrapper = link.chopped(4);
            if (!wrapper.isEmpty() && header(wrapper) == QByteArray::fromHex("7f454c46"))
                return wrapper;
        }
    }
    fail("Windows plug-in needs a Linux wrapper. Use Windows plug-ins → Add folder and sync, then "
         "select the Windows entry.");
}
void preparePluginEnvironment(const QString& path) {
    const auto home = pluginHome() + "/bridge";
    if (!inside(path, home) || !windowsWrapper(path))
        return;
    const auto share = home + "/.local/share";
    auto dir = share + "/yabridge";
    if (QFileInfo(dir + "/yabridgectl").isExecutable()) {
        qputenv("XDG_DATA_HOME", QFile::encodeName(share));
        qputenv("PATH", QFile::encodeName(dir) + ":" + qgetenv("PATH"));
    }
    // yabridge infers the prefix from the original Windows module.
    qunsetenv("WINEPREFIX");
}
} // namespace fw
