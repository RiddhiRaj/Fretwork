#include "bridge.h"
#include "plugin_paths.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fw {
namespace {
struct Connection {
    BridgePage* page = nullptr;
    int memory = -1;
    int audio[4]{-1, -1, -1, -1}, control[4]{-1, -1, -1, -1};
    pid_t pid = -1;
    static void closeFd(int& fd) {
        if (fd >= 0)
            ::close(fd);
        fd = -1;
    }
    ~Connection() {
        if (pid > 0) {
            // Never wait indefinitely for a stuck plug-in or editor.
            if (::write(control[1], "Q", 1) < 0)
                closeFd(control[1]);
            closeFd(audio[1]);
            for (int i = 0; i < 25; ++i) {
                int status = 0;
                auto rc = ::waitpid(pid, &status, WNOHANG);
                if (rc == pid || (rc < 0 && errno == ECHILD)) {
                    pid = -1;
                    break;
                }
                ::usleep(1000);
            }
            if (pid > 0) {
                ::kill(pid, SIGKILL);
                while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
                }
            }
        }
        for (int* pair : {audio, control})
            for (int i = 0; i < 4; ++i)
                closeFd(pair[i]);
        if (page)
            ::munmap(page, sizeof(BridgePage));
        closeFd(memory);
    }
    void start(const Descriptor& d, const QByteArray& state) {
        QDir dir(QCoreApplication::applicationDirPath());
        QString path = dir.absoluteFilePath("fretwork-plugin-host");
        if (!QFileInfo(path).isExecutable() && dir.dirName() == "tests")
            path = dir.absoluteFilePath("../fretwork-plugin-host");
        if (!QFileInfo(path).isExecutable())
            fail("Install fretwork-plugin-host beside Fretwork.");
        // An exited worker reports EPIPE instead of terminating the host.
        static const auto previous = ::signal(SIGPIPE, SIG_IGN);
        (void)previous;
        memory = ::memfd_create("fretwork-insert", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        if (memory < 0 || ::ftruncate(memory, sizeof(BridgePage)) ||
            ::fcntl(memory, F_ADD_SEALS, F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL) < 0 ||
            ::pipe2(audio, O_CLOEXEC) || ::pipe2(audio + 2, O_CLOEXEC) || ::pipe2(control, O_CLOEXEC) ||
            ::pipe2(control + 2, O_CLOEXEC))
            fail("Cannot allocate plug-in communication buffers");
        auto ptr = ::mmap(nullptr, sizeof(BridgePage), PROT_READ | PROT_WRITE, MAP_SHARED, memory, 0);
        if (ptr == MAP_FAILED)
            fail("Cannot map plug-in buffers");
        page = new (ptr) BridgePage;
        QByteArray data;
        QDataStream output(&data, QIODevice::WriteOnly);
        output << d.format << d.path << d.id << d.name << state;
        page->put(data);
        auto exe = QFile::encodeName(path), a = QByteArray::number(audio[0]),
             c = QByteArray::number(control[0]), m = QByteArray::number(memory);
        auto ar = QByteArray::number(audio[3]), cr = QByteArray::number(control[3]);
        char* argv[]{exe.data(), m.data(), a.data(), c.data(), ar.data(), cr.data(), nullptr};
        posix_spawn_file_actions_t actions;
        if (posix_spawn_file_actions_init(&actions))
            fail("Cannot prepare plug-in worker");
        int error = 0;
        for (int fd : {memory, audio[0], control[0], audio[3], control[3]})
            if (!error)
                error = posix_spawn_file_actions_adddup2(&actions, fd, fd);
        pid_t child = -1;
        if (!error)
            error = ::posix_spawn(&child, argv[0], &actions, nullptr, argv, environ);
        posix_spawn_file_actions_destroy(&actions);
        if (error)
            fail("Cannot start plug-in worker");
        pid = child;
        closeFd(memory);
        for (int* pair : {audio, control}) {
            closeFd(pair[0]);
            closeFd(pair[3]);
        }
    }
};
struct Isolated final : Plugin {
    Connection conn;
    BridgePage* page = nullptr;
    bool terminated = false;
    bool ask(int* fd, char command, int timeout) {
        if (failed.load())
            return false;
        char reply = 0;
        if (!command || ::write(fd[1], &command, 1) == 1) {
            pollfd check{fd[2], POLLIN, 0};
            using Clock = std::chrono::steady_clock;
            auto until = Clock::now() + std::chrono::milliseconds(timeout);
            int status = 0;
            do {
                status = ::poll(&check, 1, timeout);
                if (status >= 0 || errno != EINTR)
                    break;
                timeout =
                    int(std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now())
                            .count());
            } while (timeout > 0);
            if (status > 0 && ::read(fd[2], &reply, 1) == 1 && (reply == 'Y' || reply == 'N'))
                return reply == 'Y';
        }
        failed = true;
        // Process cleanup is owned by the publisher, including a timed-out worker.
        return false;
    }
    explicit Isolated(const Descriptor& d, const QByteArray& state) {
        conn.start(d, state);
        page = conn.page;
        if (!ask(conn.control, 0, windowsWrapper(d.path) ? 45000 : 10000)) {
            if (failed)
                fail("Plug-in worker stopped or timed out while loading " + d.name);
            fail(QString::fromUtf8(page->get()));
        }
        QDataStream in(page->get());
        int n = 0;
        in >> name >> instrument >> acceptsSidechain >> n;
        if (n < 0 || n > BridgePage::maxParams)
            fail("Invalid plug-in parameter count");
        params.resize(n);
        parameterScratch.resize(n);
        for (auto& p : params)
            in >> p.name >> p.initial;
        if (in.status() != QDataStream::Ok)
            fail("Incomplete plug-in information");
        latency = page->latency.load();
    }
    void process(float* l, float* r, int n, std::span<const float> p, const Context& ctx) override {
        if (failed)
            return;
        page->frames = n;
        page->position = ctx.position;
        page->tempo = ctx.tempo;
        page->playing = ctx.playing;
        page->keyed = !ctx.sidechain.empty();
        if (page->keyed)
            std::copy_n(ctx.sidechain.data(), n, page->key);
        page->keys.size = ctx.keys.size;
        std::copy_n(ctx.keys.events.data(), ctx.keys.size, page->keys.events.data());
        std::copy_n(l, n, page->l);
        std::copy_n(r, n, page->r);
        std::copy(p.begin(), p.end(), page->values);
        if (!ask(conn.audio, 'P', 40)) {
            failed = true;
            return;
        }
        std::copy_n(page->l, n, l);
        std::copy_n(page->r, n, r);
        latency = page->latency.load();
        if (page->restart.exchange(false))
            restartRequested = true;
    }
    void reset() override { ask(conn.audio, 'R', 100); }
    void idle() override {
        if (failed.load()) {
            if (conn.pid > 0) {
                // Reap failed workers even when the insert remains in undo history.
                int status = 0;
                auto rc = ::waitpid(conn.pid, &status, WNOHANG);
                if (rc == conn.pid || (rc < 0 && errno == ECHILD))
                    conn.pid = -1;
                else if (rc == 0 && !terminated) {
                    ::kill(conn.pid, SIGKILL);
                    terminated = true;
                }
            }
            return;
        }
        pollfd check{conn.control[2], 0, 0};
        if (::poll(&check, 1, 0) > 0 && (check.revents & (POLLHUP | POLLERR)))
            failed = true;
        if (page->restart.exchange(false))
            restartRequested = true;
    }
    bool collectEdits(std::vector<float>& values) override {
        if (failed || !page->changes.exchange(false))
            return false;
        bool changed = false;
        for (size_t i = 0; i < values.size(); ++i) {
            float v = page->edits[i].exchange(-1);
            if (v >= 0 && v <= 1 && v != values[i]) {
                values[i] = v;
                changed = true;
            }
        }
        return changed;
    }
    bool showEditor(std::span<const float> values) override {
        if (failed || values.size() != params.size())
            return false;
        std::copy(values.begin(), values.end(), page->values);
        return ask(conn.control, 'E', 10000);
    }
    bool supportsEditor() override { return ask(conn.control, 'V', 4000); }
    void closeEditor() override {
        if (!failed)
            ask(conn.control, 'C', 300);
    }
    EditorStatus editorStatus() override {
        EditorStatus status;
        if (ask(conn.control, 'G', 2000)) {
            QDataStream stream(page->get());
            stream >> status.width >> status.height >> status.painted;
        }
        return status;
    }
    void reactivate() override {
        if (!ask(conn.control, 'A', 3000))
            failed = true;
        else
            latency = page->latency.load();
    }
    QByteArray state() override {
        if (failed)
            return {};
        if (!ask(conn.control, 'S', 3000)) {
            if (failed)
                return {};
            fail("Could not capture plug-in state for " + name);
        }
        auto data = page->get();
        if (data.size() > maxState)
            fail("Plug-in state exceeds 8 MiB");
        return data;
    }
};
} // namespace
Slot load(const Descriptor& d, const QByteArray& state) {
    if (d.native())
        return loadLocal(d, state);
    Slot s;
    s.desc = d;
    s.state = state;
    s.unit = std::make_shared<Isolated>(d, state);
    for (auto& param : s.unit->params)
        s.values.push_back(std::isfinite(param.initial) ? std::clamp(param.initial, 0.f, 1.f) : 0);
    return s;
}
} // namespace fw
