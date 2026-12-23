#include "core.h"
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QUuid>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <samplerate.h>
#include <sndfile/sndfile.h>
#include <thread>
#include <unistd.h>

namespace fw {
namespace {
constexpr Frame maxSample = Frame(rate) * 60 * 40;
using File = std::unique_ptr<SNDFILE, decltype(&sf_close)>;
using Obj = QJsonObject;
using Array = QJsonArray;

// Use a named, exclusive temporary file even on filesystems where linking an unnamed
// temporary file via /proc/self/fd is unavailable.
class AtomicOutput final : public QFile {
    QString target;
    bool owned = false;

  public:
    explicit AtomicOutput(const QString& path)
        : QFile(QFileInfo(path).absolutePath() + "/.fretwork-" +
                QUuid::createUuid().toString(QUuid::WithoutBraces) + ".tmp"),
          target(path) {}
    bool open(OpenMode flags) override { return owned = QFile::open(flags | QIODevice::NewOnly); }
    ~AtomicOutput() override {
        if (owned)
            remove();
    }
    bool commit() {
        if (!flush() || ::fsync(handle()) < 0)
            return false;
        close();
        if (::rename(QFile::encodeName(fileName()), QFile::encodeName(target)) != 0)
            fail(QString::fromLocal8Bit(std::strerror(errno)));
        owned = false;
        return true;
    }
};

void writeAudio(QString path, int format, const std::function<void(SNDFILE*)>& fill) {
    AtomicOutput out(path);
    if (!out.open(QIODevice::WriteOnly))
        fail(out.errorString());
    SF_INFO info{};
    info.channels = 2;
    info.samplerate = rate;
    info.format = format;
    File file(sf_open_fd(out.handle(), SFM_WRITE, &info, 0), sf_close);
    if (!file)
        fail(sf_strerror(nullptr));
    sf_command(file.get(), SFC_SET_CLIPPING, nullptr, SF_TRUE);
    fill(file.get());
    if (auto result = sf_close(file.release()))
        fail(QString("Close error %1 ").arg(result) + sf_error_number(result));
    if (!out.commit())
        fail("Cannot commit " + path + "   " + out.errorString());
}
void writeFrames(SNDFILE* f, const Stereo* src, Frame n) {
    if (sf_writef_float(f, reinterpret_cast<const float*>(src), n) != n)
        fail("Short write. Check free space.");
}
Frame frame(QJsonValue v, Frame low = 0) {
    double d = v.toDouble(-1);
    if (d < low || d > maxTime || std::floor(d) != d)
        fail("Invalid project time");
    return Frame(d);
}
float number(QJsonValue v, float lo, float hi, float fallback = 0) {
    return std::clamp(float(v.toDouble(fallback)), lo, hi);
}
} // namespace
QString sessionsDir() {
    QString dir = qEnvironmentVariable("FRETWORK_SESSIONS");
    if (!dir.isEmpty())
        return dir;
    if (QFileInfo("/mnt/linuxdata").isWritable())
        return "/mnt/linuxdata/Fretwork Sessions";
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Fretwork Sessions";
}
void Sample::index() {
    id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    peaks.assign((audio.size() + peakStep - 1) / peakStep, 0);
    for (size_t i = 0; i < audio.size(); ++i) {
        auto& s = audio[i];
        if (!std::isfinite(s.l))
            s.l = 0;
        if (!std::isfinite(s.r))
            s.r = 0;
        auto& peak = peaks[i / peakStep];
        peak = std::max({peak, std::abs(s.l), std::abs(s.r)});
    }
}
float Sample::peak(Frame from, Frame to) const {
    float m = 0;
    to = std::min(to, Frame(audio.size()));
    for (Frame i = std::max(Frame(0), from); i < to;) {
        if (i % peakStep == 0 && i + peakStep <= to) {
            m = std::max(m, peaks[i / peakStep]);
            i += peakStep;
        } else {
            auto& v = audio[i++];
            m = std::max({m, std::abs(v.l), std::abs(v.r)});
        }
    }
    return m;
}
std::shared_ptr<Sample> readAudio(const QString& path) {
    SF_INFO info{};
    File f(sf_open(QFile::encodeName(path).constData(), SFM_READ, &info), sf_close);
    if (!f)
        fail(path + "\n" + sf_strerror(nullptr));
    if (info.channels < 1 || info.channels > 2 || info.frames < 1 || info.samplerate < 8000 ||
        info.samplerate > 384000)
        fail("Expected a nonempty mono or stereo file at 8–384 kHz");
    double ratio = double(rate) / info.samplerate;
    if (info.frames > maxSample || info.frames * ratio > maxSample)
        fail("File exceeds the in-memory limit of 115.2 million frames");
    auto result = std::make_shared<Sample>();
    auto& data = result->audio;
    data.resize(info.frames);
    if (info.channels == 2) {
        if (sf_readf_float(f.get(), reinterpret_cast<float*>(data.data()), info.frames) != info.frames)
            fail("Short audio read");
    } else {
        float tmp[4096];
        for (Frame i = 0; i < info.frames;) {
            Frame n = std::min(Frame(4096), info.frames - i);
            if (sf_readf_float(f.get(), tmp, n) != n)
                fail("Short audio read");
            for (int j = 0; j < n; ++j)
                data[i + j] = {tmp[j], tmp[j]};
            i += n;
        }
    }
    if (info.samplerate != rate) {
        std::vector<Stereo> converted(size_t(std::ceil(info.frames * ratio)) + 8);
        SRC_DATA res{};
        res.data_in = reinterpret_cast<const float*>(data.data());
        res.input_frames = info.frames;
        res.data_out = reinterpret_cast<float*>(converted.data());
        res.output_frames = converted.size();
        res.src_ratio = ratio;
        if (int err = src_simple(&res, SRC_SINC_FASTEST, 2))
            fail(src_strerror(err));
        if (!res.output_frames_gen)
            fail("No frames after resampling");
        converted.resize(res.output_frames_gen);
        data.swap(converted);
    }
    result->index();
    return result;
}
void writeProject(const Project& p, const QString& path) {
    QDir dir(QFileInfo(path).absolutePath());
    QString media = QFileInfo(path).fileName() + ".media";
    if (!dir.mkpath(media))
        fail("Cannot create the project media directory");
    Array tracks;
    for (auto& t : p.tracks) {
        Array clips, rack;
        for (auto& c : t.clips) {
            Obj clip{{"name", c.name},
                     {"start", double(c.start)},
                     {"length", double(c.length)},
                     {"offset", double(c.offset)},
                     {"gain", c.gain},
                     {"fadeIn", double(c.fadeIn)},
                     {"fadeOut", double(c.fadeOut)}};
            if (c.sample) {
                QString rel = media + "/" + c.sample->id + ".wav";
                QString dst = dir.filePath(rel);
                if (!QFile::exists(dst)) {
                    writeAudio(dst, SF_FORMAT_WAV | SF_FORMAT_FLOAT, [&](auto f) {
                        writeFrames(f, c.sample->audio.data(), c.sample->audio.size());
                    });
                }
                clip["file"] = rel;
            } else {
                Array notes;
                for (auto& n : c.notes)
                    notes.append(Array{double(n.start), double(n.length), n.pitch, n.velocity});
                clip["notes"] = notes;
            }
            clips.append(clip);
        }
        for (auto& s : t.rack) {
            Array values;
            for (float v : s.values)
                values.append(v);
            rack.append(Obj{{"format", s.desc.format},
                            {"path", s.desc.path},
                            {"id", s.desc.id},
                            {"name", s.desc.name},
                            {"state", QString::fromLatin1(s.state.toBase64())},
                            {"bypass", s.bypass},
                            {"values", values}});
        }
        tracks.append(Obj{{"name", t.name},
                          {"voice", int(t.voice)},
                          {"color", t.color},
                          {"input", t.input},
                          {"mute", t.mute},
                          {"solo", t.solo},
                          {"db", t.db},
                          {"pan", t.pan},
                          {"rack", rack},
                          {"clips", clips}});
    }
    Obj doc{{"fretwork", 1},    {"rate", rate},           {"name", p.name},
            {"tempo", p.tempo}, {"master", p.master},     {"loop", p.loop},
            {"click", p.click}, {"left", double(p.left)}, {"right", double(p.right)},
            {"tracks", tracks}};
    QByteArray bytes = QJsonDocument(doc).toJson(QJsonDocument::Compact);
    if (bytes.size() > 32 * 1024 * 1024)
        fail("Session manifest exceeds 32 MiB");
    writeBytes(path, bytes);
}
void writeBytes(const QString& path, const QByteArray& bytes) {
    AtomicOutput out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
        fail(out.errorString());
}
Project readProject(const QString& path, bool trusted, QStringList& warnings) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        fail(f.errorString());
    if (f.size() > 32 * 1024 * 1024)
        fail("Session manifest is too large");
    Obj root = QJsonDocument::fromJson(f.readAll()).object();
    if (root["fretwork"].toInt() != 1 || root["rate"].toInt() != rate)
        fail("Unrecognized project or version");
    Project p;
    p.tracks.clear();
    p.name = root["name"].toString("Untitled");
    p.tempo = std::clamp(root["tempo"].toInt(120), 30, 300);
    p.master = number(root["master"], -60, 6, -3);
    p.loop = root["loop"].toBool();
    p.click = root["click"].toBool();
    p.left = frame(root["left"]);
    p.right = frame(root["right"]);
    if (p.right <= p.left)
        fail("Invalid loop");
    QHash<QString, std::shared_ptr<const Sample>> samples;
    QDir dir = QFileInfo(path).absoluteDir();
    for (auto value : root["tracks"].toArray()) {
        if (p.tracks.size() >= maxTracks)
            fail("Too many tracks");
        auto obj = value.toObject();
        Track t;
        t.name = obj["name"].toString("Track");
        t.voice = Voice(std::clamp(obj["voice"].toInt(), 0, 3));
        t.color = std::clamp(obj["color"].toInt(), 0, 7);
        t.input = std::clamp(obj["input"].toInt(), -1, maxInputs - 1);
        t.solo = obj["solo"].toBool();
        t.mute = obj["mute"].toBool();
        t.db = number(obj["db"], -60, 12);
        t.pan = number(obj["pan"], -1, 1);
        for (auto cv : obj["clips"].toArray()) {
            auto co = cv.toObject();
            Clip c;
            c.name = co["name"].toString();
            c.start = frame(co["start"]);
            c.length = frame(co["length"], 1);
            if (c.end() > maxTime)
                fail("Clip exceeds session length limit");
            c.offset = frame(co["offset"]);
            c.gain = number(co["gain"], -60, 24);
            c.fadeIn = frame(co["fadeIn"]);
            c.fadeOut = frame(co["fadeOut"]);
            if (co.contains("file")) {
                QString rel = co["file"].toString();
                if (QDir::isAbsolutePath(rel) || rel.split('/').contains(".."))
                    fail("Expected relative media path");
                if (!samples.contains(rel)) {
                    QString src = dir.filePath(rel);
                    if (!QFileInfo(src).isFile() ||
                        !QFileInfo(src).canonicalFilePath().startsWith(dir.canonicalPath() + "/"))
                        fail("Missing or external project media: " + rel);
                    auto data = readAudio(src);
                    auto uuid = QUuid(QFileInfo(src).completeBaseName());
                    if (!uuid.isNull() && rel == QFileInfo(path).fileName() + ".media/" +
                                                     uuid.toString(QUuid::WithoutBraces) + ".wav")
                        data->id = uuid.toString(QUuid::WithoutBraces);
                    samples.insert(rel, data);
                }
                c.sample = samples.value(rel);
                if (c.offset + c.length > Frame(c.sample->audio.size()))
                    fail("Clip extends past its media");
            } else
                for (auto nv : co["notes"].toArray()) {
                    auto a = nv.toArray();
                    if (a.size() != 4)
                        fail("Invalid note");
                    c.notes.push_back({frame(a[0]), frame(a[1], 1), std::clamp(a[2].toInt(), 0, 127),
                                       number(a[3], 0, 1)});
                }
            t.clips.push_back(std::move(c));
        }
        for (auto sv : obj["rack"].toArray()) {
            auto so = sv.toObject();
            Descriptor d{so["format"].toString(), so["path"].toString(), so["id"].toString(),
                         so["name"].toString()};
            Slot s;
            s.desc = d;
            s.state = QByteArray::fromBase64(so["state"].toString().toLatin1());
            if (s.state.size() > maxState)
                fail("Plug-in state exceeds 8 MiB");
            try {
                if (!trusted && !d.native())
                    fail("Skipped in safe mode");
                s = load(d, s.state);
            } catch (const std::exception& e) {
                warnings << d.name + " — " + e.what();
            }
            int i = 0;
            for (auto v : so["values"].toArray()) {
                float f = number(v, 0, 1);
                if (!s.unit)
                    s.values.push_back(f);
                else if (i < int(s.values.size()))
                    s.values[i] = f;
                ++i;
            }
            s.bypass = so["bypass"].toBool();
            t.rack.push_back(std::move(s));
        }
        p.tracks.push_back(std::move(t));
    }
    if (p.tracks.empty())
        fail("Session has no tracks");
    return p;
}
void bounce(const Project& p, const QString& path, Frame first, Frame end,
            const std::function<bool(double)>& progress) {
    if (end <= first || first < 0 || end > maxTime)
        fail("Select a non-empty export range");
    bool flac = path.endsWith(".flac", Qt::CaseInsensitive);
    if (!flac && (end - first) * 6 >= 4294967000LL)
        fail("WAV would exceed 4 GB. Choose FLAC or shorten the range.");
    resetPlugins(p);
    writeAudio(path, (flac ? SF_FORMAT_FLAC : SF_FORMAT_WAV) | SF_FORMAT_PCM_24, [&](auto f) {
        Stereo data[block];
        for (Frame pos = first; pos < end; pos += block) {
            int count = int(std::min(Frame(block), end - pos));
            render(p, pos, count, nullptr, data, true, false, pos == first);
            writeFrames(f, data, count);
            if (progress && (pos - first) % (block * 64) == 0 &&
                !progress(double(pos - first) / (end - first)))
                fail("Export cancelled");
        }
    });
    resetPlugins(p);
}
struct Recorder::Writer {
    File file{nullptr, sf_close};
    std::atomic<bool> done{false};
    std::thread thread;
};
Recorder::Recorder(QString file, int track, Frame start)
    : worker(std::make_unique<Writer>()), path(std::move(file)), track(track), start(start) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        fail("Cannot create recording directory");
    QFile output(path);
    if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        fail(output.errorString());
    SF_INFO info{};
    info.samplerate = rate;
    info.channels = 2;
    info.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
    int fd = ::dup(output.handle());
    if (fd < 0)
        fail("Cannot open take");
    worker->file.reset(sf_open_fd(fd, SFM_WRITE, &info, 1));
    if (!worker->file)
        fail("Cannot create take");
    worker->thread = std::thread([this] {
        auto f = worker->file.get();
        Stereo buffer[4096];
        Frame since = 0;
        for (;;) {
            bool done = worker->done.load();
            int n = 0;
            while (n < 4096 && ring.pop(buffer[n]))
                ++n;
            if (n) {
                if (sf_writef_float(f, reinterpret_cast<float*>(buffer), n) != n) {
                    failed = true;
                    break;
                }
                since += n;
                if (since >= rate) {
                    sf_command(f, SFC_UPDATE_HEADER_NOW, nullptr, 0);
                    sf_write_sync(f);
                    since = 0;
                }
            } else if (done)
                break;
            else
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
    });
}
void Recorder::capture(const Track& t, const Input* in, int n) {
    if (failed.load())
        return;
    if (frames.load() + n > maxSample || start + frames.load() + n > maxTime) {
        failed = true;
        return;
    }
    for (int i = 0; i < n; ++i)
        if (!ring.push(t.source(in[i]))) {
            failed = true;
            return;
        }
    frames.fetch_add(n);
}
void Recorder::finish() {
    if (worker->thread.joinable()) {
        worker->done.store(true);
        worker->thread.join();
        if (sf_close(worker->file.release()) != 0)
            failed = true;
    }
}
Recorder::~Recorder() {
    finish();
}
} // namespace fw
