#pragma once
#include <QStringList>
namespace fw {
QString pluginHome();
QStringList windowsRoots();
bool windowsWrapper(const QString& file);
bool windowsBinary(const QString& file);
QString pluginBinary(const QString& file);
QStringList discoverPlugins(const QStringList& paths);
// Called only in the short-lived probe or the isolated plug-in worker.
void preparePluginEnvironment(const QString& path);
} // namespace fw
