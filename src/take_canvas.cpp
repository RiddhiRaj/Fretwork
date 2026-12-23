#include "take_canvas.h"
#include "window.h"
#include <QtWidgets>

namespace fw {
TakeCanvas::TakeCanvas(const CompEdit& e, const Clip& c, Frame beat)
    : edit(e), first(c.offset), last(first + c.length), origin(c.start - c.offset), beat(beat),
      left(first), span(c.length), position(first) {
    setObjectName("takeCanvas");
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(680, top + 2 * row + 10);
    setAttribute(Qt::WA_OpaquePaintEvent);
    horizontal = new QScrollBar(Qt::Horizontal, this);
    horizontal->setRange(0, 0);
    vertical = new QScrollBar(Qt::Vertical, this);
    connect(horizontal, &QScrollBar::valueChanged, this, [this](int v) {
        left = first + v;
        refresh();
    });
    connect(vertical, &QScrollBar::valueChanged, this, [this] { refresh(); });
}
int TakeCanvas::x(Frame f) const {
    return sidebar +
           int(std::clamp(std::round(double(f - left) * (width() - sidebar - 10) / span), -1e8, 1e8));
}
Frame TakeCanvas::at(int px, bool snap) const {
    Frame f = left + std::llround(double(px - sidebar) * span / (width() - sidebar - 10));
    if (snap && grid)
        f = ((f + origin + grid / 2) / grid) * grid - origin;
    return std::clamp(f, first, last);
}
int TakeCanvas::laneAt(int y) const {
    if (y < top || y >= height() - 10)
        return -1;
    int i = (y - top + vertical->value()) / row;
    return i < int(edit.lanes.size()) ? i : -1;
}
int TakeCanvas::hitBoundary(QPoint p) const {
    if (p.x() < sidebar || p.y() < ruler || p.y() >= top)
        return -1;
    for (int i = 1; i < int(edit.parts.size()); ++i)
        if (edit.parts[i - 1].end == edit.parts[i].begin && first < edit.parts[i].begin &&
            edit.parts[i].begin < last && std::abs(p.x() - x(edit.parts[i].begin)) < 7)
            return i;
    return -1;
}
void TakeCanvas::refresh() {
    background = {};
    vertical->setRange(0, std::max(0, int(edit.lanes.size()) * row - (height() - top - 10)));
    horizontal->setVisible(horizontal->maximum() > 0);
    vertical->setVisible(vertical->maximum() > 0);
    update();
}
void TakeCanvas::resizeEvent(QResizeEvent*) {
    horizontal->setGeometry(sidebar, height() - 10, width() - sidebar - 10, 10);
    vertical->setGeometry(width() - 10, top, 10, height() - top - 10);
    vertical->setPageStep(height() - top - 10);
    vertical->setSingleStep(row);
    refresh();
}
void TakeCanvas::revealLast() {
    vertical->setValue(vertical->maximum());
}
void TakeCanvas::zoom(double factor, int focus) {
    if (focus < sidebar)
        focus = (sidebar + width() - 10) / 2;
    auto target = at(focus, false);
    span = std::clamp<Frame>(std::llround(span / factor), std::min(last - first, Frame(rate / 20)),
                             last - first);
    auto offset = std::llround(double(focus - sidebar) * span / (width() - sidebar - 10));
    left = std::clamp<Frame>(target - offset, first, last - span);
    horizontal->setRange(0, int(last - first - span));
    horizontal->setPageStep(span);
    horizontal->setSingleStep(std::max(Frame(1), span / 20));
    horizontal->setValue(int(left - first));
    refresh();
}
void TakeCanvas::tick(Frame cursor) {
    if (cursor == position)
        return;
    if (dragging < 0 && position >= left && position < left + span &&
        (cursor < left || cursor >= left + span))
        horizontal->setValue(int(cursor - first - span / 10));
    update(x(position) - 6, 0, 13, height());
    position = cursor;
    update(x(position) - 6, 0, 13, height());
}
void TakeCanvas::wheelEvent(QWheelEvent* ev) {
    auto delta = ev->angleDelta();
    if (ev->modifiers() & Qt::ControlModifier)
        zoom(std::pow(1.4, delta.y() / 120.), ev->position().x());
    else if (ev->modifiers() & Qt::ShiftModifier || delta.x())
        horizontal->setValue(horizontal->value() -
                             int(span * (delta.x() ? delta.x() : delta.y()) / 1200.));
    else
        vertical->setValue(vertical->value() - delta.y() * row / 120);
    ev->accept();
}

void TakeCanvas::paintEvent(QPaintEvent*) {
    if (background.isNull() || background.devicePixelRatioF() != devicePixelRatioF()) {
        background = QPixmap(size() * devicePixelRatioF());
        background.setDevicePixelRatio(devicePixelRatioF());
        background.fill("#161a20");
        QPainter g(&background);
        draw(g);
    }
    QPainter p(this);
    p.drawPixmap(0, 0, background);
    p.setClipRect(sidebar, 0, width() - sidebar - 10, height() - 10);
    if (loopEnd > loopStart) {
        int a = x(loopStart), b = x(loopEnd);
        p.fillRect(a, 0, std::max(1, b - a), ruler, QColor(94, 228, 191, 36));
        p.fillRect(a, 0, std::max(1, b - a), 4, color(0));
        for (int px : {a, b})
            p.fillRect(px - 1, 0, 2, ruler, color(0));
    }
    if (dragging >= 0) {
        int a = x(std::min(anchor, tip)), b = x(std::max(anchor, tip));
        auto accent = color(dragging);
        p.fillRect(a, ruler, b - a, height() - ruler,
                   QColor(accent.red(), accent.green(), accent.blue(), 43));
        p.setPen(QPen(accent, 2));
        p.save();
        p.setClipRect(sidebar, top, width() - sidebar - 10, height() - top - 10);
        p.drawRect(a, top + dragging * row - vertical->value() + 5, std::max(1, b - a), row - 10);
        p.restore();
        p.drawLine(x(tip), ruler, x(tip), height());
    }
    int px = x(position);
    if (px >= sidebar && px < width() - 10) {
        p.setPen(QColor("#f4faf9"));
        p.drawLine(px, 0, px, height() - 10);
        p.setBrush(QColor("#f4faf9"));
        p.drawPolygon(QPolygon({{px - 4, 0}, {px + 4, 0}, {px, 7}}));
    }
}
void TakeCanvas::draw(QPainter& p) {
    const int w = width() - 10;
    auto font = [&](int px, bool bold = true) {
        QFont f = this->font();
        f.setPixelSize(px);
        f.setBold(bold);
        p.setFont(f);
    };
    auto text = [&](QRect box, QString s, QColor ink, int align = Qt::AlignVCenter | Qt::AlignLeft) {
        p.setPen(ink);
        p.drawText(box, align, s);
    };
    auto wave = [&](int lane, Frame a, Frame b, int y, int h, QColor ink) {
        const auto& t = edit.lanes[lane];
        int l = std::max(sidebar, x(a)), r = std::min(w, x(b));
        p.setPen(ink);
        for (int u = l; u < r; ++u) {
            Frame from = std::clamp(at(u, false), a, b - 1);
            Frame to = std::clamp(at(u + 1, false), from + 1, b);
            float peak = t.source->peak(t.sourceAt(from), t.sourceAt(to));
            int dy = qRound(h * std::sqrt(std::min(1.f, peak * 1.75f)));
            p.drawLine(u, y - dy, u, y + dy);
        }
    };
    auto fill = [&](Frame a, Frame b, int y, int h, QColor c) {
        int l = std::max(sidebar, x(a)), r = std::min(w, x(b));
        if (r > l)
            p.fillRect(l, y, r - l, h, c);
    };
    font(11);
    p.fillRect(0, 0, w, ruler, QColor("#232a33"));
    text({16, 0, 150, ruler}, "BAR  /  BEAT", "#a3b3c5");
    p.fillRect(0, ruler, sidebar - 1, top - ruler - 3, QColor("#213133"));
    font(15);
    text({17, ruler + 13, 150, 24}, "Comp", color(0));
    font(12, false);
    auto visibleParts = std::count_if(edit.parts.begin(), edit.parts.end(), [&](auto& part) {
        return part.begin < last && part.end > first;
    });
    text({17, ruler + 41, 150, 21},
         visibleParts == 1 ? "1 section" : QString("%1 sections").arg(visibleParts), "#adbfca");
    font(11);
    text({17, ruler + 64, 150, 22},
         listening < 0 ? "PLAYBACK" : "PREVIEW TAKE " + QString::number(listening + 1),
         listening < 0 ? color(0) : color(listening));
    p.save();
    p.setClipRect(0, top, w, height() - top - 10);
    int visible = vertical->value() / row;
    int bottom = std::min(int(edit.lanes.size()), visible + (height() - top) / row + 2);
    for (int i = visible; i < bottom; ++i) {
        auto& lane = edit.lanes[i];
        int y = top + i * row - vertical->value();
        auto col = color(i);
        bool active = listening == i;
        p.fillRect(0, y, sidebar - 1, row - 2, QColor(active ? "#323d48" : "#242a32"));
        p.fillRect(0, y, 4, row - 2, col);
        font(12);
        text({15, y + 10, 25, 20}, QString("%1").arg(i + 1, 2, 10, QChar('0')), col);
        font(14);
        text({43, y + 10, 133, 20}, p.fontMetrics().elidedText(lane.name, Qt::ElideRight, 130),
             "#e1e7ee");
        font(11, false);
        bool partial = lane.begin > first || lane.end < last;
        text({15, y + 30, 164, 20},
             clockText(lane.end - lane.begin) + (partial ? "    ·    Partial" : ""), "#99a8bb");
        font(12);
        auto button = [&](int x0, int size, QString label, bool on) {
            QRect box(x0, y + 55, size, 27);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(on ? col : QColor("#353e49"));
            p.drawRoundedRect(box, 4, 4);
            p.setRenderHint(QPainter::Antialiasing, false);
            text(box, label, on ? "#182229" : "#dae2eb", Qt::AlignCenter);
        };
        button(15, 76, active ? "Playing" : "Listen", active);
        button(98, 70, "Use", false);
        p.fillRect(sidebar, y, w - sidebar, row - 2, QColor("#11151a"));
        fill(lane.begin, lane.end, y + 3, row - 8, QColor(active ? "#303a44" : "#202731"));
        wave(i, lane.begin, lane.end, y + row / 2, 34, active ? col : col.darker(195));
    }
    p.restore();
    p.setClipRect(sidebar, 0, w - sidebar, height() - 10);
    int stride = 1;
    while (span / double(beat * stride) > (w - sidebar) / 46.)
        stride *= 2;
    for (Frame t = (left + origin) / (beat * stride) * (beat * stride); t < left + origin + span;
         t += beat * stride) {
        int px = x(t - origin);
        bool bar = t % (beat * 4) == 0;
        p.setPen(QColor(bar ? "#47515e" : "#303742"));
        p.drawLine(px, ruler, px, height());
        font(11);
        text({px + 7, 0, 55, ruler}, QString("%1.%2").arg(t / beat / 4 + 1).arg(t / beat % 4 + 1),
             bar ? "#e0e7ef" : "#97a4b7");
    }
    int y = ruler + 4, h = top - ruler - 11;
    for (auto& part : edit.parts) {
        if (part.end <= left || part.begin >= left + span)
            continue;
        int lane = part.lane;
        auto col = color(lane);
        int a = std::max(sidebar, x(part.begin)), b = std::min(w, x(part.end));
        fill(part.begin, part.end, y, h, col.darker(345));
        fill(part.begin, part.end, y, 21, col);
        font(11);
        if (b - a > 26)
            text({a + 6, y, b - a - 9, 21},
                 p.fontMetrics().elidedText(QString("%1   %2").arg(lane + 1).arg(edit.lanes[lane].name),
                                            Qt::ElideRight, b - a - 10),
                 "#101922");
        wave(lane, part.begin, part.end, y + 55, 30, col);
        if (lane >= visible && lane < bottom) {
            p.save();
            p.setClipRect(sidebar, top, w - sidebar, height() - top - 10);
            int ly = top + lane * row - vertical->value();
            fill(part.begin, part.end, ly + 3, row - 8, col.darker(350));
            wave(lane, part.begin, part.end, ly + row / 2, 34, col);
            if (b > a) {
                p.setPen(col);
                p.setBrush(Qt::NoBrush);
                p.drawRect(a, ly + 3, b - a - 1, row - 9);
            }
            p.restore();
        }
    }
    for (size_t i = 1; i < edit.parts.size(); ++i) {
        auto& part = edit.parts[i];
        if (part.begin != edit.parts[i - 1].end || part.begin <= first || part.begin >= last)
            continue;
        int px = x(part.begin);
        if (px < sidebar || px > w)
            continue;
        p.fillRect(px - 1, y, 2, h, QColor("#d9e5ee"));
        p.fillRect(px - 5, y + 36, 10, 20, QColor("#e2edf3"));
        p.fillRect(px - 1, y + 41, 2, 10, QColor("#364053"));
    }
}

void TakeCanvas::mousePressEvent(QMouseEvent* ev) {
    if (ev->button() != Qt::LeftButton || ev->y() >= height() - 10)
        return;
    int lane = laneAt(ev->y());
    if (ev->x() < sidebar) {
        if (lane < 0)
            return;
        int local = (ev->y() - top + vertical->value()) % row;
        if (local >= 55 && local <= 82) {
            if (ev->x() >= 15 && ev->x() < 91)
                listen(lane);
            if (ev->x() >= 98 && ev->x() < 168)
                choose(lane, first, last);
        }
        return;
    }
    boundary = hitBoundary(ev->pos());
    if (boundary >= 0)
        lane = edit.parts[boundary].lane;
    if (lane < 0) {
        seek(std::min(at(ev->x(), false), last - 1));
        return;
    }
    if (edit.lanes[lane].end <= first || edit.lanes[lane].begin >= last)
        return;
    pressX = ev->x();
    dragging = lane;
    anchor = tip =
        boundary < 0 ? at(pressX, !(ev->modifiers() & Qt::AltModifier)) : edit.parts[boundary].begin;
}
void TakeCanvas::mouseMoveEvent(QMouseEvent* ev) {
    if (dragging < 0) {
        if (hitBoundary(ev->pos()) >= 0)
            setCursor(Qt::SizeHorCursor);
        else if (laneAt(ev->y()) >= 0)
            setCursor(ev->x() < sidebar ? Qt::PointingHandCursor : Qt::CrossCursor);
        else
            setCursor(Qt::ArrowCursor);
        return;
    }
    tip = at(ev->x(), !(ev->modifiers() & Qt::AltModifier));
    if (boundary >= 0) {
        auto& prior = edit.parts[boundary - 1];
        auto& next = edit.parts[boundary];
        tip = std::clamp(tip, std::max({first, prior.begin, edit.lanes[next.lane].begin}),
                         std::min({last, next.end, edit.lanes[prior.lane].end}));
        dragging = tip < anchor ? next.lane : prior.lane;
    } else {
        auto& lane = edit.lanes[dragging];
        tip = std::clamp(tip, std::max(first, lane.begin), std::min(last, lane.end));
    }
    update();
}
void TakeCanvas::mouseReleaseEvent(QMouseEvent* ev) {
    if (dragging < 0)
        return;
    mouseMoveEvent(ev);
    int lane = dragging;
    dragging = boundary = -1;
    if (std::abs(pressX - ev->x()) < 3)
        seek(std::min(at(ev->x(), false), last - 1));
    else if (anchor != tip)
        choose(lane, std::min(anchor, tip), std::max(anchor, tip));
    update();
}
void TakeCanvas::mouseDoubleClickEvent(QMouseEvent* ev) {
    auto lane = laneAt(ev->y());
    if (lane >= 0 && ev->x() < sidebar && (ev->y() - top + vertical->value()) % row < 50)
        rename(lane);
}
} // namespace fw
