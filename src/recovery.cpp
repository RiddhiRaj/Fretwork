#include "recovery.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QUuid>
namespace fw {
QString Recovery::root() {
    return sessionsDir() + "/Recovery";
}
QString Recovery::finish() {
    if (!job.valid())
        return {};
    auto error = job.get();
    // Once a replacement checkpoint exists a second crash must not leave
    // the older session queued for yet another automatic restore.
    if (error.isEmpty())
        resolve();
    return error;
}
bool Recovery::owns(const QString& file) const {
    if (path.isEmpty() || QFileInfo(file).fileName() != "Autosave.fret")
        return false;
    return QFileInfo(file).dir() == QDir(path);
}
Recovery::~Recovery() {
    finish();
}
QString Recovery::latest() {
    QDateTime best;
    for (auto& entry :
         QDir(root()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        auto dir = entry.absoluteFilePath();
        QFileInfo file(dir + "/Autosave.fret");
        if (dir == path || !file.isFile() || file.isSymLink() || QFile::exists(dir + "/resolved") ||
            (best.isValid() && file.lastModified() <= best))
            continue;
        auto lock = std::make_unique<QLockFile>(dir + "/session.lock");
        lock->setStaleLockTime(0);
        if (!lock->tryLock())
            continue;
        claim = std::move(lock);
        best = file.lastModified();
        restored = dir;
    }
    return restored.isEmpty() ? QString() : restored + "/Autosave.fret";
}
QString Recovery::checkpoint(const Project& p) {
    if (job.valid() && job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return {};
    auto error = finish();
    if (!error.isEmpty())
        pending = true;
    if (!pending)
        return error;
    if (path.isEmpty()) {
        auto dir = root() + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (!QDir().mkpath(dir))
            return "Cannot create recovery directory";
        live = std::make_unique<QLockFile>(dir + "/session.lock");
        live->setStaleLockTime(0);
        if (!live->tryLock())
            return "Cannot lock recovery directory";
        path = dir;
    }
    Project snapshot = p;
    // Use the last explicitly captured state and current generic parameters.
    // The background writer never touches a running processor.
    for (auto& t : snapshot.tracks)
        for (auto& s : t.rack)
            s.unit.reset();
    job = std::async(std::launch::async, [file = path + "/Autosave.fret", previous = restored,
                                          snapshot = std::move(snapshot)] {
        try {
            writeProject(snapshot, file);
            if (!previous.isEmpty()) {
                QFile resolved(previous + "/resolved");
                resolved.open(QIODevice::WriteOnly | QIODevice::NewOnly);
            }
            return QString{};
        } catch (const std::exception& e) {
            return QString::fromUtf8(e.what());
        }
    });
    pending = false;
    return error;
}
void Recovery::resolve() {
    if (!restored.isEmpty()) {
        QFile resolved(restored + "/resolved");
        resolved.open(QIODevice::WriteOnly | QIODevice::NewOnly);
        restored.clear();
        claim.reset();
    }
}
void Recovery::clear() {
    finish();
    pending = false;
    resolve();
    if (!path.isEmpty()) {
        auto dir = path;
        path.clear();
        if (QFileInfo(dir).isSymLink()) {
            live.reset();
            return;
        }
        QFile::remove(dir + "/Autosave.fret");
        live.reset();
        // Leave unrelated files alone if a user saved into the recovery tree.
        QDir media(dir + "/Autosave.fret.media");
        if (QFileInfo(media.absolutePath()).isSymLink())
            return;
        for (auto& file : media.entryInfoList({"*.wav"}, QDir::Files | QDir::NoSymLinks))
            if (!QUuid(file.completeBaseName()).isNull())
                QFile::remove(file.absoluteFilePath());
        QDir().rmdir(media.absolutePath());
        QDir().rmdir(dir);
    }
}
} // namespace fw
