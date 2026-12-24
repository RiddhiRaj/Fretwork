#pragma once
#include "device.h"
#include "recovery.h"
#include <QColor>
#include <QIcon>
#include <QMainWindow>
#include <QPixmap>
#include <QTimer>
class QScrollBar;
class QPushButton;
class QToolButton;
class QSlider;
class QVBoxLayout;
class QHBoxLayout;
class QLabel;
class QSpinBox;
class QComboBox;
class QTabBar;
class QPainter;
class QSplitter;
namespace fw {
class Window;
class Arrangement : public QWidget {
    Window& w;
    QScrollBar *horizontal, *vertical;
    enum Drag { None, Move, TrimLeft, TrimRight, Volume, Loop, Seek, Point } drag = None;
    struct Lane {
        int slot, parameter, index = -1;
        bool volume() const { return slot < 0 && parameter == 0; }
        bool pan() const { return slot < 0 && parameter == 1; }
        float minimum() const { return volume() ? -60.f : pan() ? -1.f : 0.f; }
        float maximum() const { return volume() ? 12.f : 1.f; }
        Automation& curve(Track&) const;
        QString title(const Track&) const;
        QString display(float value) const;
        float manual(const Track&) const;
        int pixel(float value) const;
        float value(int pixel) const;
    };
    int expanded = -1, dragLane = -1, dragPoint = -1;
    std::vector<Lane> lanes;
    QPoint press;
    float originalValue = 0;
    void rebuildLanes();
    int trackY(int i) const;
    int laneY(int i) const;
    int laneAt(int y) const;
    void drawLanes(QPainter&);
    void drawLaneValues(QPainter&);
    int pointAt(int lane, QPoint) const;
    void pressLane(int lane, QMouseEvent*);
    void movePoint(QMouseEvent*);
    void editPoint(int lane, QPoint);
    void chooseLane(QPoint);
    void clearLane(int lane);
    Frame anchor = 0;
    Clip original;
    bool changed = false;
    QPixmap background;
    bool invalid = true;
    int previous = -20;
    void drawBackground(QPainter&);
    int x(Frame) const;
    Frame frameAt(int x, bool snap = true) const;
    int trackAt(int y) const;
    void resizeEvent(QResizeEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;

  public:
    static constexpr int sidebar = 238, row = 82, ruler = 40;
    static constexpr int laneHeight = 96;
    double scale = 38;
    explicit Arrangement(Window&);
    void ranges();
    void tick();
    void fit();
    void zoom(double factor, int focal = -1);
    void follow();
    void showAutomation(int track, int slot = -1, int parameter = -1);
    bool showingAutomation(int track) const { return expanded == track; }
    void resetEditing(bool closeLanes = false);
};
class Roll : public QWidget {
    Window& w;
    int bottom = 48;
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;

  public:
    explicit Roll(Window&);
};
class Window : public QMainWindow {
    friend class Arrangement;
    friend class Roll;
    friend struct WindowTest;
    Project p;
    Selection sel;
    int snap = 2;
    bool dirty = false, isDemo = false;
    QString path;
    Engine engine;
    Device device{engine};
    AudioConfig config;
    std::unique_ptr<Recorder> take;
    int startDrops = 0;
    Frame returnTo = 0;
    std::vector<Project> undo, redo;
    Arrangement* view;
    Roll* roll = nullptr;
    QSplitter* split;
    QTabBar* tabs;
    QVBoxLayout* lower;
    QWidget* contents = nullptr;
    QLabel *title, *counter, *musical, *status, *loadLabel;
    QToolButton *play, *record, *loop, *click, *audio;
    QSlider* master;
    QSpinBox* tempo;
    QTimer timer, autosave;
    Recovery recovery;
    void recover(QString file);
    std::array<float, maxTracks> peaks{};
    float left = 0, right = 0, input = 0;
    QWidget* meter;
    QPushButton* add;
    QPushButton *routingButton, *addBus, *addReturn, *lowLatency;
    QLabel* latencyLabel;
    void updateLatency();
    void editRouting(int index);
    QPushButton* automationButton = nullptr;
    std::vector<std::function<void(Frame)>> controlReaders;
    int tick = 0;
    void build();
    void menus();
    void rack();
    QWidget* mixer();
    QWidget* inspector();
    QWidget* effects();
    void refresh(bool rebuild = true);
    void pulse();
    void remember();
    void modified(bool rebuild = false);
    void history(bool forward);
    void message(QString text);
    void error(QString text);
    void protect(const std::function<void()>&);
    Track& track() { return p.tracks.at(sel.track); }
    Clip* clip();
    Frame grid() const;
    Frame snapped(Frame f) const;
    void select(int tr, int c = -1);
    void addTrack(Voice);
    void trackMenu(int index, QPoint global);
    void clipMenu(QPoint global);
    void newPattern();
    void duplicate();
    void removeClip();
    void splitClipHere();
    void configure();
    void tune();
    void editVocals();
    void warpClip();
    void sampleEditor();
    void liveMidi();
    void addSampler(bool drums);
    void pluginEditor(int index);
    void restartPlugin(int index);
    void syncPlugins();
    std::vector<std::weak_ptr<Plugin>> editors;
    void editComp();
    void importTakes(QStringList files = {});
    void recordTakes();
    void startRecording(bool cycle);
    void togglePlay();
    void stop(bool rewind = false);
    void recording();
    void seek(Frame);
    void insert();
    bool discard();
    bool save(bool as = false);
    void replace(Project, QString file = {}, bool demo = false);
    void open(QString file = {});
    void importAudio(QStringList files = {});
    void importMidi(QString file = {});
    void exportMidi();
    void exportAudio();
    void closeEvent(QCloseEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;

  public:
    explicit Window(bool demo = true, QString file = {});
    ~Window() override;
};
QIcon symbol(const QString&, QColor color = QColor("#d8dee8"));
QColor color(int i);
QString clockText(Frame);
void style();
} // namespace fw
