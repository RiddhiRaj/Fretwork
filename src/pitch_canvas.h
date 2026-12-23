#pragma once
#include "vocal.h"
#include <QPixmap>
#include <QWidget>

class QScrollBar;

namespace fw {
class PitchCanvas final : public QWidget {
    const Clip& clip;
    VocalEdit& edit;
    QScrollBar& scroll;
    QPixmap grid;
    static constexpr int gutter = 60, ruler = 56;
    double left = 0, span = 1;
    int high = 71, rows = 16;
    Frame playhead = 0;
    int anchorY = 0;
    float anchorPitch = 0;
    bool pressed = false, dragged = false;
    double first() const;
    double duration() const;
    double x(double hop) const;
    double y(double pitch) const;
    double hopAt(double px) const;
    int hit(QPoint) const;
    void draw(QPainter&);
    void pan(double at);
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void setPitch(float target, bool fine);

  public:
    PitchCanvas(const Clip&, VocalEdit&, QScrollBar&);
    enum Action { Split, Merge, Reset, Bypass };
    std::function<void()> checkpoint, changed, selection;
    std::function<void(Action)> action;
    std::function<void(Frame)> seek;
    int current = -1, cut = 0;
    void refresh();
    void fit(bool opening = false);
    void zoom(double scale, int focus = -1);
    void tick(Frame position);
    QRectF bounds(int index) const;
    double pitchHeight() const { return double(height() - ruler) / rows; }
};
} // namespace fw
