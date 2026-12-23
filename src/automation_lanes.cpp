#include "window.h"
#include <QtWidgets>

namespace fw {
namespace {
const char* const shapes[] = {"Linear", "Smooth", "Hold"};
constexpr int margin = 11;
QColor laneColor(int slot, int parameter) {
    if (slot < 0)
        return color(parameter);
    return color(2 + (slot + parameter) % 5);
}
QString parameterName(const Slot& slot, int j) {
    if (slot.unit && !slot.unit->params[j].name.isEmpty())
        return slot.unit->params[j].name;
    return QString("Parameter %1").arg(j + 1);
}
void laneFont(QPainter& g, int size, bool bold = true) {
    auto f = QApplication::font();
    f.setPixelSize(size);
    f.setBold(bold);
    g.setFont(f);
}
auto firstAt(const Automation& c, Frame frame) {
    return std::lower_bound(c.points.cbegin(), c.points.cend(), frame,
                            [](auto& point, Frame f) { return point.frame < f; });
}
} // namespace

Automation& Arrangement::Lane::curve(Track& t) const {
    if (slot < 0)
        return volume() ? t.volume : t.balance;
    return t.rack.at(slot).automation.at(index).curve;
}
QString Arrangement::Lane::title(const Track& t) const {
    if (slot < 0)
        return volume() ? "Volume" : "Pan";
    auto& s = t.rack[slot];
    auto& name = s.automation[index].name;
    return name.isEmpty() ? parameterName(s, parameter) : name;
}
float Arrangement::Lane::manual(const Track& t) const {
    if (slot < 0)
        return volume() ? t.db : t.pan;
    return t.rack[slot].values[parameter];
}
QString Arrangement::Lane::display(float v) const {
    if (volume())
        return v <= -60 ? "−∞ dB" : QString::number(v, 'f', 1) + " dB";
    if (pan())
        return qRound(v * 100) == 0
                   ? "Center"
                   : QString::number(qRound(std::abs(v) * 100)) + (v < 0 ? "% L" : "% R");
    return QString::number(v * 100, 'f', 1) + "%";
}
int Arrangement::Lane::pixel(float v) const {
    return margin + qRound((maximum() - v) * (laneHeight - 2 * margin) / (maximum() - minimum()));
}
float Arrangement::Lane::value(int py) const {
    float v = maximum() - (maximum() - minimum()) * (py - margin) / (laneHeight - 2 * margin);
    if (qAbs(py - pixel(0)) <= 1)
        return 0;
    return std::clamp(v, minimum(), maximum());
}
int Arrangement::trackY(int track) const {
    int extra = track > expanded ? int(lanes.size()) * laneHeight : 0;
    return ruler + track * row + extra - vertical->value();
}
int Arrangement::laneY(int k) const {
    return trackY(expanded) + row + k * laneHeight;
}
int Arrangement::laneAt(int y) const {
    if (y < ruler || lanes.empty() || y < laneY(0) || y >= laneY(int(lanes.size())))
        return -1;
    return (y - laneY(0)) / laneHeight;
}
void Arrangement::resetEditing(bool closeLanes) {
    drag = None;
    changed = false;
    original = {};
    dragLane = dragPoint = -1;
    if (closeLanes) {
        expanded = -1;
        lanes.clear();
    }
}
void Arrangement::rebuildLanes() {
    lanes.clear();
    if (expanded >= int(w.p.tracks.size()))
        expanded = -1;
    if (w.automationButton)
        w.automationButton->setChecked(expanded == w.sel.track);
    if (expanded < 0)
        return;
    auto& track = w.p.tracks[expanded];
    if (!track.volume.points.empty())
        lanes.push_back({-1, 0});
    if (!track.balance.points.empty())
        lanes.push_back({-1, 1});
    for (int i = 0; i < int(track.rack.size()); ++i) {
        auto& a = track.rack[i].automation;
        for (int j = 0; j < int(a.size()); ++j)
            lanes.push_back({i, a[j].parameter, j});
    }
    if (lanes.empty())
        lanes.push_back({-1, 0});
}
void Arrangement::showAutomation(int track, int slot, int parameter) {
    if (track < 0 || track >= int(w.p.tracks.size()))
        return;
    if (w.take) {
        w.automationButton->setChecked(expanded == w.sel.track);
        w.message("Finish recording before editing automation.");
        return;
    }
    resetEditing();
    if (track != w.sel.track)
        w.select(track);
    if (expanded == track && parameter < 0) {
        expanded = -1;
        ranges();
        update();
        w.message("Lanes hidden    ·    Enabled automation still plays");
        return;
    }
    expanded = track;
    auto& t = w.p.tracks[track];
    if (parameter >= 0) {
        Lane target{slot, parameter};
        if (slot < 0) {
            auto& curve = target.curve(t);
            if (curve.points.isEmpty()) {
                w.remember();
                curve.put(0, target.manual(t));
                w.modified();
            }
        } else {
            auto& s = t.rack.at(slot);
            if (s.unit && parameter < int(s.values.size()) &&
                std::none_of(s.automation.begin(), s.automation.end(),
                             [&](auto& lane) { return lane.parameter == parameter; })) {
                w.remember();
                Automation curve;
                curve.put(0, s.values[parameter]);
                s.automation.push_back({parameter, curve, s.unit->params[parameter].name});
                w.modified();
            }
        }
    }
    ranges();
    int k = 0;
    for (int i = 0; i < int(lanes.size()); ++i)
        if (lanes[i].slot == slot && lanes[i].parameter == parameter)
            k = i;
    int low = laneY(k) + laneHeight - height() + 12;
    int high = laneY(k) - ruler;
    if (low > 0)
        vertical->setValue(vertical->value() + low);
    else if (high < 0)
        vertical->setValue(vertical->value() + high);
    w.message("Click to add    ·    Drag to move    ·    Alt ignores snap    ·    Double-click for a "
              "value    ·    Right-click removes a point");
    update();
}

void Arrangement::drawLanes(QPainter& g) {
    if (lanes.empty())
        return;
    auto& t = w.p.tracks[expanded];
    const int right = width() - 10;
    Frame first = frameAt(sidebar, false), last = frameAt(right, false);
    for (int k = 0; k < int(lanes.size()); ++k) {
        int y = laneY(k);
        if (y + laneHeight <= ruler || y >= height())
            continue;
        auto lane = lanes[k];
        const auto& c = lane.curve(t);
        bool offline = lane.slot >= 0 && (!t.rack[lane.slot].unit || t.rack[lane.slot].bypass);
        QColor col = c.enabled && !offline ? laneColor(lane.slot, lane.parameter) : QColor("#8994a1");
        g.save();
        g.setClipRect(0, ruler, right, height() - ruler);
        g.fillRect(0, y, sidebar, laneHeight - 1, QColor("#202831"));
        g.fillRect(0, y, 4, laneHeight - 1, col.darker(132));
        g.fillRect(0, y + laneHeight - 1, right, 1, QColor("#0e1217"));
        g.setRenderHint(QPainter::Antialiasing);
        laneFont(g, 15);
        g.setPen(col);
        g.drawText(15, y + 25, g.fontMetrics().elidedText(lane.title(t), Qt::ElideRight, 181));
        g.drawPixmap(202, y + 9, symbol("close", "#92a1ae").pixmap(18, 18));
        QString source = lane.slot < 0
                             ? "Track"
                             : QString("%1  %2").arg(lane.slot + 1).arg(t.rack[lane.slot].desc.name);
        if (offline)
            source = t.rack[lane.slot].unit ? "Bypassed" : "Offline";
        laneFont(g, 12, false);
        g.setPen(QColor("#acb8c6"));
        g.drawText(15, y + 36, 120, 22, Qt::AlignVCenter,
                   g.fontMetrics().elidedText(source, Qt::ElideRight, 118));
        auto button = [&](int x, int width, QString text, bool on) {
            QRect r(x, y + 62, width, 26);
            laneFont(g, 12);
            g.setPen(Qt::NoPen);
            g.setBrush(on ? col.darker(285) : QColor("#333d48"));
            g.drawRoundedRect(r, 4, 4);
            g.setPen(on ? col : QColor("#d6dfe8"));
            g.drawText(r, Qt::AlignCenter, text);
        };
        button(15, 55, c.enabled ? "Read" : "Off", c.enabled);
        button(77, 74, shapes[c.shape], false);
        button(158, 65, "+ Lane", false);
        g.setClipRect(QRect(sidebar, y, right - sidebar, laneHeight - 1), Qt::IntersectClip);
        g.fillRect(sidebar, y, right - sidebar, laneHeight - 1, QColor(22, 30, 38, 72));
        int zero = y + lane.pixel(lane.slot < 0 ? 0.f : .5f);
        g.setPen(QPen(QColor("#495460"), 1, Qt::DashLine));
        g.drawLine(sidebar, zero, right, zero);
        auto& points = c.points;
        // Include one point on each side to preserve the shape when zoomed in.
        auto from = firstAt(c, first);
        if (from != points.cbegin())
            --from;
        auto to = firstAt(c, last);
        if (to != points.cend())
            ++to;
        QPainterPath path;
        if (points.empty()) {
            int py = y + lane.pixel(lane.manual(t));
            path.moveTo(sidebar, py);
            path.lineTo(right, py);
        } else {
            int a = x(from->frame), b = y + lane.pixel(from->value);
            path.moveTo(std::min(sidebar, a), b);
            for (auto p = from; p != to; ++p) {
                int px = x(p->frame), py = y + lane.pixel(p->value);
                if (p != from && c.shape == Automation::Smooth)
                    path.cubicTo(a + (px - a) / 3., b, px - (px - a) / 3., py, px, py);
                else {
                    if (c.shape == Automation::Hold)
                        path.lineTo(px, b);
                    path.lineTo(px, py);
                }
                a = px;
                b = py;
            }
            path.lineTo(std::max(a, right), b);
        }
        auto fill = path;
        int base = lane.pan() ? zero : y + laneHeight;
        fill.lineTo(path.currentPosition().x(), base);
        fill.lineTo(path.elementAt(0).x, base);
        QColor shade = col;
        shade.setAlpha(c.active() ? 28 : 10);
        g.fillPath(fill, shade);
        g.setPen(QPen(col, 2, c.active() ? Qt::SolidLine : Qt::DashLine, Qt::RoundCap, Qt::RoundJoin));
        g.setBrush(Qt::NoBrush);
        g.drawPath(path);
        for (auto p = from; p != to; ++p) {
            int px = x(p->frame), py = y + lane.pixel(p->value);
            bool hot = drag == Point && dragLane == k && p - points.cbegin() == dragPoint;
            g.setPen(QPen(col, 2));
            g.setBrush(hot ? QColor("#edf7ff") : QColor("#151a21"));
            g.drawEllipse(QPoint(px, py), hot ? 6 : 4, hot ? 6 : 4);
            if (hot) {
                QString label = clockText(p->frame) + "    " + lane.display(p->value);
                laneFont(g, 12);
                int size = g.fontMetrics().horizontalAdvance(label) + 18;
                QRect tip(std::clamp(px - size / 2, sidebar + 4, right - size - 4),
                          py < y + 48 ? py + 13 : py - 39, size, 25);
                g.setPen(Qt::NoPen);
                g.setBrush(col);
                g.drawRoundedRect(tip, 4, 4);
                g.setPen(QColor("#111820"));
                g.drawText(tip, Qt::AlignCenter, label);
            }
        }
        if (points.empty()) {
            laneFont(g, 13, false);
            g.setPen(QColor("#99abbe"));
            g.drawText(sidebar + 25, y + 79,
                       "Click to start a curve    /    + Lane for pan and effects");
        }
        g.restore();
    }
}
void Arrangement::drawLaneValues(QPainter& g) {
    if (lanes.empty())
        return;
    auto& t = w.p.tracks[expanded];
    g.save();
    laneFont(g, 13);
    for (int k = 0; k < int(lanes.size()); ++k) {
        int y = laneY(k);
        if (y + laneHeight <= ruler || y > height())
            continue;
        auto lane = lanes[k];
        auto& curve = lane.curve(t);
        float value = curve.at(w.engine.position, lane.manual(t));
        g.setPen(curve.active() ? laneColor(lane.slot, lane.parameter) : QColor("#c5ced9"));
        g.drawText(136, y + 36, 85, 22, Qt::AlignRight | Qt::AlignVCenter, lane.display(value));
    }
    g.restore();
}
int Arrangement::pointAt(int k, QPoint pos) const {
    auto lane = lanes[k];
    const auto& c = lane.curve(w.p.tracks[expanded]);
    auto p = firstAt(c, frameAt(pos.x() - 9, false));
    int distance = 81, index = -1;
    for (; p != c.points.cend(); ++p) {
        int dx = x(p->frame) - pos.x(), dy = laneY(k) + lane.pixel(p->value) - pos.y();
        if (dx > 9)
            break;
        if (dx < -9)
            continue;
        if (int d = dx * dx + dy * dy; d < distance) {
            index = int(p - c.points.cbegin());
            distance = d;
        }
    }
    return index;
}
void Arrangement::chooseLane(QPoint global) {
    auto& t = w.p.tracks[expanded];
    QMenu menu;
    auto offer = [this](QMenu* owner, QString title, int slot, int param) {
        auto item = owner->addAction(title.replace("&", "&&"),
                                     [this, slot, param] { showAutomation(expanded, slot, param); });
        if (std::any_of(lanes.begin(), lanes.end(), [&](auto& lane) {
                return lane.slot == slot && lane.parameter == param &&
                       !lane.curve(w.p.tracks[expanded]).points.empty();
            })) {
            item->setCheckable(true);
            item->setChecked(true);
        }
    };
    offer(&menu, "Volume", -1, 0);
    offer(&menu, "Pan", -1, 1);
    if (!t.rack.empty())
        menu.addSeparator();
    for (int i = 0; i < int(t.rack.size()); ++i) {
        auto& s = t.rack[i];
        auto sub = menu.addMenu(QString("%1   %2").arg(i + 1).arg(s.desc.name));
        sub->setEnabled(s.unit && !s.values.empty());
        if (!s.unit)
            continue;
        if (s.values.size() > 32) {
            sub->addAction("Find parameter…", [this, i] {
                auto& slot = w.p.tracks[expanded].rack[i];
                QStringList labels;
                for (int j = 0; j < int(slot.values.size()); ++j)
                    labels << QString("%1   %2").arg(j + 1).arg(parameterName(slot, j));
                QDialog dialog(this);
                dialog.setWindowTitle(slot.desc.name + "   —   Automation");
                auto layout = new QVBoxLayout(&dialog);
                auto filter = new QLineEdit;
                filter->setPlaceholderText("Find a parameter");
                layout->addWidget(filter);
                auto model = new QStringListModel(labels, &dialog);
                auto proxy = new QSortFilterProxyModel(&dialog);
                proxy->setSourceModel(model);
                proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
                auto list = new QListView;
                list->setEditTriggers(QAbstractItemView::NoEditTriggers);
                list->setModel(proxy);
                layout->addWidget(list);
                auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                layout->addWidget(buttons);
                auto selectFirst = [&] { list->setCurrentIndex(proxy->index(0, 0)); };
                connect(filter, &QLineEdit::textChanged, &dialog, [&](QString text) {
                    proxy->setFilterFixedString(text);
                    selectFirst();
                });
                connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                connect(list, &QListView::activated, &dialog, &QDialog::accept);
                dialog.resize(400, 450);
                selectFirst();
                if (dialog.exec() && list->currentIndex().isValid())
                    showAutomation(expanded, i, proxy->mapToSource(list->currentIndex()).row());
            });
        } else
            for (int j = 0; j < int(s.values.size()); ++j)
                offer(sub, parameterName(s, j), i, j);
    }
    menu.exec(global);
}
void Arrangement::clearLane(int k) {
    Lane lane = lanes[k];
    auto& t = w.p.tracks[expanded];
    if (lane.curve(t).points.isEmpty()) {
        showAutomation(expanded);
        return;
    }
    w.remember();
    if (lane.slot < 0)
        lane.curve(t) = {};
    else {
        auto& curves = t.rack[lane.slot].automation;
        curves.erase(curves.begin() + lane.index);
    }
    w.modified();
    w.message("Automation removed    ·    Ctrl+Z to restore");
}
void Arrangement::pressLane(int k, QMouseEvent* e) {
    Lane lane = lanes[k];
    auto& t = w.p.tracks[expanded];
    auto& c = lane.curve(t);
    int px = e->x(), py = e->y() - laneY(k);
    if (px < sidebar) {
        if (e->button() == Qt::RightButton || (py >= 60 && py <= 90 && px >= 156)) {
            chooseLane(e->globalPos());
        } else if (py <= 32 && px >= 197) {
            clearLane(k);
        } else if (py >= 60 && py <= 90) {
            if (px < 74) {
                w.remember();
                if (c.points.isEmpty())
                    c.put(0, lane.manual(t));
                c.enabled = !c.enabled;
                w.modified();
            } else {
                QMenu menu;
                for (int i = 0; i < 3; ++i) {
                    auto action = menu.addAction(shapes[i], [&, i] {
                        if (c.shape == i)
                            return;
                        w.remember();
                        if (c.points.isEmpty())
                            c.put(0, lane.manual(t));
                        c.shape = Automation::Shape(i);
                        w.modified();
                    });
                    action->setCheckable(true);
                    action->setChecked(c.shape == i);
                }
                menu.exec(e->globalPos());
            }
        }
        return;
    }
    int index = pointAt(k, e->pos());
    if (e->button() == Qt::RightButton) {
        if (index < 0)
            chooseLane(e->globalPos());
        else if (c.points.size() == 1)
            clearLane(k);
        else {
            w.remember();
            c.points.removeAt(index);
            w.modified();
        }
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    press = e->pos();
    drag = Point;
    dragLane = k;
    changed = false;
    if (index < 0) {
        auto at = frameAt(px, !(e->modifiers() & Qt::AltModifier));
        w.remember();
        if (c.points.isEmpty() && at > 0)
            c.put(0, lane.manual(t));
        index = c.put(at, lane.value(py));
        changed = true;
        w.modified();
    }
    dragPoint = index;
    anchor = c.points.at(index).frame;
    originalValue = c.points.at(index).value;
    invalid = true;
    update();
}
void Arrangement::movePoint(QMouseEvent* e) {
    if (dragLane < 0 || dragLane >= int(lanes.size()))
        return;
    Lane lane = lanes[dragLane];
    auto& t = w.p.tracks[expanded];
    auto& c = lane.curve(t);
    if (dragPoint < 0 || dragPoint >= c.points.size())
        return;
    Frame at = anchor;
    if (!(e->modifiers() & Qt::ShiftModifier) && std::abs(e->x() - press.x()) >= 3)
        at = frameAt(e->x(), !(e->modifiers() & Qt::AltModifier));
    Frame min = dragPoint ? c.points.at(dragPoint - 1).frame + 1 : 0;
    Frame max = dragPoint + 1 < c.points.size() ? c.points.at(dragPoint + 1).frame - 1 : maxTime;
    float v = e->y() == press.y() ? originalValue : lane.value(e->y() - laneY(dragLane));
    Automation::Point p{std::clamp(at, min, max), v};
    if (c.points.at(dragPoint) == p)
        return;
    if (!changed)
        w.remember();
    changed = true;
    c.points[dragPoint] = p;
    w.modified();
}
void Arrangement::editPoint(int k, QPoint pos) {
    int index = pointAt(k, pos);
    if (index < 0)
        return;
    auto lane = lanes[k];
    auto& t = w.p.tracks[expanded];
    auto& c = lane.curve(t);
    double scale = lane.volume() ? 1 : 100;
    auto value = c.points.at(index).value;
    bool ok = false;
    auto label = lane.volume() ? "Volume (dB)"
                 : lane.pan()  ? "Pan (−100 left to +100 right)"
                               : lane.title(t) + " (%)";
    double next = QInputDialog::getDouble(this, "Automation point", label, value * scale,
                                          lane.minimum() * scale, lane.maximum() * scale, 2, &ok);
    if (!ok || float(next / scale) == value)
        return;
    w.remember();
    c.points[index].value = float(next / scale);
    w.modified();
}
} // namespace fw
