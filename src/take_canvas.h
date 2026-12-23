#pragma once
#include "comp.h"
#include <QPixmap>
#include <QWidget>

class QScrollBar;
namespace fw {
class TakeCanvas final : public QWidget {
    const CompEdit& edit;
    const Frame first, last, origin, beat;
    QScrollBar *horizontal, *vertical;
    QPixmap background;
    Frame left, span, position, anchor = 0, tip = 0;
    int dragging = -1, boundary = -1, pressX = 0;
    int x(Frame f) const;
    Frame at(int px, bool snap) const;
    int hitBoundary(QPoint) const;
    int laneAt(int y) const;
    void draw(QPainter&);
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void paintEvent(QPaintEvent*) override;

  public:
    static constexpr int sidebar = 183, ruler = 32, top = 134, row = 98;
    Frame grid = 0, loopStart = 0, loopEnd = 0;
    int listening = -1;
    std::function<void(int, Frame, Frame)> choose;
    std::function<void(int)> listen, rename;
    std::function<void(Frame)> seek;
    TakeCanvas(const CompEdit&, const Clip&, Frame beat);
    void zoom(double factor, int focus = -1);
    void refresh();
    void cancelDrag() { dragging = boundary = -1; }
    void tick(Frame cursor);
    void revealLast();
};
} // namespace fw
