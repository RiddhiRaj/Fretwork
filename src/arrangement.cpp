#include "comp.h"
#include "window.h"
#include <QInputDialog>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollBar>
#include <QTabBar>
namespace fw {
namespace {
QFont face(int size, bool bold = false, bool mono = false) {
    QFont font(mono ? "DejaVu Sans Mono" : "Lato");
    font.setPixelSize(size);
    font.setWeight(bold ? QFont::Bold : QFont::Normal);
    return font;
}
void centered(QPainter& g, QRect box, QString text, QColor c) {
    g.setPen(c);
    g.drawText(box, Qt::AlignCenter, text);
}
void button(QPainter& g, QRect box, QString label, bool on, QColor c) {
    g.setPen(Qt::NoPen);
    g.setBrush(on ? c : QColor("#323841"));
    g.drawRoundedRect(box, 4, 4);
    centered(g, box, label, on ? QColor("#171b20") : QColor("#bdc4cf"));
}
void drawMeter(QPainter& g, QRect box, float peak) {
    g.fillRect(box, QColor("#101318"));
    int w = int(box.width() * std::clamp((20 * std::log10(peak + .0001f) + 48) / 48, 0.f, 1.f));
    g.fillRect(box.x(), box.y(), w, box.height(),
               peak >= .998f ? QColor("#fe687b") : QColor("#63dec1"));
}
} // namespace
QColor color(int i) {
    static const QColor colors[] = {"#5ee4bf", "#75b7ff", "#c7a0ff", "#ffac69",
                                    "#f78fae", "#e6d36d", "#80d8e8", "#a7d575"};
    return colors[unsigned(i) % 8];
}
QString clockText(Frame f) {
    return QString("%1:%2.%3")
        .arg(f / rate / 60, 2, 10, QChar('0'))
        .arg(f / rate % 60, 2, 10, QChar('0'))
        .arg(f % rate * 1000 / rate, 3, 10, QChar('0'));
}
Arrangement::Arrangement(Window& win) : w(win) {
    setMouseTracking(true);
    setMinimumHeight(130);
    setAttribute(Qt::WA_OpaquePaintEvent);
    horizontal = new QScrollBar(Qt::Horizontal, this);
    vertical = new QScrollBar(Qt::Vertical, this);
    for (auto* scroll : {horizontal, vertical})
        connect(scroll, &QScrollBar::valueChanged, this, [this] {
            invalid = true;
            update();
        });
}
int Arrangement::x(Frame frame) const {
    return sidebar + int(std::round(double(frame) / w.p.beat() * scale)) - horizontal->value();
}
Frame Arrangement::frameAt(int px, bool snap) const {
    auto f = Frame(std::round((px - sidebar + horizontal->value()) * w.p.beat() / scale));
    f = std::clamp(f, Frame(0), maxTime - w.p.bar());
    return snap ? w.snapped(f) : f;
}
int Arrangement::trackAt(int y) const {
    if (y < ruler)
        return -1;
    int p = y - ruler + vertical->value();
    if (expanded >= 0 && p >= (expanded + 1) * row) {
        p -= int(lanes.size()) * laneHeight;
        if (p < (expanded + 1) * row)
            return expanded;
    }
    return p / row;
}
void Arrangement::resizeEvent(QResizeEvent*) {
    horizontal->setGeometry(sidebar, height() - 10, width() - sidebar - 10, 10);
    vertical->setGeometry(width() - 10, ruler, 10, height() - ruler - 10);
    ranges();
}
void Arrangement::ranges() {
    invalid = true;
    rebuildLanes();
    Frame end =
        std::max({std::max(w.p.end(), w.p.automationEnd()) + w.p.bar() * 4, w.p.right + w.p.bar(),
                  w.engine.position.load() + w.p.bar() * 4, w.p.bar() * 32});
    horizontal->setPageStep(width() - sidebar);
    horizontal->setRange(0,
                         std::max(0, int(double(end) / w.p.beat() * scale) - width() + sidebar + 12));
    vertical->setPageStep(height() - ruler);
    vertical->setRange(0, std::max(0, int(w.p.tracks.size()) * row + int(lanes.size()) * laneHeight -
                                          height() + ruler + 12));
}
void Arrangement::fit() {
    scale =
        std::clamp((width() - sidebar - 26) * double(w.p.beat()) /
                       std::max({w.p.end(), w.p.automationEnd(), (lanes.empty() ? 8 : 1) * w.p.bar()}),
                   1., 240.);
    ranges();
    horizontal->setValue(0);
    vertical->setValue(0);
    update();
}
void Arrangement::zoom(double factor, int focal) {
    if (focal < sidebar)
        focal = width() / 2;
    auto f = frameAt(focal, false);
    scale = std::clamp(scale * factor, 1., 900.);
    ranges();
    horizontal->setValue(horizontal->value() + x(f) - focal);
    update();
}
void Arrangement::follow() {
    if (drag != None)
        return;
    auto pos = w.engine.position.load();
    if (x(pos) < sidebar || x(pos) > width() - 18) {
        ranges();
        horizontal->setValue(horizontal->value() + x(pos) - sidebar - 32);
    }
}
void Arrangement::drawBackground(QPainter& g) {
    auto& p = w.p;
    int W = width(), H = height();
    auto beat = p.beat();
    g.fillRect(rect(), QColor("#15191f"));
    g.fillRect(0, 0, sidebar, H, QColor("#20242b"));
    const int left = x(p.left), right = x(p.right);
    Frame first = frameAt(sidebar, false);
    g.save();
    g.setClipRect(sidebar, ruler, W - sidebar, H - ruler);
    for (int i = 0; i < int(p.tracks.size()); ++i) {
        int y = trackY(i);
        if (y + row < ruler || y > H)
            continue;
        g.fillRect(sidebar, y, W - sidebar, row,
                   i == w.sel.track ? QColor("#1c262c")
                                    : (i % 2 ? QColor("#181d24") : QColor("#161a20")));
        g.fillRect(sidebar, y + row - 1, W - sidebar, 1, QColor("#2b3038"));
    }
    auto step = scale < 6 ? 4 : 1;
    for (Frame i = first / beat / 4 * 4; x(i * beat) < W; i += step) {
        int px = x(i * beat);
        g.fillRect(px, ruler, 1, H, i % 4 == 0 ? QColor("#383e48") : QColor("#242a32"));
        if (scale > 66)
            g.fillRect(x(i * beat + beat / 2), ruler, 1, H, QColor("#20252d"));
    }
    if (p.loop)
        g.fillRect(left, ruler, right - left, H, QColor(80, 230, 190, 6));
    for (int i = 0; i < int(p.tracks.size()); ++i) {
        auto& t = p.tracks[i];
        int y = trackY(i);
        if (y + row <= ruler || y > H)
            continue;
        auto col = color(t.color);
        if (t.clips.empty() && i == w.sel.track && !w.take) {
            g.setFont(face(13));
            g.setPen(QColor("#83939e"));
            g.drawText(sidebar + 24, y, W - sidebar - 30, row, Qt::AlignVCenter,
                       t.mixChannel() ? "Double-click to edit routing"
                       : t.voice == Voice::Audio
                           ? "Drop audio here   /   Arm this track and press R to record"
                           : "Double-click to draw a pattern");
        }
        for (int j = 0; j < int(t.clips.size()); ++j) {
            auto& c = t.clips[j];
            int a = x(c.start), b = x(c.end());
            if (b < sidebar || a > W)
                continue;
            bool selected = i == w.sel.track && j == w.sel.clip;
            QRect r(a + 1, y + 5, std::max(2, b - a - 2), row - 10);
            g.save();
            g.setClipRect(r, Qt::IntersectClip);
            if (t.mute)
                g.setOpacity(.4);
            auto bg = col.darker(330);
            bg.setAlpha(238);
            g.fillRect(r, bg);
            g.fillRect(a, y + 5, r.width() + 2, 20, selected ? col.lighter(115) : col);
            g.setFont(face(11, true));
            g.setPen(QColor("#101822"));
            auto label = c.vocal ? "♫  " + c.name : c.name;
            if (c.sample && c.sample->takes)
                label = QString("%1 takes   ·   ").arg(c.sample->takes->edit.lanes.size()) + label;
            g.drawText(a + 7, y + 5, std::max(1, r.width() - 9), 20, Qt::AlignVCenter, label);
            g.setPen(col);
            int from = std::max(sidebar, r.left() + 1), to = std::min(W, r.right());
            if (c.sample) {
                float gain = amp(c.gain);
                for (int u = from; u < to; ++u) {
                    auto l = std::max(Frame(0), frameAt(u, false) - c.start);
                    auto k = std::min(c.length, std::max(l + 1, frameAt(u + 1, false) - c.start));
                    float m = c.sample->peak(c.offset + l, c.offset + k) * gain;
                    int h = int(22 * std::min(1.f, std::sqrt(m * 1.4f)));
                    g.drawLine(u, y + 50 - h, u, y + 50 + h);
                }
                g.setPen(QColor(255, 255, 255, 150));
                if (c.fadeIn)
                    g.drawLine(a, y + row - 6, x(c.start + c.fadeIn), y + 25);
                if (c.fadeOut)
                    g.drawLine(b, y + row - 6, x(c.end() - c.fadeOut), y + 25);
            } else {
                int lo = 127, hi = 0;
                for (auto& note : c.notes) {
                    lo = std::min(lo, note.pitch);
                    hi = std::max(hi, note.pitch);
                }
                for (auto& note : c.notes) {
                    Frame f = c.start + note.start - c.offset;
                    int top = y + 64 - (note.pitch - lo) * 31 / std::max(hi - lo, 1);
                    g.fillRect(x(f), top, std::max(2, x(f + note.length) - x(f) - 1), 4, col);
                }
            }
            if (selected) {
                g.setPen(QPen(Qt::white, 2));
                g.setBrush(Qt::NoBrush);
                g.drawRect(r.adjusted(1, 1, -1, -1));
            }
            g.restore();
        }
    }
    g.restore();
    g.save();
    g.setClipRect(0, ruler, sidebar, H - ruler);
    g.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < int(p.tracks.size()); ++i) {
        int y = trackY(i);
        if (y + row <= ruler || y > H)
            continue;
        auto& t = p.tracks[i];
        auto col = color(t.color);
        g.fillRect(0, y, sidebar, row - 1, i == w.sel.track ? QColor("#2b333c") : QColor("#20252c"));
        g.fillRect(0, y, 4, row - 1, col);
        g.fillRect(0, y + row - 1, sidebar, 1, QColor("#11151b"));
        g.setFont(face(11, true, true));
        g.setPen(col);
        g.drawText(14, y + 20, QString("%1").arg(i + 1, 2, 10, QChar('0')));
        g.setFont(face(14, true));
        g.setPen(QColor("#edf1f6"));
        g.drawText(40, y + 20, g.fontMetrics().elidedText(t.name, Qt::ElideRight, 132));
        if (expanded == i)
            g.fillRect(174, y + 5, 26, 21, QColor("#3b5052"));
        g.drawPixmap(
            177, y + 6,
            symbol("automation", t.hasAutomation() || expanded == i ? color(0) : QColor("#84909e"))
                .pixmap(20, 20));
        if (!t.mixChannel())
            g.drawPixmap(sidebar - 33, y + 6,
                         symbol(t.voice == Voice::Audio ? "wave" : "keys", col).pixmap(20, 20));
        g.setFont(face(11, true));
        button(g, {14, y + 30, 25, 21}, "M", t.mute, QColor("#ffc372"));
        button(g, {43, y + 30, 25, 21}, "S", t.solo, QColor("#81d0ff"));
        if (t.voice == Voice::Audio) {
            button(g, {72, y + 30, 25, 21}, "R", t.armed, QColor("#ff6476"));
            button(g, {101, y + 30, 42, 21}, "MON", t.monitor, color(0));
        } else if (t.mixChannel()) {
            g.setPen(col);
            g.drawText(76, y + 45, t.voice == Voice::Bus ? "BUS" : "RETURN");
        }
    }
    g.restore();
    drawLanes(g);
    g.fillRect(0, 0, W, ruler, QColor("#20252d"));
    g.fillRect(0, ruler - 1, W, 1, QColor("#0f1216"));
    g.setFont(face(11, true));
    g.setPen(QColor("#a6afbf"));
    g.drawText(15, 25, QString("TRACKS   %1").arg(p.tracks.size()));
    g.drawText(169, 25, "4 / 4");
    g.fillRect(sidebar - 1, 0, 1, H, QColor("#0e1116"));
    g.setClipRect(sidebar, 0, W - sidebar, H);
    g.setFont(face(11, true, true));
    int stride = scale < 3 ? 16 : scale < 7 ? 4 : scale < 13 ? 2 : 1;
    for (Frame i = first / beat / 4 * 4; x(i * beat) < W; i += step) {
        int px = x(i * beat);
        bool major = i % (4 * stride) == 0;
        if (major) {
            g.setPen(QColor("#c0cad6"));
            g.drawText(px + 5, 26, QString::number(i / 4 + 1));
        }
        g.fillRect(px, major ? 16 : 31, 1, major ? 23 : 8, QColor(major ? "#525c6b" : "#393f4c"));
    }
    g.fillRect(left, 2, right - left, 6, p.loop ? color(0) : QColor("#445360"));
}
// During transport, only meters, the playhead and the live take change.
// Reuse the painted waveform layer and invalidate small rectangles.
void Arrangement::tick() {
    int current = x(w.engine.position);
    if (invalid || w.take) {
        update();
        return;
    }
    update(previous - 6, 0, 14, height());
    update(current - 6, 0, 14, height());
    update(162, ruler, 61, height() - ruler);
    for (int i = 0; i < int(w.p.tracks.size()); ++i)
        if (w.p.tracks[i].volume.active())
            update(10, trackY(i) + 28, 215, 46);
    for (int k = 0; k < int(lanes.size()); ++k)
        update(10, laneY(k) + 33, 212, 30);
}
void Arrangement::paintEvent(QPaintEvent*) {
    if (invalid || background.devicePixelRatio() != devicePixelRatioF()) {
        auto pixels = size() * devicePixelRatioF();
        if (pixels != background.size())
            background = QPixmap(pixels);
        background.setDevicePixelRatio(devicePixelRatioF());
        QPainter raster(&background);
        drawBackground(raster);
        invalid = false;
    }
    QPainter g(this);
    g.drawPixmap(0, 0, background);
    int W = width(), H = height();
    g.setClipRect(0, ruler, sidebar, H - ruler);
    auto pos = w.engine.position.load();
    g.setFont(face(11, false, true));
    for (int i = 0; i < int(w.p.tracks.size()); ++i) {
        int y = trackY(i);
        if (y + row <= ruler || y >= H)
            continue;
        auto& t = w.p.tracks[i];
        float db = t.volume.at(pos, t.db);
        g.setPen(t.volume.active() ? color(0) : QColor("#c2cbd6"));
        g.drawText(144, y + 29, 79, 22, Qt::AlignVCenter | Qt::AlignRight,
                   db <= -60 ? "−∞ dB" : QString::number(db, 'f', 1) + " dB");
        g.fillRect(14, y + 63, 137, 4, QColor("#11161b"));
        int edge = int((db + 60) / 72 * 137);
        g.fillRect(14, y + 63, edge, 4, color(t.color).darker(135));
        g.fillRect(12 + edge, y + 59, 5, 12, QColor("#dadee7"));
        drawMeter(g, {162, y + 62, 61, 6}, w.peaks[i]);
    }
    drawLaneValues(g);
    if (w.take) {
        g.setClipRect(sidebar, ruler, W - sidebar, H - ruler);
        for (int i = 0; i < int(w.p.tracks.size()); ++i) {
            if (!w.take->includes(i))
                continue;
            int y = trackY(i);
            int a = std::max(sidebar, x(w.take->start)), b = x(pos);
            g.fillRect(a, y + 5, b - a, row - 10, QColor(250, 75, 96, 115));
            g.setPen(Qt::white);
            auto frames = w.take->frames.load();
            auto text = w.take->cycle ? QString("Take %1    ·    ").arg(1 + frames / w.take->cycle)
                                      : "Recording  ";
            g.drawText(a + 10, y + row / 2, text + clockText(frames));
        }
    }
    g.setClipRect(sidebar, 0, W - sidebar, H);
    int px = x(pos);
    previous = px;
    QColor line = w.take ? QColor("#ff6476") : QColor("#f8fafc");
    g.fillRect(px, 10, 1, H, line);
    g.setBrush(line);
    g.setPen(Qt::NoPen);
    g.drawPolygon(QPolygon({{px - 5, 10}, {px + 6, 10}, {px + 6, 16}, {px, 22}, {px - 5, 16}}));
}
void Arrangement::mousePressEvent(QMouseEvent* e) {
    if (w.take)
        return;
    int mx = e->x(), my = e->y(), i = trackAt(my);
    auto& p = w.p;
    if (my < ruler) {
        if (mx < sidebar)
            return;
        anchor = frameAt(mx);
        if (my < 11 || e->modifiers() & Qt::ShiftModifier) {
            drag = Loop;
            w.remember();
            changed = true;
        } else {
            drag = Seek;
            w.seek(anchor);
        }
        return;
    }
    if (i < 0 || i >= int(p.tracks.size()))
        return;
    if (int lane = laneAt(my); lane >= 0) {
        pressLane(lane, e);
        return;
    }
    auto& t = p.tracks[i];
    int y = my - trackY(i);
    if (mx < sidebar) {
        if (mx >= 172 && mx <= 202 && y <= 28 && e->button() == Qt::LeftButton) {
            showAutomation(i);
            return;
        }
        w.select(i);
        if (e->button() == Qt::RightButton) {
            w.trackMenu(i, e->globalPos());
            return;
        }
        if (y >= 30 && y < 52 && mx >= 14 && mx < 144) {
            w.remember();
            if (mx < 41)
                t.mute = !t.mute;
            else if (mx < 70)
                t.solo = !t.solo;
            else if (t.voice == Voice::Audio) {
                if (mx < 99) {
                    t.armed = !t.armed;
                } else {
                    if (!w.device.captureActive())
                        w.configure();
                    if (w.device.captureActive()) {
                        int needed = t.inputsNeeded();
                        if (!t.monitor && needed > w.config.channels)
                            w.message("Choose an enabled input channel before monitoring");
                        else
                            t.monitor = !t.monitor;
                    }
                }
            }
            w.modified(true);
        } else if (y >= 55 && mx < 157) {
            drag = Volume;
            w.remember();
            changed = true;
            mouseMoveEvent(e);
        }
        return;
    }
    Frame f = frameAt(mx, false);
    int index = -1;
    for (int j = int(t.clips.size()) - 1; j >= 0; --j) {
        auto& c = t.clips[j];
        if (c.start <= f && f < c.end()) {
            index = j;
            break;
        }
    }
    w.select(i, index);
    if (index < 0) {
        w.seek(frameAt(mx));
        return;
    }
    if (e->button() == Qt::RightButton) {
        w.clipMenu(e->globalPos());
        return;
    }
    auto& c = t.clips[index];
    original = c;
    anchor = f;
    drag = (mx - x(c.start) < 6) ? TrimLeft : (x(c.end()) - mx <= 6) ? TrimRight : Move;
}
void Arrangement::mouseMoveEvent(QMouseEvent* e) {
    if (w.take)
        return;
    int mx = e->x();
    if (drag == Point) {
        movePoint(e);
        return;
    }
    if (drag == None) {
        if (int lane = laneAt(e->y()); lane >= 0) {
            setCursor(mx < sidebar                   ? Qt::PointingHandCursor
                      : pointAt(lane, e->pos()) >= 0 ? Qt::SizeAllCursor
                                                     : Qt::CrossCursor);
            return;
        }
        int i = trackAt(e->y());
        bool trim = false;
        if (mx >= sidebar && i >= 0 && i < int(w.p.tracks.size()))
            for (auto& c : w.p.tracks[i].clips) {
                if (std::abs(mx - x(c.start)) < 6 || std::abs(mx - x(c.end())) < 6)
                    trim = true;
            }
        setCursor(trim ? Qt::SizeHorCursor : Qt::ArrowCursor);
        return;
    }
    if (drag == Seek) {
        w.seek(frameAt(mx));
        return;
    }
    if (drag == Volume)
        w.track().db = std::clamp((mx - 14) * 72.f / 137 - 60, -60.f, 12.f);
    else if (drag == Loop) {
        auto f = frameAt(mx);
        w.p.left = std::min(f, anchor);
        w.p.right = std::max({f, anchor, w.p.left + w.p.beat() / 4});
        w.p.loop = true;
    } else if (auto* c = w.clip()) {
        if (std::abs(mx - x(anchor)) < 3 && !changed)
            return;
        if (!changed) {
            w.remember();
            changed = true;
        }
        if (drag == Move)
            c->start =
                std::min(maxTime - c->length, w.snapped(original.start + frameAt(mx, false) - anchor));
        else if (drag == TrimLeft) {
            c->start = std::clamp(frameAt(mx), std::max(Frame(0), original.start - original.offset),
                                  original.end() - 1);
            c->offset = original.offset + c->start - original.start;
            c->length = original.end() - c->start;
        } else {
            auto limit = c->sample ? c->sample->frames() - c->offset : maxTime - c->start;
            c->length =
                std::clamp(frameAt(mx) - c->start, Frame(1), std::min(limit, maxTime - c->start));
        }
    }
    w.modified();
}
void Arrangement::mouseReleaseEvent(QMouseEvent*) {
    if (drag == Point) {
        resetEditing();
        w.refresh(false);
        return;
    }
    if (changed)
        w.refresh();
    changed = false;
    drag = None;
    original = Clip{};
}
void Arrangement::mouseDoubleClickEvent(QMouseEvent* e) {
    if (w.take)
        return;
    drag = None;
    changed = false;
    int i = trackAt(e->y());
    if (i < 0 || i >= int(w.p.tracks.size()))
        return;
    if (int lane = laneAt(e->y()); lane >= 0) {
        if (e->x() >= sidebar && e->button() == Qt::LeftButton)
            editPoint(lane, e->pos());
        return;
    }
    if (e->x() < sidebar) {
        if (e->y() - trackY(i) > 29 || (e->x() >= 172 && e->x() <= 202))
            return;
        auto name =
            QInputDialog::getText(this, "Track name", "Name", QLineEdit::Normal, w.track().name);
        if (!name.trimmed().isEmpty()) {
            w.remember();
            w.track().name = name;
            w.modified(true);
        }
    } else if (w.track().mixChannel()) {
        w.editRouting(i);
    } else if (w.track().instrument()) {
        if (!w.clip())
            w.newPattern();
        w.tabs->setCurrentIndex(1);
    } else if (w.clip() && w.clip()->sample && w.clip()->sample->takes)
        w.editComp();
    else if (!w.clip())
        w.importAudio();
}
void Arrangement::wheelEvent(QWheelEvent* e) {
    int delta = e->angleDelta().y();
    if (e->modifiers() & Qt::ControlModifier)
        zoom(delta > 0 ? 1.2 : 1 / 1.2, e->position().x());
    else if (e->modifiers() & Qt::ShiftModifier || e->angleDelta().x())
        horizontal->setValue(horizontal->value() - (delta ? delta : e->angleDelta().x()));
    else
        vertical->setValue(vertical->value() - delta / 3);
}
} // namespace fw
namespace fw {
namespace {
constexpr int keyWidth = 54;
constexpr int keyHeight = 13;
} // namespace
Roll::Roll(Window& win) : w(win) {
    if (auto* c = w.clip(); c && !c->notes.empty()) {
        int min = 127;
        for (auto& n : c->notes)
            min = std::min(min, n.pitch);
        bottom = std::max(0, min - 2);
    } else if (w.track().voice == Voice::Kit || w.track().voice == Voice::Drums)
        bottom = 34;
    setToolTip("Click to place or remove a note. Right-click a note for length and velocity. Scroll to "
               "change octaves.");
}
void Roll::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.fillRect(rect(), QColor("#151a21"));
    auto* c = w.clip();
    if (!c || c->sample)
        return;
    int H = height(), W = width();
    g.setFont(face(10, true, true));
    for (int i = bottom; i < 128; ++i) {
        int y = H - (i - bottom + 1) * keyHeight;
        if (y < -keyHeight)
            break;
        int n = i % 12;
        bool black = n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
        g.fillRect(keyWidth, y, W, keyHeight - 1, QColor(black ? "#171c22" : "#20252d"));
        g.fillRect(0, y, keyWidth - 1, keyHeight - 1, QColor(black ? "#353e4c" : "#bfcbd7"));
        if (!n)
            centered(g, {0, y, keyWidth, keyHeight}, "C" + QString::number(i / 12 - 1),
                     QColor("#202832"));
    }
    auto x = [&](Frame f) { return keyWidth + int(double(f) / c->length * (W - keyWidth)); };
    Frame step = w.grid() == 1 ? w.p.beat() / 4 : w.grid();
    while (step * 500 < c->length)
        step *= 2;
    for (Frame i = 0; i < c->length; i += step)
        g.fillRect(x(i), 0, 1, H, QColor(i % w.p.beat() == 0 ? "#4a5563" : "#303742"));
    g.setClipRect(keyWidth, 0, W - keyWidth, H);
    for (auto& n : c->notes) {
        if (n.start + n.length < c->offset || n.start > c->offset + c->length)
            continue;
        int y = H - (n.pitch - bottom + 1) * keyHeight;
        int a = x(std::max(Frame(0), n.start - c->offset));
        int b = x(std::min(c->length, n.start + n.length - c->offset));
        g.fillRect(a, y, std::max(2, b - a - 1), keyHeight - 2,
                   color(w.track().color).darker(int(155 - 55 * n.velocity)));
    }
    Frame pos = w.engine.position.load() - c->start;
    if (pos >= 0 && pos < c->length)
        g.fillRect(x(pos), 0, 1, H, Qt::white);
}
void Roll::mousePressEvent(QMouseEvent* e) {
    if (e->x() < keyWidth || w.take)
        return;
    auto* c = w.clip();
    if (!c || c->sample)
        return;
    int pitch = bottom + (height() - 1 - e->y()) / keyHeight;
    if (pitch > 127)
        return;
    Frame t = c->offset + Frame(double(e->x() - keyWidth) / (width() - keyWidth) * c->length);
    for (auto it = c->notes.begin(); it != c->notes.end(); ++it) {
        if (it->pitch != pitch || it->start > t || it->start + it->length <= t)
            continue;
        if (e->button() == Qt::RightButton) {
            QMenu menu;
            for (int length : {1, 2, 4, 8, 16}) {
                menu.addAction("Length   1/" + QString::number(length), [&, length] {
                    w.remember();
                    it->length = w.p.bar() / length;
                    w.modified();
                });
            }
            menu.addSeparator();
            for (int v : {25, 50, 75, 100})
                menu.addAction("Velocity   " + QString::number(v) + "%", [&, v] {
                    w.remember();
                    it->velocity = v * .01f;
                    w.modified();
                });
            menu.exec(e->globalPos());
        } else {
            w.remember();
            c->notes.erase(it);
            w.modified();
        }
        update();
        return;
    }
    Frame step = w.grid();
    w.remember();
    c->notes.push_back(
        {c->offset + (t - c->offset) / step * step, step == 1 ? w.p.beat() / 2 : step, pitch, .82f});
    w.modified();
    update();
}
void Roll::wheelEvent(QWheelEvent* e) {
    bottom = std::clamp(bottom + (e->angleDelta().y() > 0 ? 3 : -3), 0, 119);
    update();
}
} // namespace fw
