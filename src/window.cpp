#include "window.h"
#include <QtWidgets>
#include <cmath>
namespace fw {
void style() {
    QApplication::setStyle("Fusion");
    QFont f("Lato");
    f.setPixelSize(13);
    QApplication::setFont(f);
    qApp->setStyleSheet(R"(
    QWidget {color:#dce1eb;}
    QMainWindow,QDialog,QMessageBox,QInputDialog,QFileDialog,QMenuBar {background:#191d23;}
    QToolTip {color:#ecf1fa;background:#29313a;border:1px solid #4b5866;padding:5px;}
    QMenuBar {padding:1px 8px;color:#b7c0cf;font-size:12px;}
    QMenuBar::item {padding:4px 9px;}
    QMenuBar::item:selected,QMenu::item:selected {background:#36424c;}
    QMenu {background:#222830;padding:5px;border:1px solid #424b58;}
    QMenu::separator {height:1px;background:#39424e;margin:5px;}
    QMenu::item {padding:6px 25px 6px 15px;}
    QLabel#dim {color:#99a7b9;font-size:11px;font-weight:bold;}
    QLabel#heading {font-size:14px;font-weight:bold;}
    QLabel#big {font-size:19px;font-weight:bold;}
    QLabel#clock {font-family:'DejaVu Sans Mono';font-size:20px;font-weight:bold;color:#efeff4;}
    QLabel#beat {font-family:'DejaVu Sans Mono';font-size:11px;color:#65dfbd;}
    QFrame#transport {background:#20242b;border-top:1px solid #303640;border-bottom:1px solid #101217;}
    QFrame#tools {background:#191d23;border-bottom:1px solid #0f1217;}
    QFrame#rack {background:#1d2128;}
    QFrame#module {background:#282e36;border:1px solid #383f4a;border-radius:6px;}
    QFrame#module:disabled {background:#20242b;}
    QFrame#info {background:#232931;border-right:1px solid #11161b;}
    QFrame#status {background:#14171c;border-top:1px solid #313943;}
    QToolButton,QPushButton {background:#303740;border:1px solid #424a56;border-radius:5px;padding:5px 10px;font-weight:bold;}
    QToolButton {padding:5px;border-color:transparent;background:transparent;}
    QToolButton:hover,QPushButton:hover {background:#3b4652;border-color:#556071;}
    QToolButton:pressed,QPushButton:pressed {background:#22272d;}
    QToolButton:checked,QPushButton:checked {background:#314d47;color:#76ebcc;border-color:#437768;}
    QToolButton#start {background:#5ee4bf;border-color:#5ee4bf;}
    QToolButton#start:hover {background:#8cf5d6;}
    QToolButton#start:checked {background:#324d48;}
    QToolButton#record:checked {background:#753345;border-color:#ff6378;}
    QPushButton#primary {color:#16251f;background:#65e4c0;border-color:#65e4c0;}
    QPushButton#primary:hover {background:#9af3d8;}
    QToolButton:disabled,QPushButton:disabled {color:#647081;}
    QComboBox,QLineEdit,QSpinBox,QDoubleSpinBox {border-radius:4px;border:1px solid #3b4351;background:#171b22;padding:5px 7px;selection-background-color:#357263;}
    QSpinBox#tempo {font-size:17px;font-weight:bold;background:#171c22;}
    QAbstractItemView {background:#20262e;selection-color:white;selection-background-color:#335750;border:1px solid #424e5e;}
    QListWidget::item {padding:6px;}
    QHeaderView::section {background:#212632;border:0;padding:4px;}
    QSlider::groove:horizontal {height:4px;background:#11161d;border-radius:2px;}
    QSlider::sub-page:horizontal {background:#5ddcba;border-radius:2px;}
    QSlider::handle:horizontal {background:#e0e7ee;width:8px;margin:-5px 0;border-radius:2px;}
    QSlider::groove:vertical {width:5px;background:#11161d;}
    QSlider::add-page:vertical {background:#5ddcba;}
    QSlider::handle:vertical {background:#e0e7ee;height:9px;margin:0 -6px;border-radius:2px;}
    QScrollArea {border:none;background:transparent;}
    QScrollBar {border:none;background:#15191e;width:10px;height:10px;}
    QScrollBar::handle {background:#414a57;border-radius:4px;min-width:28px;min-height:28px;}
    QScrollBar::handle:hover {background:#596777;}
    QScrollBar::add-line,QScrollBar::sub-line {border:none;width:0;height:0;}
    QScrollBar::sub-page,QScrollBar::add-page {background:transparent;}
    QSplitter::handle {background:#343c46;height:3px;}
    QTabBar::tab {color:#98a6b9;padding:10px 18px;font-weight:bold;border-bottom:2px solid transparent;}
    QTabBar::tab:selected {color:#69e1c0;border-color:#65e4bf;}
    QTabBar::tab:hover {color:white;}
    )");
}
QIcon symbol(const QString& name, QColor c) {
    static QHash<QString, QIcon> icons;
    auto key = name + c.name();
    if (icons.contains(key))
        return icons[key];
    QPixmap pm(72, 72);
    pm.fill(Qt::transparent);
    QPainter g(&pm);
    g.setRenderHint(QPainter::Antialiasing);
    g.scale(3, 3);
    g.setPen(QPen(c, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto line = [&](int a, int b, int d, int e) { g.drawLine(a, b, d, e); };
    auto tri = [&](int x, int y, int z) {
        g.setBrush(c);
        g.setPen(Qt::NoPen);
        g.drawPolygon(QPolygon({{x, y - 8}, {x + z, y}, {x, y + 8}}));
    };
    if (name == "logo" || name == "wave") {
        for (int i = 0; i < 5; ++i) {
            int h = std::array{3, 7, 10, 5, 8}[i];
            if (name == "logo") {
                g.setPen(QPen(c, 2.9, Qt::SolidLine, Qt::RoundCap));
                line(2 + i * 4, 13 + h, 5 + i * 4, 11 - h);
            } else
                line(4 + i * 4, 12 - h, 4 + i * 4, 12 + h);
        }
    } else if (name == "keys") {
        g.drawRoundedRect(QRectF(2, 5, 20, 14), 2, 2);
        line(9, 5, 9, 19);
        line(15, 5, 15, 19);
        g.fillRect(7, 5, 4, 8, c);
        g.fillRect(13, 5, 4, 8, c);
    } else if (name == "play")
        tri(6, 12, 14);
    else if (name == "stop") {
        g.setBrush(c);
        g.drawRoundedRect(QRectF(5, 5, 14, 14), 1, 1);
    } else if (name == "pause") {
        g.fillRect(5, 5, 5, 14, c);
        g.fillRect(14, 5, 5, 14, c);
    } else if (name == "record") {
        g.setBrush(c);
        g.drawEllipse(QPointF(12, 12), 7, 7);
    } else if (name == "home") {
        line(5, 5, 5, 19);
        tri(19, 12, -12);
    } else if (name == "loop") {
        line(3, 12, 3, 6);
        line(3, 6, 20, 6);
        line(16, 2, 20, 6);
        line(16, 10, 20, 6);
        line(21, 12, 21, 18);
        line(21, 18, 4, 18);
        line(8, 14, 4, 18);
        line(8, 22, 4, 18);
    } else if (name == "click") {
        g.drawPolygon(QPolygon({{4, 20}, {9, 4}, {13, 4}, {19, 20}}));
        line(10, 15, 20, 4);
    } else if (name == "audio") {
        g.drawArc(3, 4, 18, 19, 0, 180 * 16);
        g.drawRoundedRect(3, 12, 4, 8, 1, 1);
        g.drawRoundedRect(17, 12, 4, 8, 1, 1);
    } else if (name == "cut") {
        g.drawEllipse(3, 4, 6, 6);
        g.drawEllipse(3, 14, 6, 6);
        line(8, 9, 21, 19);
        line(8, 15, 21, 5);
    } else if (name == "export") {
        line(12, 3, 12, 15);
        line(7, 10, 12, 15);
        line(17, 10, 12, 15);
        line(4, 15, 4, 20);
        line(4, 20, 20, 20);
        line(20, 20, 20, 15);
    } else if (name == "plus" || name == "minus") {
        line(5, 12, 19, 12);
        if (name == "plus")
            line(12, 5, 12, 19);
    } else if (name == "power") {
        line(12, 3, 12, 11);
        g.drawArc(4, 4, 16, 16, 135 * 16, 270 * 16);
    } else if (name == "close") {
        line(6, 6, 18, 18);
        line(18, 6, 6, 18);
    } else if (name == "undo" || name == "redo") {
        if (name == "redo") {
            g.translate(24, 0);
            g.scale(-1, 1);
        }
        line(3, 9, 8, 4);
        line(3, 9, 8, 14);
        line(3, 9, 15, 9);
        g.drawArc(10, 9, 11, 11, -90 * 16, 180 * 16);
    } else if (name == "automation") {
        line(3, 17, 10, 6);
        line(10, 6, 21, 14);
        g.setBrush(QColor("#1d242e"));
        for (auto pt : {QPoint(3, 17), QPoint(10, 6), QPoint(21, 14)})
            g.drawEllipse(pt, 2, 2);
    } else if (name == "takes") {
        g.drawRoundedRect(QRectF(2, 3, 20, 4), 1, 1);
        g.drawRoundedRect(QRectF(2, 10, 20, 4), 1, 1);
        g.drawRoundedRect(QRectF(2, 17, 20, 4), 1, 1);
        g.fillRect(3, 3, 8, 4, c);
        g.fillRect(11, 10, 6, 4, c);
        g.fillRect(17, 17, 5, 4, c);
    } else if (name == "fit") {
        line(4, 5, 4, 19);
        line(20, 5, 20, 19);
        line(8, 12, 16, 12);
    }
    g.end();
    icons.insert(key, QIcon(pm));
    return icons[key];
}
namespace {
QLabel* label(QString text, QString name = {}) {
    auto v = new QLabel(text);
    v->setObjectName(name);
    v->setTextFormat(Qt::PlainText);
    return v;
}
QFrame* panel(QString name) {
    auto f = new QFrame;
    f->setObjectName(name);
    return f;
}
template <class T> T* boxLayout(QWidget* parent, int x = 0, int y = 0, int gap = 0) {
    auto box = new T(parent);
    box->setContentsMargins(x, y, x, y);
    box->setSpacing(gap);
    return box;
}
QToolButton* tool(QString name, QString tip, std::function<void()> fn, QColor c = "#c1cbd9") {
    auto v = new QToolButton;
    v->setToolTip(tip);
    v->setFixedSize(30, 30);
    v->setFocusPolicy(Qt::NoFocus);
    v->setIcon(symbol(name, c));
    v->setIconSize({18, 18});
    QObject::connect(v, &QToolButton::clicked, v, [fn] { fn(); });
    return v;
}
QPushButton* button(QString text, std::function<void()> fn) {
    auto v = new QPushButton(text);
    v->setFocusPolicy(Qt::NoFocus);
    QObject::connect(v, &QPushButton::clicked, v, [fn] { fn(); });
    return v;
}
QScrollArea* scrollArea(QWidget* child) {
    auto v = new QScrollArea;
    v->setWidgetResizable(true);
    v->setWidget(child);
    child->setAutoFillBackground(false);
    v->viewport()->setAutoFillBackground(false);
    return v;
}
class Meter : public QWidget {
    float &l, &r;

  public:
    Meter(float& l, float& r) : l(l), r(r) {
        setFixedSize(90, 21);
        setToolTip("Master left / right  •  Red indicates full scale");
    }
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        for (int i : {0, 1}) {
            float v = 20 * std::log10((i ? r : l) + .000001f);
            for (int j = 0; j < 22; ++j) {
                auto c = j >= 21 ? QColor("#ff6276") : j >= 18 ? QColor("#ffc970") : color(0);
                g.fillRect(j * 4, 2 + i * 10, 3, 7, v >= (j - 21) * 2 ? c : QColor("#0e131a"));
            }
        }
    }
};
class ChannelLevel final : public QWidget {
    int bars = 0;

  public:
    ChannelLevel() {
        setFixedWidth(9);
        setMinimumHeight(36);
        setToolTip("Channel peak   ·   −60 to 0 dBFS");
    }
    void follow(float peak) {
        int value =
            peak > .001f
                ? std::clamp(20 + int(std::floor(20 * std::log10(std::min(peak, 1.f)) / 3)), 1, 20)
                : 0;
        if (value != bars) {
            bars = value;
            update();
        }
    }
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        for (int i = 0; i < 20; ++i) {
            auto col = i == 19 ? "#ff6476" : i >= 17 ? "#ffbf71" : "#5ee4bf";
            int y = height() - (i + 1) * height() / 20;
            g.fillRect(0, y, width(), std::max(1, height() - i * height() / 20 - y - 1),
                       QColor(i < bars ? col : "#11161d"));
        }
    }
};
bool followSlider(QSlider* slider, int value) {
    if (slider->isSliderDown() || slider->value() == value)
        return false;
    QSignalBlocker block(slider);
    slider->setValue(value);
    return true;
}
float parameterAt(const Slot& slot, int index, Frame pos) {
    for (auto& lane : slot.automation)
        if (lane.parameter == index)
            return lane.curve.at(pos, slot.values[index]);
    return slot.values[index];
}
class Dial : public QWidget {
    QString name;
    QColor col;
    float value, initial, base = 0;
    int start = 0;
    std::function<void()> begin;
    std::function<void(float)> set;
    void apply(float f) {
        value = std::clamp(f, 0.f, 1.f);
        set(value);
        update();
    }
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton)
            return;
        begin();
        start = e->globalY();
        base = value;
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (e->buttons() & Qt::LeftButton)
            apply(base + (start - e->globalY()) / 140.f);
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton)
            apply(initial);
    }
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        const int cx = width() / 2, cy = 31;
        QRect r(cx - 23, cy - 23, 46, 46);
        g.setPen(QPen(QColor("#11171e"), 4, Qt::SolidLine, Qt::RoundCap));
        g.drawArc(r, 222 * 16, -264 * 16);
        g.setPen(QPen(col, 3.5, Qt::SolidLine, Qt::RoundCap));
        g.drawArc(r, 222 * 16, int(-264 * 16 * value));
        g.setPen(QPen(QColor("#464e5a"), 1));
        g.setBrush(QColor("#1b2028"));
        g.drawEllipse(QPointF(cx, cy), 18, 18);
        g.setPen(QPen(QColor("#f1f6ff"), 2.2, Qt::SolidLine, Qt::RoundCap));
        auto a = (222 - 264 * value) * pi / 180;
        g.drawLine(QPointF(cx + 7 * std::cos(a), cy - 7 * std::sin(a)),
                   QPointF(cx + 15 * std::cos(a), cy - 15 * std::sin(a)));
        QFont font = g.font();
        font.setPixelSize(12);
        font.setBold(true);
        g.setFont(font);
        g.drawText(0, 58, width(), 18, Qt::AlignCenter,
                   g.fontMetrics().elidedText(name, Qt::ElideRight, width() - 3));
        font.setPixelSize(11);
        font.setBold(false);
        g.setFont(font);
        g.setPen("#a4b0bf");
        g.drawText(0, 76, width(), 16, Qt::AlignCenter, QString::number(qRound(value * 100)) + "%");
    }

  public:
    void follow(float v) {
        if (value == v || QWidget::mouseGrabber() == this)
            return;
        value = v;
        update();
    }
    Dial(Param param, float v, QColor accent, std::function<void()> begin,
         std::function<void(float)> fn)
        : name(param.name), col(accent), value(v), initial(param.initial), begin(begin), set(fn) {
        setFixedSize(73, 94);
        setCursor(Qt::SizeVerCursor);
        setToolTip(name + "   •   Drag vertically, double-click to reset");
    }
};
} // namespace
Window::Window(bool demo, QString file) {
    resize(
        QSize(1380, 910).boundedTo(QGuiApplication::primaryScreen()->availableSize() - QSize(24, 52)));
    setMinimumSize(1030, 650);
    setAcceptDrops(true);
    setWindowIcon(symbol("logo", color(0)));
    build();
    menus();
    replace(demo ? fw::demo() : Project(), {}, demo);
    QSettings s;
    config.driver = s.value("driver").toString();
    config.output = s.value("output").toString();
    config.input = s.value("input").toString();
    config.buffer = s.value("buffer", 256).toInt();
    config.offset = s.value("offset", 0).toInt();
    try {
        device.open(config);
    } catch (const std::exception& e) {
        message("Audio offline  ·  " + QString::fromUtf8(e.what()));
    }
    if (!file.isEmpty())
        QTimer::singleShot(0, this, [this, file] { open(file); });
    else if (demo) {
        auto autosaved = recovery.latest();
        if (!autosaved.isEmpty())
            recover(autosaved);
    }
    connect(&autosave, &QTimer::timeout, this, [this] {
        if (!dirty || take || QApplication::activeModalWidget())
            return;
        try {
            auto error = recovery.checkpoint(p);
            if (!error.isEmpty())
                message("Autosave failed    ·    " + error);
        } catch (const std::exception& e) {
            message("Autosave failed    ·    " + QString::fromUtf8(e.what()));
        }
    });
    autosave.start(5000);
    connect(&timer, &QTimer::timeout, this, [this] { pulse(); });
    timer.start(16);
}
Window::~Window() {
    timer.stop();
    device.close();
    engine.stopTake();
    if (take)
        take->finish();
}
void Window::build() {
    auto body = new QWidget;
    setCentralWidget(body);
    auto root = boxLayout<QVBoxLayout>(body);
    auto transport = panel("transport");
    root->addWidget(transport);
    auto top = boxLayout<QHBoxLayout>(transport, 16, 10, 7);
    auto logo = label("");
    logo->setPixmap(symbol("logo", color(0)).pixmap(30, 30));
    top->addWidget(logo);
    auto brand = new QVBoxLayout;
    brand->setSpacing(0);
    brand->addWidget(label("Fretwork", "big"));
    title = label("", "dim");
    title->setFixedWidth(150);
    brand->addWidget(title);
    top->addLayout(brand);
    top->addStretch();
    top->addWidget(tool("home", "Return to start   Home", [this] { stop(true); }));
    top->addWidget(tool("stop", "Stop and return   Esc", [this] { stop(); }));
    play = tool("play", "Play / pause   Space", [this] { togglePlay(); }, QColor("#162623"));
    play->setObjectName("start");
    play->setCheckable(true);
    play->setFixedSize(44, 38);
    top->addWidget(play);
    record = tool("record", "Record   R", [this] { recording(); }, "#ff6079");
    record->setObjectName("record");
    record->setCheckable(true);
    record->setIconSize({23, 23});
    top->addWidget(record);
    loop = tool("loop", "Loop   L   •   Shift-drag the ruler to set the range", [this] {
        remember();
        p.loop = !p.loop;
        modified();
    });
    loop->setCheckable(true);
    top->addWidget(loop);
    click = tool("click", "Metronome   K", [this] {
        remember();
        p.click = !p.click;
        modified();
    });
    click->setCheckable(true);
    top->addWidget(click);
    top->addSpacing(12);
    auto readout = new QVBoxLayout;
    readout->setSpacing(2);
    counter = label("00:00.000", "clock");
    counter->setMinimumWidth(123);
    musical = label("001 . 1 . 00", "beat");
    readout->addWidget(counter);
    readout->addWidget(musical);
    top->addLayout(readout);
    tempo = new QSpinBox;
    tempo->setRange(30, 300);
    tempo->setKeyboardTracking(false);
    tempo->setObjectName("tempo");
    tempo->setFixedWidth(73);
    tempo->setAlignment(Qt::AlignCenter);
    connect(tempo, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v) {
        remember();
        p.setTempo(v);
        modified();
    });
    top->addWidget(tempo);
    top->addWidget(label("BPM", "dim"));
    top->addStretch();
    auto levels = new QVBoxLayout;
    levels->setSpacing(3);
    meter = new Meter(left, right);
    levels->addWidget(meter);
    master = new QSlider(Qt::Horizontal);
    master->setRange(-600, 60);
    master->setFixedWidth(90);
    connect(master, &QSlider::sliderPressed, this, [this] { remember(); });
    connect(master, &QSlider::valueChanged, this, [this](int v) {
        p.master = v * .1f;
        modified();
    });
    levels->addWidget(master);
    top->addLayout(levels);
    top->addSpacing(8);
    audio = tool("audio", "Audio devices and latency", [this] { configure(); });
    audio->setFixedSize(90, 34);
    audio->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    audio->setText(" Audio");
    top->addWidget(audio);
    auto exportBtn = button(" Export", [this] { exportAudio(); });
    exportBtn->setIcon(symbol("export"));
    exportBtn->setFixedHeight(34);
    top->addWidget(exportBtn);
    auto tools = panel("tools");
    root->addWidget(tools);
    auto bar = boxLayout<QHBoxLayout>(tools, 12, 7, 6);
    auto at = button(" Audio track", [this] { addTrack(Voice::Audio); });
    at->setIcon(symbol("plus", color(0)));
    bar->addWidget(at);
    auto ins = button(" Instrument", [this] { addTrack(Voice::Keys); });
    ins->setIcon(symbol("keys", color(2)));
    bar->addWidget(ins);
    bar->addSpacing(10);
    bar->addWidget(tool("undo", "Undo   Ctrl+Z", [this] { history(false); }));
    bar->addWidget(tool("redo", "Redo   Ctrl+Shift+Z", [this] { history(true); }));
    bar->addWidget(tool("cut", "Split selected clip at playhead   S", [this] { splitClipHere(); }));
    bar->addWidget(button("Import", [this] { importAudio(); }));
    bar->addWidget(button("Tuner", [this] { tune(); }));
    auto vocal = button(" Vocal pitch", [this] { editVocals(); });
    vocal->setIcon(symbol("wave", color(0)));
    vocal->setToolTip("Tune a recorded solo vocal   V");
    bar->addWidget(vocal);
    auto takes = new QPushButton(symbol("takes", color(1)), " Takes");
    takes->setFocusPolicy(Qt::NoFocus);
    takes->setToolTip("Record or import takes and comp the best phrases");
    auto takeMenu = new QMenu(takes);
    takeMenu->addAction("Record loop takes    Shift+R", this, &Window::recordTakes);
    takeMenu->addAction("Edit take lanes…    C", this, &Window::editComp);
    takeMenu->addAction("Import as takes…", this, [this] { importTakes(); });
    takes->setMenu(takeMenu);
    takes->setMinimumWidth(takes->sizeHint().width() + 14);
    bar->addWidget(takes);
    automationButton = button(" Automation", [this] { view->showAutomation(sel.track); });
    automationButton->setIcon(symbol("automation", color(0)));
    automationButton->setCheckable(true);
    automationButton->setObjectName("automation");
    automationButton->setToolTip("Show automation lanes on the selected track   A");
    bar->addWidget(automationButton);
    bar->addStretch();
    bar->addWidget(label("SNAP", "dim"));
    auto quant = new QComboBox;
    quant->addItems({"Off", "1 bar", "1/4", "1/8", "1/16", "1/32"});
    quant->setCurrentIndex(3);
    quant->setFixedWidth(84);
    bar->addWidget(quant);
    connect(quant, qOverload<int>(&QComboBox::activated), this,
            [this](int i) { snap = std::array{0, -1, 1, 2, 4, 8}[i]; });
    bar->addSpacing(8);
    bar->addWidget(tool("minus", "Zoom out", [this] { view->zoom(1 / 1.25); }));
    bar->addWidget(tool("fit", "Fit arrangement   F", [this] { view->fit(); }));
    bar->addWidget(tool("plus", "Zoom in", [this] { view->zoom(1.25); }));
    split = new QSplitter(Qt::Vertical);
    split->setChildrenCollapsible(false);
    view = new Arrangement(*this);
    split->addWidget(view);
    auto dock = panel("rack");
    lower = boxLayout<QVBoxLayout>(dock);
    auto line = panel("tools");
    auto strip = boxLayout<QHBoxLayout>(line, 10, 2, 8);
    tabs = new QTabBar;
    tabs->setDrawBase(false);
    tabs->addTab("Effects");
    tabs->addTab("Piano roll");
    tabs->addTab("Mixer");
    strip->addWidget(tabs);
    strip->addStretch();
    latencyLabel = label("", "dim");
    strip->addWidget(latencyLabel);
    lowLatency = button("Low latency MON", [this] {
        if (take)
            return;
        remember();
        p.lowLatency = !p.lowLatency;
        modified();
    });
    lowLatency->setCheckable(true);
    lowLatency->setObjectName("lowLatency");
    lowLatency->setToolTip("When the mix has plug-in delay, monitor through unkeyed built-in effects "
                           "and faders only. Playback and export keep all processing.");
    strip->addWidget(lowLatency);
    addBus = button("+  Bus", [this] { addTrack(Voice::Bus); });
    addReturn = button("+  Return", [this] { addTrack(Voice::Return); });
    strip->addWidget(addBus);
    strip->addWidget(addReturn);
    routingButton = button("Routing", [this] { editRouting(sel.track); });
    routingButton->setObjectName("routing");
    routingButton->setToolTip("Outputs, sends and sidechains   Ctrl+Shift+M");
    strip->addWidget(routingButton);
    add = button("+  Add effect", [this] {
        if (tabs->currentIndex() == 1)
            newPattern();
        else
            insert();
    });
    add->setObjectName("primary");
    strip->addWidget(add);
    lower->addWidget(line);
    connect(tabs, &QTabBar::currentChanged, this, [this] { rack(); });
    split->addWidget(dock);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 0);
    split->setSizes({540, 224});
    root->addWidget(split, 1);
    auto foot = panel("status");
    auto footLine = boxLayout<QHBoxLayout>(foot, 14, 6, 14);
    status = label("", "dim");
    status->setMinimumWidth(0);
    status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    footLine->addWidget(status, 1);
    loadLabel = label("", "dim");
    footLine->addWidget(loadLabel);
    root->addWidget(foot);
}
void Window::menus() {
    auto file = menuBar()->addMenu("&File");
    file->addAction(
        "New session", this,
        [this] {
            if (discard())
                replace(Project());
        },
        QKeySequence::New);
    file->addAction("Open…", this, [this] { open(); }, QKeySequence::Open);
    file->addAction("Recover autosave…", this, [this] {
        auto restore = QFileDialog::getOpenFileName(this, "Recover autosave", Recovery::root(),
                                                    "Fretwork (*.fret)");
        if (!restore.isEmpty() && discard())
            recover(restore);
    });
    file->addAction("Open demo", this, [this] {
        if (discard())
            replace(demo(), {}, true);
    });
    file->addAction("Vocal pitch demo", this, [this] {
        if (discard()) {
            replace(vocalDemo(), {}, true);
            select(0, 0);
            editVocals();
        }
    });
    file->addAction("Take lanes demo", this, [this] {
        if (discard()) {
            replace(compDemo(), {}, true);
            select(0, 0);
            editComp();
        }
    });
    file->addAction("Automation demo", this, [this] {
        if (discard()) {
            replace(automationDemo(), {}, true);
            view->showAutomation(0);
        }
    });
    file->addAction("Mixer routing demo", this, [this] {
        if (discard()) {
            replace(routingDemo(), {}, true);
            select(5);
            tabs->setCurrentIndex(2);
            message("Music bus   ·   Open Routing to see the drum sidechain and room send");
        }
    });
    file->addAction("Save", this, [this] { save(); }, QKeySequence::Save);
    file->addAction("Save as…", this, [this] { save(true); }, QKeySequence::SaveAs);
    file->addSeparator();
    file->addAction("Import audio…", this, [this] { importAudio(); }, QKeySequence("Ctrl+I"));
    file->addAction("Import MIDI…", this, [this] { importMidi(); });
    file->addAction("Export MIDI…", this, &Window::exportMidi);
    file->addAction("Export mix…", this, [this] { exportAudio(); }, QKeySequence("Ctrl+E"));
    file->addAction("Quit", this, &QWidget::close, QKeySequence::Quit);
    auto edit = menuBar()->addMenu("&Edit");
    edit->addAction("Undo", this, [this] { history(false); }, QKeySequence::Undo);
    edit->addAction("Redo", this, [this] { history(true); }, QKeySequence::Redo);
    edit->addAction("Duplicate clip", this, &Window::duplicate, QKeySequence("Ctrl+D"));
    edit->addAction("Split at playhead", this, &Window::splitClipHere, QKeySequence("S"));
    edit->addAction("Edit vocal pitch…", this, &Window::editVocals, QKeySequence("V"));
    edit->addAction("Edit take lanes…", this, &Window::editComp, QKeySequence("C"));
    edit->addAction(
        "Show automation lanes", this, [this] { view->showAutomation(sel.track); }, QKeySequence("A"));
    edit->addAction("Delete clip", this, &Window::removeClip, QKeySequence::Delete);
    edit->addAction("Fit arrangement", view, &Arrangement::fit, QKeySequence("F"));
    auto track = menuBar()->addMenu("&Track");
    track->addAction(
        "Add audio track", this, [this] { addTrack(Voice::Audio); }, QKeySequence("Ctrl+T"));
    track->addAction(
        "Add instrument", this, [this] { addTrack(Voice::Keys); }, QKeySequence("Ctrl+Shift+T"));
    track->addAction("Add bus", this, [this] { addTrack(Voice::Bus); });
    track->addAction("Add return", this, [this] { addTrack(Voice::Return); });
    track->addAction(
        "Routing…", this, [this] { editRouting(sel.track); }, QKeySequence("Ctrl+Shift+M"));
    track->addAction("New pattern", this, &Window::newPattern, QKeySequence("P"));
    track->addAction("Add plug-in…", this, &Window::insert, QKeySequence("Ctrl+P"));
    track->addAction("Track settings…", this, [this] { trackMenu(sel.track, QCursor::pos()); });
    auto studio = menuBar()->addMenu("&Studio");
    studio->addAction("Live MIDI and keyboard…", this, &Window::liveMidi, QKeySequence("M"));
    studio->addSeparator();
    studio->addAction(
        "New drum rack…", this, [this] { addSampler(true); }, QKeySequence("Ctrl+Shift+D"));
    studio->addAction("New sampler…", this, [this] { addSampler(false); });
    studio->addAction("Samples and step sequencer…", this, &Window::sampleEditor, QKeySequence("B"));
    studio->addSeparator();
    studio->addAction("Stretch and warp audio…", this, &Window::warpClip, QKeySequence("W"));
    auto tr = menuBar()->addMenu("T&ransport");
    tr->addAction("Play / pause", this, &Window::togglePlay, Qt::Key_Space);
    tr->addAction("Stop", this, [this] { stop(); }, Qt::Key_Escape);
    tr->addAction("Beginning", this, [this] { stop(true); }, Qt::Key_Home);
    tr->addAction("Record", this, &Window::recording, QKeySequence("R"));
    tr->addAction("Record loop takes", this, &Window::recordTakes, QKeySequence("Shift+R"));
    tr->addAction("Loop", loop, &QToolButton::click, QKeySequence("L"));
    tr->addAction("Metronome", click, &QToolButton::click, QKeySequence("K"));
    tr->addAction("Guitar tuner", this, &Window::tune, QKeySequence("T"));
    tr->addAction("Audio setup…", this, &Window::configure, QKeySequence("Ctrl+,"));
    menuBar()->addMenu("&Help")->addAction("Quick start", this, [this] {
        QMessageBox::information(
            this, "Fretwork  0.1",
            "Space   Play / pause      Esc   Stop      Home   Rewind\nR   Record      K   Metronome    "
            "  L   Loop\n\nChoose Audio to enable an input. Use headphones for software monitoring. "
            "Arm tracks with R, then press the record button. Dry takes are stored in\n" +
                sessionsDir() +
                "\n\nDrag files in, drag clips to move, or drag an edge to trim. Right-click clips and "
                "tracks for more. Shift-drag the ruler for a loop. Ctrl-scroll to "
                "zoom.\n\nShift+R records a new take on each pass through a loop. Press C to "
                "choose phrases. Try File → Take lanes demo.\n\n"
                "Press A to draw volume, pan or effect curves. Try File → Automation demo.\n\n"
                "Studio    M for live MIDI, B for samples and steps, W for stretch and warp.\n"
                "File → Recover autosave opens a previous checkpoint.\n\n"
                "Select a recorded solo vocal and press V. Drag notes to retune them. "
                "Try File → Vocal pitch demo to practice.\n\n"
                "Double-click an instrument lane to create a note pattern. Click notes to "
                "toggle. Scroll the keyboard for more pitches.");
    });
}
QWidget* Window::inspector() {
    auto f = panel("info");
    f->setFixedWidth(Arrangement::sidebar);
    auto box = boxLayout<QVBoxLayout>(f, 15, 10, 4);
    auto& t = track();
    auto name = label(t.name, "heading");
    name->setStyleSheet("color:" + color(t.color).name());
    name->setMaximumWidth(206);
    box->addWidget(name);
    auto route = new QComboBox;
    box->addWidget(route);
    if (t.voice == Voice::Audio) {
        for (int j = 0; j < maxInputs; ++j)
            route->addItem("Mono   ·   Input " + QString::number(j + 1), j);
        for (int i = 1; i <= maxInputs / 2; ++i)
            route->addItem(QString("Stereo   ·   Inputs %1 + %2").arg(i * 2 - 1).arg(i * 2), -i);
        route->setCurrentIndex(route->findData(t.input));
    } else if (t.instrument()) {
        route->addItems({"Electric keys", "Bass synth", "Drum kit", "Drum rack", "Sampler"});
        route->setItemData(3, int(Voice::Drums));
        route->setItemData(4, int(Voice::Sampler));
        route->setCurrentIndex(t.sampled() ? int(t.voice) - 3 : int(t.voice) - 1);
    } else {
        route->addItem(t.voice == Voice::Bus ? "Bus   ·   Group inputs" : "Return   ·   Sends");
    }
    route->setEnabled(!take && !t.mixChannel());
    connect(route, qOverload<int>(&QComboBox::activated), this, [this, route](int i) {
        remember();
        if (track().voice == Voice::Audio)
            track().input = route->itemData(i).toInt();
        else
            track().voice = i < 3 ? Voice(i + 1) : Voice(route->itemData(i).toInt());
        modified();
    });
    auto slider = [&](QString title, float Track::*field, float scale, int lo, int hi) {
        auto line = new QHBoxLayout;
        auto value = label("", "dim");
        auto set = [=](int v) {
            value->setText(QString::number(v / scale, 'f', field == &Track::db ? 1 : 2));
        };
        auto sl = new QSlider(Qt::Horizontal);
        sl->setToolTip("Right-click to automate this control");
        sl->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(sl, &QWidget::customContextMenuRequested, this, [this, field](QPoint) {
            view->showAutomation(sel.track, -1, field == &Track::db ? 0 : 1);
        });
        sl->setRange(lo, hi);
        sl->setValue(qRound(t.*field * scale));
        sl->setObjectName(field == &Track::db ? "trackGain" : "trackPan");
        controlReaders.emplace_back([this, sl, field, scale, set](Frame pos) {
            auto& t = track();
            auto& curve = field == &Track::db ? t.volume : t.balance;
            int v = qRound(curve.at(pos, t.*field) * scale);
            if (followSlider(sl, v))
                set(v);
        });
        set(sl->value());
        value->setMinimumWidth(35);
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto tag = label(title, "dim");
        tag->setFixedWidth(38);
        line->addWidget(tag);
        line->addWidget(sl);
        line->addWidget(value);
        connect(sl, &QSlider::sliderPressed, this, [this] { remember(); });
        connect(sl, &QSlider::valueChanged, this, [this, field, scale, set](int v) {
            track().*field = v / scale;
            set(v);
            modified();
        });
        box->addLayout(line);
    };
    slider("GAIN", &Track::db, 10, -600, 120);
    slider("PAN", &Track::pan, 100, -100, 100);
    box->addStretch();
    auto hint = label(t.mixChannel() ? "Output    /    " +
                                           (t.output < 0 ? QString("Master") : p.tracks[t.output].name)
                      : t.voice == Voice::Audio
                          ? (device.captureActive() ? "Input enabled   /   Dry capture"
                                                    : "Input off   /   Choose Audio to enable")
                      : t.sampled() ? "B   Samples    /    M   Play MIDI"
                                    : "M   Play MIDI    /    Double-click for notes",
                      "dim");
    box->addWidget(hint);
    return f;
}
QWidget* Window::effects() {
    auto strip = new QWidget;
    auto row = boxLayout<QHBoxLayout>(strip, 12, 10, 12);
    auto& rack = track().rack;
    if (rack.empty())
        row->addWidget(label("No inserts    /    Add an effect or scan for plug-ins", "dim"));
    for (int i = 0; i < int(rack.size()); ++i) {
        auto& slot = rack[i];
        auto module = panel("module");
        auto box = boxLayout<QVBoxLayout>(module, 10, 5, 0);
        auto head = new QHBoxLayout;
        head->setSpacing(5);
        auto toggle = tool(
            "power", "Bypass",
            [this, i] {
                remember();
                auto& s = track().rack[i];
                s.bypass = !s.bypass;
                modified(true);
            },
            slot.bypass ? QColor("#84909e") : color(track().color));
        toggle->setFixedSize(25, 26);
        toggle->setEnabled(!take);
        head->addWidget(toggle);
        bool failed = slot.unit && slot.unit->failed;
        auto title = label((failed ? "Offline   " : "") + slot.desc.name, "heading");
        if (slot.unit && slot.unit->latency.load())
            title->setToolTip(QString("%1 samples of latency").arg(slot.unit->latency.load()));
        title->setMaximumWidth(200);
        head->addWidget(title);
        if (failed) {
            auto retry = button("Restart", [this, i] { restartPlugin(i); });
            retry->setEnabled(!take);
            head->addWidget(retry);
        } else if (slot.unit && (slot.desc.format == "VST3" || slot.desc.format == "VST2")) {
            auto native = button("Editor", [this, i] { pluginEditor(i); });
            native->setToolTip("Open the plug-in’s native X11 window");
            native->setEnabled(!take);
            native->setObjectName("nativeEditor");
            head->addWidget(native);
        }
        head->addStretch();
        auto del = tool("close", "Remove insert", [this, i] {
            remember();
            auto& rack = track().rack;
            rack.erase(rack.begin() + i);
            modified(true);
        });
        del->setFixedSize(25, 26);
        del->setEnabled(!take);
        head->addWidget(del);
        box->addLayout(head);
        if (slot.sidechain >= 0)
            box->addWidget(label("KEY    /    " + p.tracks[slot.sidechain].name, "dim"));
        auto controls = new QHBoxLayout;
        box->addLayout(controls);
        controls->setSpacing(0);
        if (!slot.unit)
            controls->addWidget(label("Unavailable   ·   " + slot.desc.format, "dim"));
        else if (slot.values.empty())
            controls->addWidget(label("No exposed parameters", "dim"));
        else if (slot.values.size() > 8) {
            auto params = new QComboBox;
            params->setFixedWidth(155);
            for (auto& param : slot.unit->params)
                params->addItem(param.name);
            auto value = new QSlider(Qt::Horizontal);
            value->setRange(0, 10000);
            value->setToolTip("Right-click to automate this parameter");
            value->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(value, &QWidget::customContextMenuRequested, this, [this, i, params](QPoint) {
                view->showAutomation(sel.track, i, params->currentIndex());
            });
            value->setFixedWidth(135);
            value->setValue(qRound(slot.values[0] * 10000));
            controlReaders.emplace_back([this, i, params, value](Frame pos) {
                int j = params->currentIndex();
                if (j >= 0)
                    followSlider(value, qRound(parameterAt(track().rack[i], j, pos) * 10000));
            });
            auto group = new QVBoxLayout;
            group->addWidget(params);
            group->addWidget(value);
            controls->addLayout(group);
            connect(params, qOverload<int>(&QComboBox::activated), this, [this, value, i](int j) {
                QSignalBlocker block(value);
                value->setValue(qRound(track().rack[i].values[j] * 10000));
            });
            connect(value, &QSlider::sliderPressed, this, [this] { remember(); });
            connect(value, &QSlider::valueChanged, this, [this, params, i](int v) {
                track().rack[i].values[params->currentIndex()] = v * .0001f;
                modified();
            });
        } else
            for (int j = 0; j < int(slot.values.size()); ++j) {
                auto knob = new Dial(
                    slot.unit->params[j], slot.values[j],
                    slot.bypass ? QColor("#808995") : color(track().color), [this] { remember(); },
                    [this, i, j](float v) {
                        track().rack[i].values[j] = v;
                        modified();
                    });
                knob->setToolTip(knob->toolTip() + "   •   Right-click to automate");
                controlReaders.emplace_back([this, i, j, knob](Frame pos) {
                    knob->follow(parameterAt(track().rack[i], j, pos));
                });
                knob->setContextMenuPolicy(Qt::CustomContextMenu);
                connect(knob, &QWidget::customContextMenuRequested, this,
                        [this, i, j](QPoint) { view->showAutomation(sel.track, i, j); });
                controls->addWidget(knob);
            }
        module->setMinimumWidth(180);
        module->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(module, &QWidget::customContextMenuRequested, this, [this, i, module](QPoint pt) {
            if (take)
                return;
            QMenu menu;
            for (int delta : {-1, 1}) {
                if (i + delta < 0 || i + delta >= int(track().rack.size()))
                    continue;
                menu.addAction(delta < 0 ? "Move left" : "Move right", [this, i, delta] {
                    remember();
                    std::swap(track().rack[i], track().rack[i + delta]);
                    modified(true);
                });
            }
            menu.exec(module->mapToGlobal(pt));
        });
        row->addWidget(module);
    }
    row->addStretch();
    return scrollArea(strip);
}
QWidget* Window::mixer() {
    auto child = new QWidget;
    auto row = boxLayout<QHBoxLayout>(child, 10, 7, 8);
    for (int i = 0; i < int(p.tracks.size()); ++i) {
        auto strip = panel("module");
        strip->setFixedWidth(142);
        auto box = boxLayout<QVBoxLayout>(strip, 8, 6, 4);
        auto& t = p.tracks[i];
        auto name = label(t.name, "heading");
        name->setText(name->fontMetrics().elidedText(t.name, Qt::ElideRight, 122));
        name->setToolTip(t.name);
        name->setStyleSheet("color:" + color(t.color).name());
        box->addWidget(name);
        auto target = t.output < 0 ? QString("Master") : p.tracks[t.output].name;
        auto dest = button("", [this, i] { editRouting(i); });
        dest->setObjectName(QString("route%1").arg(i));
        dest->setStyleSheet("font-size:11px;padding:2px 4px;");
        dest->setText(dest->fontMetrics().elidedText(
            "→  " + target + (t.sends.empty() ? QString() : QString("   +%1").arg(t.sends.size())),
            Qt::ElideRight, 109));
        dest->setToolTip("Output   ·   " + target + "\nClick for sends and sidechains");
        dest->setEnabled(!take);
        box->addWidget(dest);
        auto pan = new QSlider(Qt::Horizontal);
        pan->setRange(-100, 100);
        pan->setValue(t.pan * 100);
        pan->setToolTip("Pan");
        box->addWidget(pan);
        auto gain = new QSlider(Qt::Vertical);
        gain->setRange(-600, 120);
        gain->setValue(t.db * 10);
        auto value = label(QString::number(t.db, 'f', 1) + " dB", "dim");
        controlReaders.emplace_back([this, i, pan, gain, value](Frame pos) {
            auto& t = p.tracks[i];
            followSlider(pan, qRound(t.balance.at(pos, t.pan) * 100));
            auto db = t.volume.at(pos, t.db);
            if (followSlider(gain, qRound(db * 10)))
                value->setText(QString::number(db, 'f', 1) + " dB");
        });
        for (auto* control : {gain, pan}) {
            control->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(control, &QWidget::customContextMenuRequested, this,
                    [this, i, control, gain](QPoint) {
                        view->showAutomation(i, -1, control == gain ? 0 : 1);
                    });
        }
        auto duo = new QHBoxLayout;
        duo->addWidget(gain);
        auto readout = new QVBoxLayout;
        readout->setSpacing(3);
        readout->addStretch();
        readout->addWidget(value);
        QString badge = t.voice == Voice::Return ? "RETURN"
                        : t.voice == Voice::Bus  ? "BUS"
                        : t.instrument()         ? "INSTRUMENT"
                                                 : "AUDIO";
        auto type = label(badge, "dim");
        type->setStyleSheet("font-size:10px;color:" + color(t.color).name());
        readout->addWidget(type);
        QStringList keys;
        for (auto& s : t.rack)
            if (s.sidechain >= 0)
                keys << QString::number(s.sidechain + 1);
        if (!keys.empty()) {
            auto side = label("KEY  " + keys.join(" · "), "dim");
            side->setMaximumWidth(75);
            side->setToolTip("Sidechain source tracks    ·    " + keys.join(", "));
            readout->addWidget(side);
        }
        readout->addStretch();
        duo->addLayout(readout, 1);
        auto level = new ChannelLevel;
        duo->addWidget(level);
        controlReaders.emplace_back([this, i, level](Frame) { level->follow(peaks[i]); });
        box->addLayout(duo, 1);
        auto flags = new QHBoxLayout;
        for (bool solo : {false, true}) {
            auto b = button(solo ? "S" : "M", [this, i, solo] {
                remember();
                auto& t = p.tracks[i];
                bool& v = solo ? t.solo : t.mute;
                v = !v;
                modified();
            });
            b->setCheckable(true);
            b->setChecked(solo ? t.solo : t.mute);
            flags->addWidget(b);
        }
        box->addLayout(flags);
        for (auto* v : {gain, pan})
            connect(v, &QSlider::sliderPressed, this, [this] { remember(); });
        connect(gain, &QSlider::valueChanged, this, [this, i, value](int v) {
            p.tracks[i].db = v * .1f;
            value->setText(QString::number(v * .1f, 'f', 1) + " dB");
            modified();
        });
        connect(pan, &QSlider::valueChanged, this, [this, i](int v) {
            p.tracks[i].pan = v * .01f;
            modified();
        });
        row->addWidget(strip);
    }
    row->addStretch();
    return scrollArea(child);
}
void Window::rack() {
    controlReaders.clear();
    if (contents) {
        lower->removeWidget(contents);
        contents->hide();
        contents->deleteLater();
    }
    roll = nullptr;
    int tab = tabs->currentIndex();
    add->setVisible(tab != 2);
    addBus->setVisible(tab == 2);
    addReturn->setVisible(tab == 2);
    add->setText(tab == 0 ? "+  Add effect" : "+  New pattern");
    if (tab == 2)
        contents = mixer();
    else {
        contents = new QWidget;
        auto row = boxLayout<QHBoxLayout>(contents);
        row->addWidget(inspector());
        if (tab == 0)
            row->addWidget(effects(), 1);
        else if (clip() && !clip()->sample) {
            roll = new Roll(*this);
            row->addWidget(roll, 1);
        } else {
            row->addSpacing(24);
            row->addWidget(label("Select a note clip or create a new pattern.", "dim"), 1);
        }
    }
    contents->setMinimumHeight(132);
    lower->addWidget(contents, 1);
}
void Window::updateLatency() {
    int samples = engine.latency();
    latencyLabel->setText(samples < 0 ? "PDC limit exceeded" : QString("PDC   %1 smp").arg(samples));
    latencyLabel->setToolTip(samples < 0 ? "Compensation disabled. Bypass high-latency inserts."
                                         : QString("Automatic plug-in delay compensation    ·    %1 ms")
                                               .arg(samples * 1000. / rate, 0, 'f', 2));
}
void Window::pulse() {
    engine.collect();
    ++tick;
    int interval = (engine.playing || left || right || input) ? 16 : 70;
    if (timer.interval() != interval)
        timer.setInterval(interval);
    for (auto& t : p.tracks)
        for (auto& s : t.rack)
            if (s.unit)
                s.unit->idle();
    syncPlugins();
    if (!take && !QApplication::activeModalWidget())
        protect([this] {
            if (engine.refreshLatency(p))
                updateLatency();
        });
    auto decay = [](float& v, std::atomic<float>& src) {
        v = std::max(v * .94f, src.exchange(0));
        if (v < .0001f)
            v = 0;
    };
    bool moving = engine.playing || left || right || input;
    for (size_t i = 0; i < p.tracks.size(); ++i) {
        decay(peaks[i], engine.meters.tracks[i]);
        moving |= peaks[i] > 0;
    }
    decay(left, engine.meters.left);
    decay(right, engine.meters.right);
    decay(input, engine.meters.input);
    if (moving || input)
        meter->update();
    if (engine.playing)
        view->follow();
    if (moving) {
        view->tick();
        if (roll)
            roll->update();
    }
    auto f = engine.position.load(), beat = p.beat();
    // Keep control animation on the GUI clock. These updates must never
    // write back into the manual values or push an undo entry.
    for (auto& read : controlReaders)
        read(f);
    counter->setText(clockText(f));
    musical->setText(QString("%1 . %2 . %3")
                         .arg(f / beat / 4 + 1, 3, 10, QChar('0'))
                         .arg(f / beat % 4 + 1)
                         .arg((f % beat) * 100 / beat, 2, 10, QChar('0')));
    if (tick % 6 == 1) {
        bool online = device.active();
        if (take && (take->failed || !device.captureActive())) {
            take->failed = true;
            stop();
        }
        if (!online && engine.playing) {
            engine.playing = false;
            refresh(false);
            message("Audio disconnected. Open Audio to reconnect.");
        }
        QString cap = device.captureActive()
                          ? QString("IN  %1 dB     ").arg(qRound(20 * std::log10(input + .00001f)))
                          : "";
        loadLabel->setText(online ? cap + QString("%1     48 kHz    %2 frames    DSP %3%    Drops %4")
                                              .arg(device.driver().toUpper())
                                              .arg(device.buffer())
                                              .arg(engine.loadPermille.load() / 10.)
                                              .arg(device.dropouts())
                                  : "AUDIO OFFLINE    ·    48 kHz");
    }
}
} // namespace fw

namespace fw {
void Window::pluginEditor(int i) {
    if (take || i >= int(track().rack.size()))
        return;
    auto& s = track().rack[i];
    if (!s.unit)
        return;
    engine.park();
    bool opened = s.unit->showEditor(s.values);
    engine.resume();
    if (!opened) {
        message(
            "Native editor unavailable. Check X11 or XWayland support, or use the generic controls.");
        return;
    }
    if (std::none_of(editors.begin(), editors.end(), [&](auto& e) { return e.lock() == s.unit; }))
        editors.push_back(s.unit);
    message("Native editor open    ·    " + s.desc.name);
}
void Window::restartPlugin(int i) {
    if (take || i >= int(track().rack.size()))
        return;
    protect([&] {
        auto& s = track().rack[i];
        auto restored = load(s.desc, s.state);
        if (restored.values.size() != s.values.size() ||
            (s.sidechain >= 0 && !restored.unit->acceptsSidechain))
            fail("Plug-in layout changed. Check this insert before reloading.");
        s.unit = std::move(restored.unit);
        modified(true);
        message("Restarted    ·    " + s.desc.name);
    });
}
void Window::syncPlugins() {
    if (take || QApplication::activeModalWidget())
        return;
    bool changed = false, failed = false;
    for (auto& t : p.tracks)
        for (auto& s : t.rack)
            if (s.unit && !s.desc.native()) {
                if (s.unit->failed && !s.unit->failureReported) {
                    s.unit->failureReported = true;
                    failed = true;
                    message(s.desc.name + " stopped. Open Effects to restart or bypass it.");
                }
                changed |= s.unit->collectEdits(s.values);
            }
    if (changed)
        modified(false);
    if (failed)
        refresh(true);
    std::erase_if(editors, [&](auto& ref) {
        auto unit = ref.lock();
        if (!unit)
            return true;
        for (auto& t : p.tracks)
            for (auto& s : t.rack)
                if (s.unit == unit)
                    return false;
        unit->closeEditor();
        return true;
    });
}
} // namespace fw
