#include "crepe.h"
#include "vocal.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QProcess>
#include <cstring>

namespace fw {
namespace {
QString packDirectory() {
    // Paths come from the user or the application installation, never session media.
    const auto root = QCoreApplication::applicationDirPath();
    const auto overrideDir = qEnvironmentVariable("FRETWORK_PITCH_DIR");
    const QStringList candidates =
        overrideDir.isEmpty() ? QStringList{root + "/crepe-full", root + "/../libexec/fretwork"}
                              : QStringList{overrideDir};
    for (auto& path : candidates) {
        if (!QDir::isAbsolutePath(path))
            continue;
        auto worker = QFileInfo(path + "/fretwork-crepe-full");
        auto weights = QFileInfo(path + "/crepe-full.f32");
        if (worker.isFile() && worker.isExecutable() && weights.isFile() && weights.size() == 88977312)
            return QDir::cleanPath(path);
    }
    return {};
}

class Worker {
    QProcess process;
    VocalJob& job;

  public:
    explicit Worker(VocalJob& job) : job(job) {}
    ~Worker() {
        if (process.state() != QProcess::NotRunning) {
            process.kill();
            process.waitForFinished(1500);
        }
    }
    bool read(char* data, int size) {
        QElapsedTimer clock;
        clock.start();
        while (size > 0) {
            if (job.cancelled)
                return false;
            if (clock.elapsed() > 60000)
                fail("CREPE Full stopped responding");
            if (!process.bytesAvailable()) {
                if (process.state() == QProcess::NotRunning) {
                    auto reason = QString::fromLocal8Bit(process.readAllStandardError())
                                      .section('\n', 0, 0)
                                      .left(160);
                    fail("CREPE Full worker exited. " + reason);
                }
                // QProcess also pumps pending writes here. Keep cancellation responsive.
                process.waitForReadyRead(30);
                continue;
            }
            auto n = process.read(data, size);
            if (n <= 0)
                fail("Could not read CREPE Full output");
            data += n;
            size -= int(n);
        }
        return true;
    }
    bool start() {
        auto dir = packDirectory();
        if (dir.isEmpty())
            fail("CREPE Full is optional. Run tools/install-crepe-full to install it.");
        QString mode = qEnvironmentVariableIntValue("FRETWORK_PITCH_CPU") == 1 ? "cpu" : "auto";
        process.start(dir + "/fretwork-crepe-full", {dir + "/crepe-full.f32", mode});
        if (!process.waitForStarted(3000))
            fail("Could not start CREPE Full");
        QByteArray header(4, 0);
        if (!read(header.data(), header.size()))
            return false;
        if (header != "FW1C" && header != "FW1G")
            fail("Incompatible CREPE Full worker");
        job.device = header == "FW1G" ? PitchDevice::GPU : PitchDevice::CPU;
        return true;
    }
    void send(const QByteArray& data) {
        if (process.write(data) != data.size())
            fail("Could not send audio to CREPE Full");
    }
    void finish() {
        send(QByteArray(1, 0));
        process.closeWriteChannel();
        for (int i = 0; i < 50 && !job.cancelled && process.state() != QProcess::NotRunning; ++i)
            process.waitForFinished(20);
    }
};
} // namespace

bool fullPitchInstalled() {
    return !packDirectory().isEmpty();
}

void crepeFull(int count, VocalJob& job, const std::function<const float*(int)>& input,
               const std::function<void(int, const std::array<float, 360>&)>& output) {
    Worker worker(job);
    if (job.cancelled || !worker.start())
        return;
    // Bound both pipe traffic and accelerator memory, even for a long vocal take.
    constexpr int batch = 32, bytes = 1024 * sizeof(float);
    std::array<std::array<float, 360>, batch> scores;
    for (int i = 0; i < count && !job.cancelled; i += batch) {
        int n = std::min(batch, count - i);
        QByteArray buffer(1 + bytes * n, Qt::Uninitialized);
        buffer[0] = char(n);
        for (int k = 0; k < n; ++k)
            std::memcpy(buffer.data() + 1 + k * bytes, input(i + k), bytes);
        worker.send(buffer);
        if (!worker.read(reinterpret_cast<char*>(scores.data()), int(sizeof(scores[0])) * n))
            return;
        for (int k = 0; k < n; ++k) {
            for (float value : scores[k])
                if (!(value >= 0 && value <= 1))
                    fail("Invalid CREPE Full output");
            output(i + k, scores[k]);
        }
        job.progress = 90 * (i + n) / count;
    }
    if (!job.cancelled)
        worker.finish();
}
} // namespace fw
