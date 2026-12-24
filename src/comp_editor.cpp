#include "take_canvas.h"
#include "window.h"
#include <QtWidgets>

namespace fw {
namespace {
QStringList pickTakes(QWidget* parent) {
    return QFileDialog::getOpenFileNames(
        parent, "Import takes", QDir::homePath(),
        "Audio (*.wav *.flac *.aif *.aiff *.ogg *.mp3 *.au);;All files (*)");
}
std::vector<TakeLane> readTakes(const QStringList& files, Frame start, Frame available) {
    std::vector<TakeLane> lanes;
    for (auto& file : files) {
        auto sample = readAudio(file);
        lanes.push_back({QFileInfo(file).completeBaseName(), sample, 0, start,
                         start + std::min(sample->frames(), available)});
    }
    return lanes;
}

class CompEditor final : public QDialog {
    Engine& engine;
    const Project& project;
    Selection sel;
    const Clip& clip;
    const CompEdit original;
    CompEdit edit;
    std::vector<CompEdit> undo, redo;
    TakeCanvas* canvas;
    QLabel *details, *clock;
    QPushButton *play, *comp, *solo, *loop, *undoButton, *redoButton, *apply;
    QSpinBox* fade;
    Frame regionStart = 0, regionEnd = 0, playStart = 0, playEnd = 0;
    QTimer timer;

    bool changedAudio() const {
        if (edit.parts != original.parts)
            return true;
        if (edit.fadeMs == original.fadeMs)
            return false;
        return std::adjacent_find(edit.parts.begin(), edit.parts.end(), [](auto& a, auto& b) {
                   return a.end == b.begin;
               }) != edit.parts.end();
    }
    void publish(bool rewind = false) {
        Project p = project;
        p.loop = true;
        p.left = loop->isChecked() ? regionStart : clip.start;
        p.right = loop->isChecked() ? regionEnd : clip.end();
        p.click = false;
        for (auto& t : p.tracks) {
            t.monitor = false;
            if (solo->isChecked())
                t.solo = false;
        }
        auto& t = p.tracks[sel.track];
        auto& c = t.clips[sel.clip];
        auto preview = edit;
        int i = canvas->listening;
        if (i >= 0) {
            auto& lane = edit.lanes[i];
            auto start = std::max(clip.start, clip.start + lane.begin - clip.offset);
            auto end = std::min(clip.end(), clip.start + lane.end - clip.offset);
            if (p.left >= end || p.right <= start) {
                // A partial take misses the swipe. Audition just its available audio.
                loop->setChecked(false);
                p.left = start;
                p.right = end;
            } else {
                p.left = std::max(p.left, start);
                p.right = std::min(p.right, end);
            }
            preview.parts = {{lane.begin, lane.end, i}};
        }
        c.sample = compSample(std::move(preview));
        c.warp.reset();
        if (i >= 0 || changedAudio())
            c.vocal.reset();
        if (solo->isChecked()) {
            t.solo = true;
            t.mute = false;
            t.clips = {c};
        }
        engine.publish(p);
        playStart = p.left;
        playEnd = p.right;
        canvas->loopStart = playStart - clip.start + clip.offset;
        canvas->loopEnd = loop->isChecked() ? playEnd - clip.start + clip.offset : canvas->loopStart;
        if (rewind || engine.position < p.left || engine.position >= p.right)
            engine.seek(p.left);
        comp->setChecked(i < 0);
        canvas->refresh();
    }
    void transport(bool running) {
        engine.playing = running && play->isEnabled();
        play->setText(engine.playing ? "Pause" : "Play");
        play->setIcon(symbol(engine.playing ? "pause" : "play", color(0)));
    }
    void audition(int index) {
        if (canvas->listening == index)
            index = -1;
        if (index >= 0) {
            auto& lane = edit.lanes[index];
            Frame start = clip.start + lane.begin - clip.offset;
            Frame end = clip.start + lane.end - clip.offset;
            if (clip.start >= end || start >= clip.end())
                return;
        }
        canvas->listening = index;
        publish();
        if (index >= 0)
            transport(true);
    }
    void sync() {
        canvas->cancelDrag();
        QSignalBlocker b(fade);
        fade->setValue(edit.fadeMs);
        undoButton->setEnabled(!undo.empty());
        redoButton->setEnabled(!redo.empty());
        apply->setEnabled(!undo.empty());
        bool reset = bool(clip.vocal) && changedAudio();
        apply->setText(reset ? "Apply && clear tuning" : "Apply comp");
        details->setText(
            reset ? "The audio changed. Retune the new comp with V after applying."
            : edit.lanes.size() == 1
                ? "Add alternate recordings, then drag to choose a phrase."
                : "Swipe a take to use a phrase   ·   Drag a join to move it   ·   Alt ignores snap");
        canvas->listening = -1;
        publish();
    }
    void commit(CompEdit next) {
        if (undo.size() >= 64)
            undo.erase(undo.begin());
        undo.push_back(std::move(edit));
        redo.clear();
        edit = std::move(next);
        sync();
    }
    void history(bool forward) {
        auto& source = forward ? redo : undo;
        if (source.empty())
            return;
        (forward ? undo : redo).push_back(std::move(edit));
        edit = std::move(source.back());
        source.pop_back();
        sync();
    }
    void swipe(int lane, Frame a, Frame b) {
        if (lane < 0 || lane >= int(edit.lanes.size()))
            return;
        auto& t = edit.lanes[lane];
        a = std::max(a, t.begin);
        b = std::min(b, t.end);
        if (a >= b)
            return;
        regionStart = clip.start + a - clip.offset;
        regionEnd = clip.start + b - clip.offset;
        loop->setEnabled(true);
        auto next = edit;
        if (chooseTake(next, lane, a, b))
            commit(std::move(next));
        else
            audition(-1);
        if (loop->isChecked())
            engine.seek(regionStart);
    }
    void addTakes() {
        auto files = pickTakes(this);
        if (files.empty())
            return;
        try {
            auto extra = readTakes(files, clip.offset, clip.length);
            auto next = edit;
            next.lanes.insert(next.lanes.end(), extra.begin(), extra.end());
            commit(std::move(next));
            canvas->revealLast();
        } catch (const std::exception& ex) {
            QMessageBox::warning(this, "Import takes", QString::fromUtf8(ex.what()));
        }
    }
    void setup(bool active);

  public:
    CompEditor(Engine& engine, const Project& project, Selection sel, bool active, QWidget* parent)
        : QDialog(parent), engine(engine), project(project), sel(sel),
          clip(project.tracks.at(sel.track).clips.at(sel.clip)), original(clipTakes(clip)),
          edit(original) {
        setup(active);
        engine.seek(clip.start);
        sync();
        connect(&timer, &QTimer::timeout, this, [this] {
            auto pos = this->engine.position.load();
            canvas->tick(pos - clip.start + clip.offset);
            clock->setText(clockText(std::max(Frame(0), pos - clip.start)));
        });
        timer.start(25);
    }
    Clip result() const {
        auto c = clip;
        c.sample = compSample(edit);
        c.warp.reset();
        if (changedAudio())
            c.vocal.reset();
        return c;
    }
};
void CompEditor::setup(bool active) {
    setObjectName("compEditor");
    setWindowTitle("Take lanes   —   Fretwork");
    resize(1130, std::min(820, 328 + std::max(3, int(edit.lanes.size())) * TakeCanvas::row));
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto bar = [root](QString name, int y) {
        auto panel = new QFrame;
        panel->setObjectName(name);
        auto layout = new QHBoxLayout(panel);
        layout->setContentsMargins(16, y, 16, y);
        layout->setSpacing(8);
        root->addWidget(panel);
        return layout;
    };
    auto label = [](QHBoxLayout* row, QString text, QString name = {}) {
        auto l = new QLabel(text);
        l->setTextFormat(Qt::PlainText);
        l->setObjectName(name);
        row->addWidget(l);
        return l;
    };
    auto button = [this](QHBoxLayout* row, QString name, QString title, QString tip, auto fn) {
        auto b = new QPushButton(title);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        b->setFocusPolicy(Qt::NoFocus);
        connect(b, &QPushButton::clicked, this, fn);
        row->addWidget(b);
        return b;
    };
    auto shortcut = [this](QKeySequence key, auto fn) {
        connect(new QShortcut(key, this), &QShortcut::activated, this, fn);
    };
    auto header = bar("transport", 12);
    label(header, "")->setPixmap(symbol("takes", color(0)).pixmap(24, 24));
    label(header, "Take lanes", "big");
    header->addSpacing(6);
    label(header, fontMetrics().elidedText(clip.name, Qt::ElideRight, 220));
    header->addStretch();
    clock = label(header, "00:00.000", "beat");
    header->addSpacing(6);
    play = button(header, "compPlay", "Play",
                  active ? "Play / pause   Space" : "Open Audio to enable playback",
                  [this] { transport(!engine.playing); });
    play->setFixedWidth(88);
    play->setEnabled(active);
    transport(false);
    shortcut(Qt::Key_Space, [this] { play->click(); });
    auto home =
        button(header, "compHome", "", "Return to start   Home", [this] { engine.seek(playStart); });
    home->setIcon(symbol("home"));
    shortcut(Qt::Key_Home, [home] { home->click(); });
    header->addSpacing(6);
    comp = button(header, "playComp", "Hear comp", "Return from a take to the comp",
                  [this] { audition(-1); });
    comp->setCheckable(true);
    solo = button(header, "compSolo", "Solo clip", "Hear this clip without the rest of the mix",
                  [this] { publish(); });
    solo->setCheckable(true);
    loop = button(header, "loopSwipe", "Loop swipe", "Repeat the last chosen phrase   L",
                  [this] { publish(true); });
    loop->setCheckable(true);
    loop->setEnabled(false);
    shortcut(Qt::Key_L, [this] { loop->click(); });
    auto tools = bar("tools", 9);
    button(tools, "addTakes", " Add takes…", "Align files to the start of this clip", [this] {
        addTakes();
    })->setIcon(symbol("plus", color(0)));
    tools->addSpacing(12);
    label(tools, "CROSSFADE", "dim");
    fade = new QSpinBox;
    fade->setObjectName("crossfade");
    fade->setRange(0, 100);
    fade->setSuffix(" ms");
    fade->setKeyboardTracking(false);
    fade->setToolTip("Smooth joins using available audio from both takes");
    tools->addWidget(fade);
    connect(fade, qOverload<int>(&QSpinBox::valueChanged), this, [this](int v) {
        auto next = edit;
        next.fadeMs = v;
        commit(std::move(next));
    });
    tools->addSpacing(8);
    label(tools, "SNAP", "dim");
    auto snap = new QComboBox;
    snap->setObjectName("compSnap");
    snap->addItems({"Free", "1/32", "1/16", "1/8", "Beat", "Bar"});
    snap->setFixedWidth(91);
    tools->addWidget(snap);
    connect(snap, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) {
        Frame b = project.beat();
        canvas->grid = std::array<Frame, 6>{0, b / 8, b / 4, b / 2, b, b * 4}.at(i);
    });
    tools->addStretch();
    undoButton = button(tools, "undoComp", "", "Undo   Ctrl+Z", [this] { history(false); });
    undoButton->setIcon(symbol("undo"));
    redoButton = button(tools, "redoComp", "", "Redo   Ctrl+Shift+Z", [this] { history(true); });
    redoButton->setIcon(symbol("redo"));
    shortcut(QKeySequence::Undo, [this] { history(false); });
    shortcut(QKeySequence("Ctrl+Shift+Z"), [this] { history(true); });
    tools->addSpacing(10);
    button(tools, "compOut", "", "Zoom out", [this] { canvas->zoom(.67); })->setIcon(symbol("minus"));
    button(tools, "compIn", "", "Zoom in", [this] { canvas->zoom(1.5); })->setIcon(symbol("plus"));
    auto fit =
        button(tools, "compFit", "Fit", "Fit the entire clip   F", [this] { canvas->zoom(1e-7); });
    shortcut(Qt::Key_F, [fit] { fit->click(); });
    canvas = new TakeCanvas(edit, clip, project.beat());
    root->addWidget(canvas, 1);
    canvas->setFocus();
    canvas->choose = [this](int i, Frame a, Frame b) { swipe(i, a, b); };
    canvas->listen = [this](int i) { audition(i); };
    canvas->seek = [this](Frame at) {
        Frame pos = clip.start + at - clip.offset;
        if (loop->isChecked() && (pos < regionStart || pos >= regionEnd)) {
            loop->setChecked(false);
            publish();
        }
        if (pos < playStart || pos >= playEnd)
            audition(-1);
        engine.seek(pos);
    };
    canvas->rename = [this](int i) {
        auto title =
            QInputDialog::getText(this, "Rename take", "Name", QLineEdit::Normal, edit.lanes.at(i).name)
                .trimmed();
        if (title.isEmpty() || title == edit.lanes[i].name)
            return;
        auto next = edit;
        next.lanes[i].name = title;
        commit(std::move(next));
    };
    auto footer = bar("status", 12);
    details = label(footer, "");
    details->setMinimumWidth(0);
    footer->addStretch();
    button(footer, "cancelComp", "Cancel", "Discard this editing session   Esc", [this] { reject(); });
    apply = button(footer, "primary", "Apply comp", "Commit as a single undoable edit",
                   [this] { accept(); });
    apply->setStyleSheet(
        "QPushButton:disabled { background:#303740; color:#95a2b2; border-color:#424a56; }");
}
} // namespace

void Window::editComp() {
    if (take) {
        message("Stop recording to edit takes.");
        return;
    }
    if (!clip() && track().voice == Voice::Audio) {
        auto& clips = track().clips;
        auto at = engine.position.load();
        for (int i = int(clips.size()) - 1; i >= 0; --i)
            if (clips[i].sample &&
                (clips.size() == 1 || (at >= clips[i].start && at < clips[i].end()))) {
                select(sel.track, i);
                break;
            }
    }
    if (!clip() || !clip()->sample) {
        message("Select an audio clip, record a loop with Shift+R or use Takes → Import as takes.");
        return;
    }
    engine.playing = false;
    auto before = engine.position.load();
    protect([&] {
        CompEditor dialog(engine, p, sel, device.active(), this);
        auto outcome = dialog.exec();
        engine.playing = false;
        if (outcome == QDialog::Accepted) {
            auto result = dialog.result();
            remember();
            *clip() = std::move(result);
            modified(true);
            message("Comp applied    ·    C to revisit the takes");
        }
    });
    engine.playing = false;
    engine.publish(p);
    engine.seek(before);
    refresh(false);
}
void Window::importTakes(QStringList files) {
    if (take)
        return;
    if (files.isEmpty())
        files = pickTakes(this);
    if (files.isEmpty())
        return;
    protect([&] {
        bool newTrack = track().voice != Voice::Audio || !track().clips.empty();
        if (newTrack && p.tracks.size() >= maxTracks)
            fail("Too many tracks");
        CompEdit e;
        e.lanes = readTakes(files, 0, maxSample);
        for (auto& t : e.lanes)
            e.length = std::max(e.length, t.end);
        for (int i = int(e.lanes.size()) - 1; i >= 0; --i)
            chooseTake(e, i, 0, e.length);
        Clip c;
        c.start = snapped(engine.position);
        c.length = e.length;
        c.name = e.lanes.front().name + " comp";
        if (c.end() > maxTime)
            fail("Audio extends past session limit");
        c.sample = compSample(std::move(e));
        remember();
        if (newTrack) {
            Track t;
            t.name = c.name;
            t.color = p.tracks.size() % 8;
            sel.track = int(p.tracks.size());
            p.tracks.push_back(std::move(t));
        }
        sel.clip = 0;
        track().clips.push_back(std::move(c));
        modified(true);
        view->fit();
        message(QString("Imported %1 take lanes    ·    Press C to comp").arg(files.size()));
    });
}
} // namespace fw
