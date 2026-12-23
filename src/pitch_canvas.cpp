#include "pitch_canvas.h"
#include <QtWidgets>

namespace fw {
PitchCanvas::PitchCanvas(const Clip& c, VocalEdit& e, QScrollBar& s) : clip(c), edit(e), scroll(s) {
    setObjectName("pitchCanvas");
    setMinimumSize(500, 278);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(&scroll, &QScrollBar::valueChanged, this, [this](int pos) { pan(first() + pos / 10.); });
}
double PitchCanvas::first() const {
    return double(clip.offset - edit.offset) / pitchHop;
}
double PitchCanvas::duration() const {
    return double(clip.length) / pitchHop;
}
double PitchCanvas::x(double hop) const {
    return gutter + (hop - left) * (width() - gutter) / span;
}
double PitchCanvas::y(double pitch) const {
    return ruler + (high - pitch + .5) * pitchHeight();
}
double PitchCanvas::hopAt(double px) const {
    return left + (px - gutter) * span / (width() - gutter);
}
QRectF PitchCanvas::bounds(int i) const {
    auto& n = edit.notes[i];
    auto h = std::max(6., pitchHeight() * .84);
    return {x(n.begin) + 1, y(vocalTarget(edit, n)) - h / 2, std::max(3., x(n.end) - x(n.begin) - 2),
            h};
}
void PitchCanvas::refresh() {
    grid = {};
    update();
}
void PitchCanvas::pan(double at) {
    left = std::clamp(at, first(), first() + std::max(0., duration() - span));
    QSignalBlocker b(&scroll);
    scroll.setRange(0, qRound((duration() - span) * 10));
    scroll.setPageStep(qRound(span * 10));
    scroll.setSingleStep(std::max(1, qRound(span * .25)));
    scroll.setValue(qRound((left - first()) * 10));
    refresh();
}
void PitchCanvas::zoom(double scale, int focus) {
    if (focus < gutter)
        focus = (width() + gutter) / 2;
    auto old = hopAt(focus);
    span = std::min(duration(), std::max(25., span / scale));
    pan(left + old - hopAt(focus));
}
void PitchCanvas::fit(bool opening) {
    int lo = 110, hi = 0;
    double firstNote = first() + duration();
    for (auto& n : edit.notes)
        if (n.end > first() && n.begin < first() + duration()) {
            firstNote = std::min(firstNote, double(n.begin));
            float p = vocalTarget(edit, n);
            lo = std::min(lo, int(std::floor(std::min(n.center, p))));
            hi = std::max(hi, int(std::ceil(std::max(n.center, p))));
        }
    if (hi < lo)
        hi = lo = 60;
    rows = std::clamp(hi - lo + 5, 15, 40);
    high = std::clamp((hi + lo + rows) / 2, rows + 10, 112);
    span = opening ? std::min(1200., duration()) : duration();
    pan(opening ? firstNote - 60 : first());
}
void PitchCanvas::tick(Frame position) {
    if (playhead == position)
        return;
    auto here = first() + double(position - clip.start) / pitchHop;
    auto previous = first() + double(playhead - clip.start) / pitchHop;
    if (span < duration() && previous >= left && previous < left + span &&
        (here >= left + span || here < left))
        pan(here - span * .1);
    playhead = position;
    update();
}
void PitchCanvas::resizeEvent(QResizeEvent*) {
    refresh();
}
void PitchCanvas::paintEvent(QPaintEvent*) {
    if (grid.isNull()) {
        grid = QPixmap(size() * devicePixelRatioF());
        grid.setDevicePixelRatio(devicePixelRatioF());
        grid.fill("#171b22");
        QPainter bg(&grid);
        draw(bg);
    }
    QPainter p(this);
    p.drawPixmap(0, 0, grid);
    const double px = x(first() + double(playhead - clip.start) / pitchHop);
    if (px >= gutter && px <= width()) {
        p.setPen(QColor("#ecfaf8"));
        p.drawLine(qRound(px), 0, qRound(px), height());
        p.setBrush(QColor("#ecfaf8"));
        p.drawPolygon(QPolygon({{qRound(px) - 4, 0}, {qRound(px) + 4, 0}, {qRound(px), 6}}));
    }
}
void PitchCanvas::draw(QPainter& p) {
    QFont f = font();
    f.setPixelSize(11);
    f.setBold(true);
    p.setFont(f);
    p.fillRect(0, 0, width(), ruler, QColor("#20262e"));
    p.setPen(QColor("#91a3ba"));
    p.drawText(0, 0, gutter, ruler, Qt::AlignCenter, "SEC");
    for (int row = 0; row < rows; ++row) {
        int key = high - row;
        int top = qRound(y(key + .5)), h = qRound(y(key - .5)) - top;
        bool tonic = (key - edit.key) % 12 == 0;
        bool black = (0x54a & (1 << (key % 12))) != 0;
        bool allowed = inScale(edit, key);
        p.fillRect(gutter, top, width() - gutter, h - 1,
                   QColor(!allowed ? "#12161b"
                          : tonic  ? "#1d3335"
                          : black  ? "#191e26"
                                   : "#1f252e"));
        p.fillRect(0, top, gutter - 1, h - 1,
                   QColor(tonic   ? "#294c49"
                          : black ? "#202731"
                                  : "#343d49"));
        p.setPen(QColor(tonic ? "#77edca" : allowed ? "#e0e6ee" : "#788597"));
        if (h >= 13 || tonic)
            p.drawText(0, top, gutter, h, Qt::AlignCenter, pitchLabel(key));
    }
    p.setClipRect(gutter, 0, width() - gutter, height());
    p.setPen(QColor("#578184"));
    for (int px = gutter; px < width(); ++px) {
        Frame begin = edit.offset + Frame(hopAt(px) * pitchHop);
        Frame end = edit.offset + Frame(hopAt(px + 1) * pitchHop);
        float peak = clip.sample->peak(begin, std::max(begin + 1, end));
        int h = qRound(std::min(1.f, peak * 1.5f) * 15);
        p.drawLine(px, 36 - h, px, 36 + h);
    }
    double step = 5;
    for (int i = 0; step * (width() - gutter) / span < 60; ++i)
        step *= i % 3 == 2 ? 2.5 : 2;
    for (double i = std::floor((left - first()) / step) * step; i < left - first() + span; i += step) {
        int px = qRound(x(first() + i));
        p.setPen(QColor("#303844"));
        p.drawLine(px, 19, px, height());
        p.setPen(QColor("#a7b4c6"));
        p.drawText(px + 6, 14, QString::number(i * .01, 'f', step >= 100 ? 1 : 2));
    }
    p.setClipRect(gutter, ruler, width() - gutter, height() - ruler);
    p.setRenderHint(QPainter::Antialiasing);
    struct Badge {
        QRectF rect;
        QColor color;
        int note;
    };
    std::vector<Badge> badges;
    for (int i = 0; i < int(edit.notes.size()); ++i) {
        auto& n = edit.notes[i];
        if (n.end < left || n.begin > left + span)
            continue;
        auto r = bounds(i);
        bool selected = i == current;
        QColor accent(n.bypass ? "#a9b4c6" : n.manual ? "#c2a4ff" : "#5ee4bf");
        QColor body = accent;
        body.setAlpha(selected ? 130 : 72);
        p.setPen(QPen(selected ? QColor("#f6fffd") : accent, selected ? 1.8 : 1.1));
        p.setBrush(body);
        p.drawRoundedRect(r, 4, 4);
        if (r.width() > 35 && r.height() > 13) {
            int x0 = std::max(int(r.left()), gutter);
            QRectF badge(x0 + 2, r.top() + 1, 30, r.height() - 2);
            if (badge.right() < r.right())
                badges.push_back({badge, accent, qRound(vocalTarget(edit, n))});
        }
    }
    auto curve = [&](const std::vector<float>& values, QColor ink, double weight) {
        QPainterPath line;
        bool active = false;
        for (int i = std::max(0, int(left) - 1); i < std::min(int(values.size()), int(left + span) + 2);
             ++i) {
            if (!values[i]) {
                active = false;
                continue;
            }
            QPointF at(x(i + .5), y(values[i]));
            if (active)
                line.lineTo(at);
            else
                line.moveTo(at);
            active = true;
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, weight, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(line);
    };
    curve(edit.midi, "#ffb86d", 1.7);
    curve(vocalCurve(edit), "#e4fff8", 1.5);
    for (auto& badge : badges) {
        p.setPen(Qt::NoPen);
        p.setBrush(badge.color);
        p.drawRoundedRect(badge.rect, 3, 3);
        p.setPen(QColor("#141b20"));
        p.drawText(badge.rect, Qt::AlignCenter, pitchLabel(badge.note));
    }
}
int PitchCanvas::hit(QPoint pos) const {
    if (pos.x() < gutter || pos.y() < ruler)
        return -1;
    for (int i = 0; i < int(edit.notes.size()); ++i)
        if (bounds(i).adjusted(-1, -3, 1, 3).contains(pos))
            return i;
    return -1;
}
void PitchCanvas::mousePressEvent(QMouseEvent* ev) {
    if (ev->x() < gutter)
        return;
    auto pos = hopAt(ev->x());
    if (ev->y() >= ruler) {
        current = hit(ev->pos());
        cut = qRound(pos);
        refresh();
        selection();
    }
    if (current < 0 || ev->y() < ruler) {
        seek(std::clamp(clip.start + qRound64((pos - first()) * pitchHop), qint64(clip.start),
                        qint64(clip.end() - 1)));
        return;
    }
    auto& n = edit.notes[current];
    if (ev->button() == Qt::RightButton) {
        QMenu menu;
        auto add = [&](QString title, Action id, bool enabled = true) {
            menu.addAction(title, [this, id] { action(id); })->setEnabled(enabled);
        };
        add("Split here", Split, cut >= n.begin + 2 && cut <= n.end - 2);
        add("Merge right", Merge,
            current + 1 < int(edit.notes.size()) && edit.notes[current + 1].begin == n.end);
        add("Follow scale", Reset, n.bypass || n.manual);
        add(n.bypass ? "Enable tuning" : "Bypass note", Bypass);
        menu.exec(ev->globalPos());
    } else if (ev->button() == Qt::LeftButton) {
        anchorY = ev->y();
        anchorPitch = vocalTarget(edit, n);
        pressed = true;
        dragged = false;
    }
}
void PitchCanvas::mouseDoubleClickEvent(QMouseEvent* ev) {
    if (ev->button() == Qt::LeftButton && hit(ev->pos()) >= 0) {
        current = hit(ev->pos());
        pressed = false;
        action(Reset);
    }
}
void PitchCanvas::setPitch(float target, bool fine) {
    auto& n = edit.notes.at(current);
    n.manual = std::clamp(fine ? std::round(target * 100) / 100 : std::round(target),
                          std::max(16.f, std::ceil(n.center - 12)),
                          std::min(110.f, std::floor(n.center + 12)));
    n.bypass = false;
    refresh();
    selection();
}
void PitchCanvas::mouseMoveEvent(QMouseEvent* ev) {
    if (!pressed || current < 0) {
        setCursor(hit(ev->pos()) < 0 ? Qt::ArrowCursor : Qt::SizeVerCursor);
        return;
    }
    int dy = anchorY - ev->y();
    if (!dragged) {
        if (std::abs(dy) < 3)
            return;
        checkpoint();
        dragged = true;
    }
    bool fine = ev->modifiers() & Qt::ShiftModifier;
    setPitch(anchorPitch + dy / pitchHeight() * (fine ? .25 : 1.), fine);
}
void PitchCanvas::mouseReleaseEvent(QMouseEvent*) {
    pressed = false;
    if (dragged) {
        dragged = false;
        changed();
    }
}
void PitchCanvas::wheelEvent(QWheelEvent* ev) {
    double steps = ev->angleDelta().y() / 120.;
    if (ev->modifiers() & Qt::ControlModifier)
        zoom(std::pow(1.35, steps), ev->position().x());
    else if ((ev->modifiers() & Qt::ShiftModifier) || ev->angleDelta().x())
        pan(left - span * .12 * (steps + ev->angleDelta().x() / 120.));
    else {
        high = std::clamp(high + qRound(steps * 2), rows + 10, 112);
        refresh();
    }
    ev->accept();
}
void PitchCanvas::keyPressEvent(QKeyEvent* ev) {
    if (current >= 0 && (ev->key() == Qt::Key_Up || ev->key() == Qt::Key_Down)) {
        bool fine = ev->modifiers() & Qt::ShiftModifier;
        checkpoint();
        float step = (ev->key() == Qt::Key_Up ? 1 : -1) * (fine ? .01f : 1.f);
        setPitch(vocalTarget(edit, edit.notes[current]) + step, fine);
        changed();
    } else
        QWidget::keyPressEvent(ev);
}
} // namespace fw
