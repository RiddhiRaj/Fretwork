#include "comp.h"
#include "core.h"
#include "routing.h"
#include "vocal.h"
#include "warp.h"
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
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
Obj writeCurve(const Automation& curve) {
    Array points;
    for (const auto& point : curve.points)
        points.append(Array{double(point.frame), point.value});
    return {{"enabled", curve.enabled}, {"shape", int(curve.shape)}, {"points", points}};
}
Automation readCurve(const Obj& data, int version, float lo, float hi) {
    int shape = data["shape"].toInt(-1);
    auto points = data["points"].toArray();
    if (version < 4 || !data["enabled"].isBool() || shape < Automation::Linear ||
        shape > Automation::Hold || points.isEmpty())
        fail("Invalid automation lane");
    Automation curve;
    curve.shape = Automation::Shape(shape);
    curve.enabled = data["enabled"].toBool();
    curve.points.reserve(points.size());
    Frame previous = -1;
    for (auto v : points) {
        auto pair = v.toArray();
        if (pair.size() != 2 || !pair[1].isDouble())
            fail("Invalid automation point");
        auto time = frame(pair[0]);
        double value = pair[1].toDouble();
        if (time <= previous || !std::isfinite(value) || value < lo || value > hi)
            fail("Automation points must be ordered and in range");
        curve.points.push_back({time, float(value)});
        previous = time;
    }
    return curve;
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
    if (takes)
        return takes->peak(from, to);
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
    p.routingOrder();
    bool routed = p.lowLatency, production = false;
    QDir dir(QFileInfo(path).absolutePath());
    QString media = QFileInfo(path).fileName() + ".media";
    if (!dir.mkpath(media))
        fail("Cannot create the project media directory");
    Array tracks, vocals, comps;
    QHash<const Sample*, int> compIds;
    QHash<const Sample*, QString> files;
    auto saveSource = [&](const std::shared_ptr<const Sample>& source) {
        if (files.contains(source.get()))
            return files.value(source.get());
        QString rel = media + "/" + source->id + ".wav";
        QString dst = dir.filePath(rel);
        if (!QFile::exists(dst))
            writeAudio(dst, SF_FORMAT_WAV | SF_FORMAT_FLOAT,
                       [&](auto f) { writeFrames(f, source->audio.data(), source->audio.size()); });
        files.insert(source.get(), rel);
        return rel;
    };
    // Adding lanes to one copy of a tuned clip can change its sample identity
    // while preserving the correction. Each saved layer belongs to one source.
    QHash<QPair<const VocalLayer*, const Sample*>, int> vocalIds;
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
                if (c.sample->takes) {
                    if (!compIds.contains(c.sample.get())) {
                        const auto& e = c.sample->takes->edit;
                        Array lanes, parts;
                        for (auto& l : e.lanes)
                            lanes.append(Obj{{"name", l.name},
                                             {"file", saveSource(l.source)},
                                             {"offset", double(l.offset)},
                                             {"begin", double(l.begin)},
                                             {"end", double(l.end)}});
                        for (auto& part : e.parts)
                            parts.append(Array{double(part.begin), double(part.end), part.lane});
                        compIds.insert(c.sample.get(), comps.size());
                        comps.append(Obj{{"length", double(e.length)},
                                         {"fadeMs", e.fadeMs},
                                         {"lanes", lanes},
                                         {"parts", parts}});
                    }
                    clip["comp"] = compIds.value(c.sample.get());
                } else
                    clip["file"] = saveSource(c.sample);
                if (c.warp) {
                    validateWarp(*c.warp, c.sample->frames());
                    production = true;
                    Array markers;
                    for (auto [a, b] : c.warp->markers)
                        markers.append(Array{double(a), double(b)});
                    clip["warp"] = Obj{{"source", saveSource(c.warp->source)}, {"markers", markers}};
                }
                if (c.vocal) {
                    auto key = qMakePair(c.vocal.get(), c.sample.get());
                    if (!vocalIds.contains(key)) {
                        vocalIds.insert(key, vocals.size());
                        vocals.append(writeVocal(c.vocal->edit));
                    }
                    clip["vocal"] = vocalIds.value(key);
                }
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
            Obj slot{{"format", s.desc.format},
                     {"path", s.desc.path},
                     {"id", s.desc.id},
                     {"name", s.desc.name},
                     {"state", QString::fromLatin1(s.state.toBase64())},
                     {"bypass", s.bypass},
                     {"values", values}};
            if (s.sidechain >= 0) {
                slot["sidechain"] = s.sidechain;
                routed = true;
            }
            if (!s.automation.empty()) {
                Array lanes;
                for (auto& lane : s.automation) {
                    Obj data = writeCurve(lane.curve);
                    data["parameter"] = lane.parameter;
                    data["name"] = lane.name;
                    lanes.append(data);
                }
                slot["automation"] = lanes;
            }
            rack.append(slot);
        }
        Obj track{{"name", t.name}, {"voice", int(t.voice)}, {"color", t.color}, {"input", t.input},
                  {"mute", t.mute}, {"solo", t.solo},        {"db", t.db},       {"pan", t.pan},
                  {"rack", rack},   {"clips", clips}};
        if (t.input < -1)
            production = true;
        if (t.pads || t.sampled()) {
            production = true;
            Array pads;
            if (t.pads)
                for (int i = 0; i < 16; ++i) {
                    auto& pad = (*t.pads)[i];
                    if (!pad.sample)
                        continue;
                    pads.append(Obj{{"pad", i},
                                    {"file", saveSource(pad.sample)},
                                    {"name", pad.name},
                                    {"first", double(pad.first)},
                                    {"end", double(pad.end)},
                                    {"root", pad.root},
                                    {"tune", pad.tune},
                                    {"db", pad.db},
                                    {"reverse", pad.reverse}});
                }
            track["pads"] = pads;
        }
        if (t.mixChannel() || t.output >= 0 || !t.sends.empty()) {
            routed = true;
            track["output"] = t.output;
            Array sends;
            for (auto& send : t.sends)
                sends.append(Obj{{"target", send.target}, {"db", send.db}, {"pre", send.pre}});
            track["sends"] = sends;
        }
        if (!t.volume.points.empty())
            track["volumeAutomation"] = writeCurve(t.volume);
        if (!t.balance.points.empty())
            track["panAutomation"] = writeCurve(t.balance);
        tracks.append(track);
    }
    Obj doc{{"fretwork", 1},    {"rate", rate},           {"name", p.name},
            {"tempo", p.tempo}, {"master", p.master},     {"loop", p.loop},
            {"click", p.click}, {"left", double(p.left)}, {"right", double(p.right)},
            {"tracks", tracks}};
    if (!vocals.isEmpty()) {
        doc["fretwork"] = 2;
        doc["vocals"] = vocals;
    }
    if (!comps.isEmpty()) {
        doc["fretwork"] = 3;
        doc["comps"] = comps;
    }
    if (std::any_of(p.tracks.begin(), p.tracks.end(), [](auto& t) { return t.hasAutomation(); }))
        doc["fretwork"] = 4;
    if (routed) {
        doc["fretwork"] = 5;
        doc["lowLatency"] = p.lowLatency;
    }
    if (production)
        doc["fretwork"] = 6;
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
    const int version = root["fretwork"].toInt();
    if ((version < 1 || version > 6) || root["rate"].toInt() != rate)
        fail("Unrecognized project or version");
    const auto vocals = root["vocals"].toArray();
    QHash<int, std::pair<const Sample*, std::shared_ptr<const VocalLayer>>> layers;
    Project p;
    p.tracks.clear();
    p.name = root["name"].toString("Untitled");
    p.tempo = std::clamp(root["tempo"].toInt(120), 30, 300);
    p.master = number(root["master"], -60, 6, -3);
    p.loop = root["loop"].toBool();
    p.click = root["click"].toBool();
    if (root.contains("lowLatency")) {
        if (version < 5 || !root["lowLatency"].isBool())
            fail("Invalid monitoring setting");
        p.lowLatency = root["lowLatency"].toBool();
    }
    p.left = frame(root["left"]);
    p.right = frame(root["right"]);
    if (p.right <= p.left)
        fail("Invalid loop");
    QHash<QString, std::shared_ptr<const Sample>> samples;
    QDir dir = QFileInfo(path).absoluteDir();
    const auto comps = root["comps"].toArray();
    QHash<int, std::shared_ptr<const Sample>> stacks;
    auto readSource = [&](const QString& rel) {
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
        return samples.value(rel);
    };
    for (auto value : root["tracks"].toArray()) {
        if (p.tracks.size() >= maxTracks)
            fail("Too many tracks");
        auto obj = value.toObject();
        Track t;
        t.name = obj["name"].toString("Track");
        int voice = obj["voice"].toInt(-1);
        if (voice < 0 || voice > (version >= 6   ? int(Voice::Sampler)
                                  : version >= 5 ? int(Voice::Return)
                                                 : int(Voice::Kit)))
            fail("Invalid track type");
        t.voice = Voice(voice);
        if (obj.contains("pads")) {
            if (version < 6 || !obj["pads"].isArray() || obj["pads"].toArray().size() > 16)
                fail("Invalid sample bank");
            auto pads = std::make_shared<PadBank>();
            for (auto entry : obj["pads"].toArray()) {
                auto v = entry.toObject();
                int idx = v["pad"].toInt(-1);
                if (idx < 0 || idx >= 16 || (*pads)[idx].sample)
                    fail("Invalid sample pad");
                auto& pad = (*pads)[idx];
                pad.sample = readSource(v["file"].toString());
                pad.name = v["name"].toString();
                pad.first = frame(v["first"]);
                pad.end = frame(v["end"]);
                pad.root = v["root"].toInt(-1);
                if (pad.root < 0 || pad.root > 127 || pad.first >= pad.sample->frames() ||
                    (pad.end && (pad.end <= pad.first || pad.end > pad.sample->frames())))
                    fail("Invalid sample range");
                pad.db = number(v["db"], -60, 12);
                pad.tune = number(v["tune"], -36, 36);
                pad.reverse = v["reverse"].toBool();
            }
            t.pads = std::move(pads);
        }
        if (obj.contains("output") || obj.contains("sends")) {
            t.output = obj["output"].toInt(-2);
            if (version < 5 || t.output < -1 || !obj["sends"].isArray() ||
                obj["sends"].toArray().size() >= maxTracks)
                fail("Invalid mixer routing");
            for (auto value : obj["sends"].toArray()) {
                auto send = value.toObject();
                double db = send["db"].toDouble(-100);
                if (!send["pre"].isBool() || db < -60 || db > 12)
                    fail("Invalid send settings");
                t.sends.push_back({send["target"].toInt(-1), float(db), send["pre"].toBool()});
            }
        }
        t.color = std::clamp(obj["color"].toInt(), 0, 7);
        t.input = std::clamp(obj["input"].toInt(), version >= 6 ? -maxInputs / 2 : -1, maxInputs - 1);
        t.solo = obj["solo"].toBool();
        t.mute = obj["mute"].toBool();
        t.db = number(obj["db"], -60, 12);
        t.pan = number(obj["pan"], -1, 1);
        if (obj.contains("volumeAutomation"))
            t.volume = readCurve(obj["volumeAutomation"].toObject(), version, -60, 12);
        if (obj.contains("panAutomation"))
            t.balance = readCurve(obj["panAutomation"].toObject(), version, -1, 1);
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
            if (co.contains("file") || co.contains("comp")) {
                if (co.contains("comp")) {
                    int id = co["comp"].toInt(-1);
                    if (version < 3 || co.contains("file") || id < 0 || id >= comps.size())
                        fail("Invalid comp reference");
                    if (!stacks.contains(id)) {
                        auto data = comps[id].toObject();
                        CompEdit e;
                        e.length = frame(data["length"], 1);
                        e.fadeMs = data["fadeMs"].toInt(-1);
                        for (auto v : data["lanes"].toArray()) {
                            auto lane = v.toObject();
                            e.lanes.push_back(
                                {lane["name"].toString(), readSource(lane["file"].toString()),
                                 frame(lane["offset"]), frame(lane["begin"]), frame(lane["end"], 1)});
                        }
                        for (auto v : data["parts"].toArray()) {
                            auto a = v.toArray();
                            if (a.size() != 3)
                                fail("Invalid comp interval");
                            e.parts.push_back({frame(a[0]), frame(a[1], 1), a[2].toInt(-1)});
                        }
                        stacks.insert(id, compSample(std::move(e)));
                    }
                    c.sample = stacks.value(id);
                } else
                    c.sample = readSource(co["file"].toString());
                if (c.offset + c.length > c.sample->frames())
                    fail("Clip extends past its media");
                if (co.contains("warp")) {
                    if (version < 6 || c.sample->takes)
                        fail("Invalid warp layer");
                    auto v = co["warp"].toObject();
                    auto warp = std::make_shared<Warp>();
                    warp->source = readSource(v["source"].toString());
                    for (auto marker : v["markers"].toArray()) {
                        auto pair = marker.toArray();
                        if (pair.size() != 2)
                            fail("Invalid warp marker");
                        warp->markers.emplace_back(frame(pair[0]), frame(pair[1]));
                    }
                    validateWarp(*warp, c.sample->frames());
                    c.warp = std::move(warp);
                }
                if (co.contains("vocal")) {
                    const int id = co["vocal"].toInt(-1);
                    if (version < 2 || id < 0 || id >= vocals.size())
                        fail("Invalid vocal layer reference");
                    auto& item = layers[id];
                    if (!item.second) {
                        auto edit = readVocal(vocals[id].toObject(), c.sample->frames());
                        item = {c.sample.get(), renderVoice(*c.sample, edit)};
                    }
                    if (item.first != c.sample.get())
                        fail("Vocal layer belongs to different media");
                    c.vocal = item.second;
                }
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
            std::vector<ParameterLane> lanes;
            QSet<int> targets;
            if (so.contains("automation") && !so["automation"].isArray())
                fail("Invalid insert automation");
            int savedCount = so["values"].toArray().size();
            for (auto v : so["automation"].toArray()) {
                auto data = v.toObject();
                int index = data["parameter"].toInt(-1);
                if (index < 0 || index >= savedCount || targets.contains(index))
                    fail("Invalid automation target");
                targets.insert(index);
                lanes.push_back({index, readCurve(data, version, 0, 1), data["name"].toString()});
            }
            try {
                if (!trusted && !d.native())
                    fail("Skipped in safe mode");
                auto loaded = load(d, s.state);
                for (auto& lane : lanes)
                    if (lane.parameter >= int(loaded.values.size()) ||
                        (!lane.name.isEmpty() && loaded.unit->params[lane.parameter].name != lane.name))
                        fail("Automated parameter changed. Keeping the insert offline.");
                s = std::move(loaded);
            } catch (const std::exception& e) {
                warnings << d.name + " — " + e.what();
            }
            s.automation = std::move(lanes);
            int i = 0;
            for (auto v : so["values"].toArray()) {
                float f = number(v, 0, 1);
                if (!s.unit)
                    s.values.push_back(f);
                else if (i < int(s.values.size()))
                    s.values[i] = f;
                ++i;
            }
            if (so.contains("sidechain")) {
                s.sidechain = so["sidechain"].toInt(-1);
                if (version < 5 || s.sidechain < 0)
                    fail("Invalid sidechain");
            }
            s.bypass = so["bypass"].toBool();
            t.rack.push_back(std::move(s));
        }
        p.tracks.push_back(std::move(t));
    }
    if (p.tracks.empty())
        fail("Session has no tracks");
    p.routingOrder();
    return p;
}
void bounce(const Project& p, const QString& path, Frame first, Frame end,
            const std::function<bool(double)>& progress, Frame tail) {
    if (end <= first || first < 0 || end > maxTime || tail < 0 || tail > maxTime - end)
        fail("Select a non-empty export range");
    bool flac = path.endsWith(".flac", Qt::CaseInsensitive);
    if (!flac && (end - first + tail) * 6 >= 4294967000LL)
        fail("WAV would exceed 4 GB. Choose FLAC or shorten the range.");
    MixGraph graph(p);
    resetPlugins(p);
    writeAudio(path, (flac ? SF_FORMAT_FLAC : SF_FORMAT_WAV) | SF_FORMAT_PCM_24, [&](auto f) {
        Stereo data[block];
        const Frame firstOutput = first + graph.latency();
        const Frame stop = end + tail + graph.latency();
        Frame nextProgress = first;
        for (Frame pos = first; pos < stop;) {
            Frame boundary = pos < end ? end : stop;
            int count = int(std::min<Frame>(block, boundary - pos));
            graph.process(p, {pos}, count, nullptr, data, true, false, pos == first, nullptr, -1, false,
                          pos >= end);
            if (graph.latencyChanged())
                fail("A plug-in stopped or changed latency during export. Check the inserts and try "
                     "again.");
            int skip = int(std::clamp<Frame>(firstOutput - pos, 0, count));
            if (count > skip)
                writeFrames(f, data + skip, count - skip);
            if (progress && pos >= nextProgress) {
                if (!progress(double(pos - first) / (stop - first)))
                    fail("Export cancelled");
                nextProgress = pos + block * 64;
            }
            pos += count;
        }
    });
    resetPlugins(p);
}
struct Recorder::Writer {
    File file{nullptr, sf_close};
    std::atomic<bool> done{false};
    std::thread thread;
};
Recorder::Recorder(QString file, int track, Frame start, Frame cycle)
    : worker(std::make_unique<Writer>()), path(std::move(file)), track(track), start(start),
      cycle(cycle) {
    if (start < 0 || start >= maxTime || cycle < 0 || cycle > maxTime - start ||
        (cycle && (cycle < rate / 20 || cycle > maxSample)))
        fail("Invalid loop recording range");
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
void Recorder::captureGroup(const Project& p, const Input* input, int n) {
    if (failed.load())
        return;
    capture(p.tracks[track], input, n);
    for (auto& next : linked) {
        next->capture(p.tracks[next->track], input, n);
        if (next->failed)
            failed = true;
    }
}
void Recorder::capture(const Track& t, const Input* in, int n) {
    if (failed.load())
        return;
    if (frames.load() + n > maxSample || (!cycle && start + frames.load() + n > maxTime)) {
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
    for (auto& next : linked) {
        next->finish();
        if (next->failed || next->frames != frames.load())
            failed = true;
    }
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
