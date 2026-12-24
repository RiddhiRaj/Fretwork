#include "core.h"
#include <QFile>
#include <QFileInfo>
#include <map>

namespace fw {
namespace {
class Reader {
    const uint8_t* data;
    int cursor = 0;

  public:
    int end;
    explicit Reader(const QByteArray& bytes)
        : data(reinterpret_cast<const uint8_t*>(bytes.constData())), end(bytes.size()) {}
    int remaining() const { return end - cursor; }
    int position() const { return cursor; }
    uint8_t next() {
        if (cursor >= end)
            fail("Truncated MIDI message");
        return data[cursor++];
    }
    uint32_t number(int bytes) {
        uint32_t value = 0;
        while (bytes--)
            value = (value << 8) | next();
        return value;
    }
    uint32_t variable() {
        uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            int byte = next();
            value = (value << 7) | (byte & 127);
            if (byte < 128)
                return value;
        }
        fail("Invalid MIDI variable length");
    }
    QByteArray take(uint32_t count) {
        if (count > uint32_t(remaining()))
            fail("Truncated MIDI chunk");
        QByteArray bytes(reinterpret_cast<const char*>(data + cursor), int(count));
        cursor += count;
        return bytes;
    }
};
void number(QByteArray& bytes, uint32_t v, int size) {
    while (size-- > 0)
        bytes.append(char(v >> (8 * size)));
}
void variable(QByteArray& bytes, uint32_t value) {
    if (value > 0xfffffff)
        fail("MIDI event gap too large");
    int shift = 21;
    while (shift > 0 && !(value >> shift))
        shift -= 7;
    for (; shift >= 0; shift -= 7)
        bytes.append(char(((value >> shift) & 127) | (shift ? 128 : 0)));
}
void appendTrack(QByteArray& bytes, QByteArray& part) {
    part.append(QByteArray::fromHex("00ff2f00"));
    bytes.append("MTrk");
    number(bytes, part.size(), 4);
    bytes.append(part);
}
} // namespace
std::vector<Track> readMidi(const QString& file, Frame beat, Frame start) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        fail(f.errorString());
    if (f.size() > 16 * 1024 * 1024)
        fail("MIDI file exceeds 16 MiB");
    auto bytes = f.readAll();
    Reader in(bytes);
    if (in.take(4) != "MThd")
        fail("Missing MIDI header");
    auto size = in.number(4);
    if (size < 6 || in.number(2) > 1)
        fail("Expected Standard MIDI File format 0 or 1");
    int parts = in.number(2);
    int ticks = in.number(2);
    if (ticks < 1 || ticks >= 32768)
        fail("MIDI requires a ticks-per-quarter-note timebase");
    in.take(size - 6);
    std::vector<Track> tracks;
    int notes = 0;
    for (int part = 0; part < parts; ++part) {
        if (in.take(4) != "MTrk")
            fail("Missing MIDI track");
        auto length = in.number(4);
        if (length > uint32_t(in.remaining()))
            fail("Truncated MIDI track");
        in.end = in.position() + int(length);
        QString name = QFileInfo(file).completeBaseName();
        std::array<Clip, 16> channels;
        std::map<int, std::pair<Frame, float>> held;
        int status = 0;
        Frame time = 0;
        auto finish = [&](int key, Frame at) {
            auto it = held.find(key);
            if (it == held.end())
                return;
            auto [from, v] = it->second;
            auto& c = channels[key / 128];
            Frame until = std::max(at, from + 1);
            c.notes.push_back({from, until - from, key % 128, v});
            c.length = std::max(c.length, until);
            held.erase(it);
            if (++notes > 100000)
                fail("Too many MIDI notes");
        };
        while (in.remaining()) {
            time += in.variable();
            Frame at = std::llround(double(time) * beat / ticks);
            if (at >= maxTime - start)
                fail("MIDI part extends past session limit");
            int code = in.next();
            if (code == 255) {
                int type = in.next();
                auto data = in.take(in.variable());
                if (type == 3)
                    name = QString::fromUtf8(data.left(256));
                if (type == 0x2f) {
                    in.take(in.remaining());
                    break;
                }
                continue;
            }
            if (code == 0xf0 || code == 0xf7) {
                in.take(in.variable());
                status = 0;
                continue;
            }
            if (code >= 128) {
                status = code;
                code = in.next();
            }
            if (status < 128 || status >= 240 || code >= 128)
                fail("Invalid MIDI running status");
            int type = status >> 4;
            if (type == 12 || type == 13)
                continue;
            int velocity = in.next();
            if (velocity >= 128)
                fail("Expected MIDI data byte");
            if (type == 8 || type == 9) {
                int key = (status & 15) * 128 + code;
                finish(key, at);
                if (type == 9 && velocity > 0)
                    held[key] = {at, velocity / 127.f};
            }
        }
        while (!held.empty())
            finish(held.begin()->first, std::llround(double(time) * beat / ticks));
        for (int i = 0; i < 16; ++i) {
            auto& c = channels[i];
            if (c.notes.empty())
                continue;
            if (tracks.size() >= maxTracks)
                fail("Too many MIDI channels");
            Track track;
            track.voice = i == 9 ? Voice::Kit : Voice::Keys;
            track.name = name;
            c.name = name;
            c.start = start;
            c.length = std::min(maxTime - start, (c.length + beat - 1) / beat * beat);
            track.clips.push_back(std::move(c));
            tracks.push_back(std::move(track));
        }
        in.end = bytes.size();
    }
    if (tracks.empty())
        fail("The file contains no notes");
    return tracks;
}
void writeMidi(const Project& p, const QString& file) {
    constexpr int resolution = 960;
    QByteArray data("MThd");
    number(data, 6, 4);
    number(data, 1, 2);
    number(data, 0, 2);
    number(data, resolution, 2);
    QByteArray tempo = QByteArray::fromHex("00ff5103");
    number(tempo, 60000000 / p.tempo, 3);
    appendTrack(data, tempo);
    int tracks = 1, channel = 0;
    auto ticks = [&](Frame f) { return uint32_t(std::llround(double(f) * resolution / p.beat())); };
    for (auto& track : p.tracks) {
        struct Event {
            uint32_t at;
            int pitch, velocity;
        };
        std::vector<Event> events;
        for (auto& c : track.clips)
            for (auto& n : c.notes) {
                auto from = c.start + n.start - c.offset;
                auto begin = std::max(from, c.start), end = std::min(from + n.length, c.end());
                if (end <= begin)
                    continue;
                auto first = ticks(begin), last = std::max(first + 1, ticks(end));
                events.push_back(
                    {first, n.pitch, std::clamp(int(std::round(n.velocity * 127)), 1, 127)});
                events.push_back({last, n.pitch, 0});
            }
        if (events.empty())
            continue;
        int ch = 9;
        if (track.voice != Voice::Kit && track.voice != Voice::Drums) {
            if (channel == 9)
                ++channel;
            ch = channel;
            channel = (channel + 1) % 16;
        }
        std::sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
            return a.at == b.at ? a.velocity < b.velocity : a.at < b.at;
        });
        auto name = track.name.toUtf8();
        QByteArray part = QByteArray::fromHex("00ff03");
        variable(part, name.size());
        part.append(name);
        uint32_t prev = 0;
        for (auto& e : events) {
            variable(part, e.at - prev);
            prev = e.at;
            part.append(char((e.velocity ? 0x90 : 0x80) | ch));
            part.append(char(e.pitch));
            part.append(char(e.velocity));
        }
        appendTrack(data, part);
        ++tracks;
    }
    if (tracks == 1)
        fail("There are no note clips to export");
    data[10] = char(tracks >> 8);
    data[11] = char(tracks);
    writeBytes(file, data);
}
} // namespace fw
