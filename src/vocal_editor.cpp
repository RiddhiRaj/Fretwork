#include "crepe.h"
#include "pitch_canvas.h"
#include "window.h"
#include <QtWidgets>
#include <future>

namespace fw {
namespace {
using Layer = std::shared_ptr<const VocalLayer>;
struct Preset {
    QString name;
    int strength, expression, glide, formant;
};
const std::array presets{Preset{"Natural", 90, 70, 45, 0}, Preset{"Warm lead", 85, 82, 65, -85},
                         Preset{"Gentle", 58, 94, 90, 0}, Preset{"Hard tune", 100, 0, 0, 0}};

class VocalEditor final : public QDialog {
    Engine& engine;
    const Project& project;
    const Selection sel;
    const Clip& clip;
    VocalEdit edit;
    std::vector<VocalEdit> undo, redo;
    std::shared_ptr<VocalJob> job;
    std::future<Layer> work;
    QTimer poll, debounce;
    bool pending = false, analyzing = false;
    PitchDevice fullDevice = PitchDevice::Starting;
    QString fallbackReason;
    Frame loopStart = 0, loopEnd = 0;
    PitchCanvas* canvas;
    QStackedWidget* pages;
    QWidget* controls;
    QComboBox *key, *scale, *preset, *detector;
    QPushButton* cancelScan;
    QLabel *info, *progress, *noteInfo;
    QPushButton *apply, *play, *original, *solo, *loopNote, *back, *forward, *split, *merge, *bypass,
        *reset;
    struct Parameter {
        const char* name;
        const char* unit;
        int VocalEdit::*member;
        int min, max;
        const char* help;
        QSlider* slider = nullptr;
        QLabel* label = nullptr;
        bool adjusting = false;
    };
    std::array<Parameter, 4> params{
        {{"Strength", "%", &VocalEdit::strength, 0, 100, "How far the pitch moves toward the target"},
         {"Expression", "%", &VocalEdit::expression, 0, 100, "Keep original vibrato and pitch bends"},
         {"Glide", " ms", &VocalEdit::glide, 0, 200, "Smooth transitions between corrected notes"},
         {"Formants", " ct", &VocalEdit::formant, -300, 300,
          "Shift vocal tone independently of pitch. Lower values sound darker."}}};

    void setup(bool active);
    void preview();
    void tick();
    void begin(bool analyze);
    void initialize();
    void scanFailed(QString reason);
    void ready();
    void sync();
    void checkpoint();
    void history(bool next);
    void updateNote();
    void action(PitchCanvas::Action);
    void change();

  public:
    Layer layer;
    VocalEditor(Engine& engine, const Project& project, Selection sel, bool active, QWidget* parent)
        : QDialog(parent), engine(engine), project(project), sel(sel),
          clip(project.tracks.at(sel.track).clips.at(sel.clip)), layer(clip.vocal) {
        setup(active);
        loopStart = clip.start;
        loopEnd = clip.end();
        debounce.setSingleShot(true);
        connect(&poll, &QTimer::timeout, this, [this] { tick(); });
        poll.start(25);
        engine.seek(clip.start);
        preview();
        if (layer)
            initialize();
        else {
            if (QSettings().value("useFullPitch", false).toBool() && fullPitchInstalled())
                detector->setCurrentIndex(1);
            begin(true);
        }
    }
    ~VocalEditor() override {
        if (job)
            job->cancelled = true;
    }
};

QLabel* label(QString text, QString style = {}) {
    auto* l = new QLabel(text);
    l->setObjectName(style);
    return l;
}
QHBoxLayout* row(QVBoxLayout* parent, QString style, int padding = 10) {
    auto panel = new QFrame;
    panel->setObjectName(style);
    auto h = new QHBoxLayout(panel);
    h->setContentsMargins(16, padding, 16, padding);
    h->setSpacing(8);
    parent->addWidget(panel);
    return h;
}
void VocalEditor::setup(bool active) {
    setObjectName("vocalEditor");
    setWindowTitle("Vocal pitch   —   Fretwork");
    resize(1100, 720);
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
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
    auto top = row(root, "transport", 12);
    auto icon = label("");
    icon->setPixmap(symbol("wave", color(0)).pixmap(25, 25));
    top->addWidget(icon);
    top->addWidget(label("Vocal pitch", "big"));
    top->addSpacing(8);
    auto name = label(fontMetrics().elidedText(clip.name, Qt::ElideRight, 245));
    name->setTextFormat(Qt::PlainText);
    top->addWidget(name);
    top->addStretch();
    play = button(top, "previewPlay", "Play",
                  active ? "Loop this clip    Space" : "Open Audio to enable playback", [this] {
                      engine.playing = !engine.playing;
                      play->setIcon(symbol(engine.playing ? "pause" : "play", color(0)));
                      play->setText(engine.playing ? "Pause" : "Play");
                  });
    play->setFixedWidth(92);
    play->setIcon(symbol("play", color(0)));
    play->setEnabled(active);
    shortcut(Qt::Key_Space, [this] { play->click(); });
    auto home =
        button(top, "rewind", "", "Return to loop start    Home", [this] { engine.seek(loopStart); });
    home->setIcon(symbol("home"));
    shortcut(Qt::Key_Home, [home] { home->click(); });
    top->addSpacing(8);
    original = button(top, "original", "Original", "Compare against the uncorrected take    A",
                      [this] { preview(); });
    original->setCheckable(true);
    shortcut(Qt::Key_A, [this] { original->click(); });
    solo =
        button(top, "solo", "Solo clip", "Turn off to hear the rest of the mix", [this] { preview(); });
    solo->setCheckable(true);
    solo->setChecked(true);
    loopNote = button(top, "loopNote", "Loop note", "Repeat just the selected note    L",
                      [this] { updateNote(); });
    loopNote->setCheckable(true);
    loopNote->setEnabled(false);
    shortcut(Qt::Key_L, [this] { loopNote->click(); });
    pages = new QStackedWidget;
    root->addWidget(pages, 1);
    progress = label("Analyzing vocal pitch…", "heading");
    progress->setObjectName("analysisProgress");
    progress->setStyleSheet("font-size:16px;color:#c6d6e2;");
    progress->setAlignment(Qt::AlignCenter);
    progress->setWordWrap(true);
    pages->addWidget(progress);
    controls = new QWidget;
    pages->addWidget(controls);
    auto area = new QVBoxLayout(controls);
    area->setContentsMargins(0, 0, 0, 0);
    area->setSpacing(0);
    auto tools = row(area, "tools");
    tools->addWidget(label("KEY", "dim"));
    key = new QComboBox;
    key->setObjectName("pitchKey");
    key->addItems({"C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"});
    tools->addWidget(key);
    scale = new QComboBox;
    scale->setObjectName("pitchScale");
    scale->addItems({"Chromatic", "Major", "Natural minor", "Major pentatonic", "Minor pentatonic"});
    tools->addWidget(scale);
    tools->addSpacing(10);
    tools->addWidget(label("STYLE", "dim"));
    preset = new QComboBox;
    preset->setObjectName("pitchStyle");
    for (auto& p : presets)
        preset->addItem(p.name);
    preset->setPlaceholderText("Custom");
    preset->setMinimumWidth(120);
    tools->addWidget(preset);
    connect(key, qOverload<int>(&QComboBox::activated), this, [this](int i) {
        checkpoint();
        edit.key = i;
        change();
    });
    connect(scale, qOverload<int>(&QComboBox::activated), this, [this](int i) {
        checkpoint();
        edit.scale = Scale(i);
        change();
    });
    connect(preset, qOverload<int>(&QComboBox::activated), this, [this](int i) {
        if (i < 0)
            return;
        checkpoint();
        auto p = presets.at(i);
        edit.strength = p.strength;
        edit.expression = p.expression;
        edit.glide = p.glide;
        edit.formant = p.formant;
        change();
    });
    tools->addStretch();
    back = button(tools, "vocalUndo", "", "Undo   Ctrl+Z", [this] { history(false); });
    back->setIcon(symbol("undo"));
    forward = button(tools, "vocalRedo", "", "Redo   Ctrl+Shift+Z", [this] { history(true); });
    forward->setIcon(symbol("redo"));
    shortcut(QKeySequence::Undo, [this] { back->click(); });
    shortcut(QKeySequence("Ctrl+Shift+Z"), [this] { forward->click(); });
    tools->addSpacing(8);
    button(tools, "zoomOut", "", "Zoom out", [this] { canvas->zoom(.67); })->setIcon(symbol("minus"));
    button(tools, "zoomIn", "", "Zoom in", [this] { canvas->zoom(1.5); })->setIcon(symbol("plus"));
    button(tools, "fit", "Fit", "Fit visible notes    F", [this] { canvas->fit(); });
    shortcut(Qt::Key_F, [this] { canvas->fit(); });
    auto scroll = new QScrollBar(Qt::Horizontal);
    canvas = new PitchCanvas(clip, edit, *scroll);
    canvas->checkpoint = [this] { checkpoint(); };
    canvas->changed = [this] { change(); };
    canvas->selection = [this] { updateNote(); };
    canvas->action = [this](auto id) { action(id); };
    canvas->seek = [this](Frame at) {
        if (at < loopStart || at >= loopEnd)
            loopNote->click();
        engine.seek(at);
    };
    area->addWidget(canvas, 1);
    area->addWidget(scroll);
    auto notes = row(area, "transport", 8);
    noteInfo = label("Select a note", "heading");
    notes->addWidget(noteInfo, 1);
    split = button(notes, "splitNote", "Split", "Split at the selected point inside a note",
                   [this] { action(PitchCanvas::Split); });
    merge = button(notes, "mergeNote", "Merge right",
                   "Combine adjacent notes using the left note’s settings",
                   [this] { action(PitchCanvas::Merge); });
    bypass = button(notes, "bypassNote", "Bypass", "Leave this note unchanged",
                    [this] { action(PitchCanvas::Bypass); });
    bypass->setCheckable(true);
    reset = button(notes, "resetNote", "Follow scale", "Clear manual pitch and bypass    Double-click",
                   [this] { action(PitchCanvas::Reset); });
    notes->addSpacing(20);
    auto legend = label(
        "<span style='color:#ffb86d'>━</span>  Original  &nbsp; <span style='color:#e4fff8'>━</span>  "
        "Tuned  &nbsp; <span style='color:#c2a4ff'>■</span>  Manual");
    notes->addWidget(legend);
    auto knobs = row(area, "rack", 16);
    knobs->setSpacing(26);
    for (auto& param : params) {
        auto column = new QVBoxLayout;
        column->setSpacing(10);
        auto caption = new QHBoxLayout;
        caption->addWidget(label(param.name, "heading"));
        caption->addStretch();
        param.label = label("", "beat");
        caption->addWidget(param.label);
        column->addLayout(caption);
        param.slider = new QSlider(Qt::Horizontal);
        param.slider->setObjectName(param.name);
        param.slider->setRange(param.min, param.max);
        param.slider->setToolTip(param.help);
        column->addWidget(param.slider);
        knobs->addLayout(column, 1);
        connect(param.slider, &QSlider::sliderReleased, this, [&param] { param.adjusting = false; });
        connect(param.slider, &QSlider::valueChanged, this, [this, &param](int v) {
            if (!param.adjusting)
                checkpoint();
            param.adjusting = param.slider->isSliderDown();
            edit.*param.member = v;
            change();
        });
    }
    auto footer = row(root, "status", 12);
    footer->addWidget(label("DETECTOR", "dim"));
    detector = new QComboBox;
    detector->setObjectName("pitchDetector");
    detector->addItems({"Tiny · CPU", "Full · Auto"});
    detector->setMinimumWidth(125);
    detector->setToolTip("Change detector to rescan the dry clip. Full uses the GPU when available. "
                         "Ctrl+Z restores prior notes.");
    footer->addWidget(detector);
    connect(detector, qOverload<int>(&QComboBox::activated), this, [this](int index) {
        if (index < 0 || analyzing || pending || work.valid())
            return;
        if (layer && int(edit.model) == index && edit.offset == clip.offset &&
            edit.length == clip.length)
            return;
        if (index == 1 && !fullPitchInstalled()) {
            detector->setCurrentIndex(layer ? int(edit.model) : 0);
            info->setText("Full is optional. Run tools/install-crepe-full to install it.");
            return;
        }
        detector->setCurrentIndex(index);
        begin(true);
    });
    cancelScan = button(footer, "cancelScan", "Stop scan", "Return to previous analysis", [this] {
        if (analyzing && job)
            job->cancelled = true;
    });
    cancelScan->hide();
    footer->addSpacing(6);
    info = label("Detecting notes on this computer…");
    info->setTextFormat(Qt::PlainText);
    info->setMinimumWidth(0);
    info->setObjectName("vocalStatus");
    footer->addWidget(info, 1);
    if (clip.vocal)
        button(footer, "removeTuning", "Remove tuning", "Restore the original take", [this] {
            layer.reset();
            accept();
        });
    button(footer, "cancelTuning", "Cancel", "Discard edits    Esc", [this] { reject(); });
    apply = button(footer, "primary", "Apply tuning", "Apply to this clip only", [this] { accept(); });
    apply->setStyleSheet(
        "QPushButton:disabled { background:#303740; color:#95a2b2; border-color:#424a56; }");
    apply->setEnabled(false);
    original->setEnabled(false);
    back->setEnabled(false);
    forward->setEnabled(false);
}

void VocalEditor::preview() {
    Project audition = project;
    audition.left = loopStart;
    audition.right = loopEnd;
    audition.loop = true;
    audition.click = false;
    for (auto& track : audition.tracks) {
        track.monitor = false;
        if (solo->isChecked())
            track.solo = false;
    }
    auto& track = audition.tracks[sel.track];
    track.clips[sel.clip].vocal = original->isChecked() ? nullptr : layer;
    if (solo->isChecked()) {
        track.mute = false;
        track.solo = true;
        track.clips = {track.clips[sel.clip]};
    }
    engine.publish(audition);
}
void VocalEditor::begin(bool analyze) {
    pending = false;
    analyzing = analyze;
    detector->setEnabled(false);
    apply->setEnabled(false);
    auto model = detector->currentIndex() == 1 ? PitchModel::Full : PitchModel::Tiny;
    if (analyze) {
        pages->setCurrentWidget(progress);
        progress->setText("Starting vocal analysis…");
        cancelScan->setText(layer ? "Stop scan" : "Use Tiny");
        cancelScan->setToolTip(layer ? "Return to previous analysis"
                                     : "Cancel Full and switch to the built-in CPU detector");
        cancelScan->setVisible(bool(layer) || model == PitchModel::Full);
        info->setText("Analyzing the original clip locally…");
    }
    job = std::make_shared<VocalJob>();
    try {
        work = std::async(std::launch::async,
                          [source = clip.sample, offset = clip.offset, length = clip.length, job = job,
                           analyze, model, e = edit]() mutable -> Layer {
                              if (analyze) {
                                  auto fresh = detectVoice(*source, offset, length, *job, model);
                                  if (!e.notes.empty() && !job->cancelled)
                                      retainVocalEdits(fresh, e);
                                  e = std::move(fresh);
                              }
                              if (job->cancelled || e.notes.empty())
                                  return {};
                              return renderVoice(*source, e, job.get());
                          });
    } catch (const std::exception& ex) {
        scanFailed(QString::fromUtf8(ex.what()));
    }
}

void VocalEditor::scanFailed(QString reason) {
    cancelScan->hide();
    detector->setEnabled(true);
    detector->setCurrentIndex(layer ? int(edit.model) : 0);
    if (layer) {
        pages->setCurrentWidget(controls);
        apply->setEnabled(analyzing);
        info->setText(reason);
        info->setToolTip(reason);
    } else {
        progress->setText(reason);
        info->setText("The original clip is unchanged.");
    }
    analyzing = false;
}
void VocalEditor::ready() {
    detector->setEnabled(true);
    apply->setEnabled(true);
    info->setToolTip({});
    info->setText("Drag to retune   ·   Shift for cents   ·   Double-click to reset");
    if (!fallbackReason.isEmpty()) {
        info->setText("Full was unavailable. Using Tiny. Hover for details.");
        info->setToolTip(fallbackReason);
        fallbackReason.clear();
    }
}
void VocalEditor::initialize() {
    edit = layer->edit;
    analyzing = false;
    cancelScan->hide();
    pages->setCurrentWidget(controls);
    canvas->current = -1;
    canvas->fit(true);
    canvas->setFocus();
    sync();
    original->setEnabled(true);
    ready();
}
void VocalEditor::tick() {
    canvas->tick(engine.position);
    if (work.valid()) {
        if (analyzing) {
            QString detectorName = "CREPE Tiny";
            if (detector->currentIndex() == 1) {
                detectorName = "CREPE Full";
                if (job->device == PitchDevice::GPU)
                    detectorName += " · GPU";
                if (job->device == PitchDevice::CPU)
                    detectorName += " · CPU";
            }
            progress->setText(QString("%1    %2%").arg(detectorName).arg(job->progress.load()));
        }
        if (work.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
            return;
        try {
            auto result = work.get();
            if (!pending) {
                if (job->cancelled && analyzing && !layer && detector->currentIndex() == 1) {
                    detector->setCurrentIndex(0);
                    begin(true);
                    return;
                }
                if (!result || job->cancelled) {
                    scanFailed(job->cancelled
                                   ? "Scan stopped. Your last edit is unchanged."
                                   : "No sustained notes found. Try a dry recording of one voice.");
                    return;
                }
                if (analyzing && layer)
                    checkpoint();
                layer = std::move(result);
                if (analyzing) {
                    if (layer->edit.model == PitchModel::Full)
                        fullDevice = job->device.load();
                    initialize();
                } else
                    ready();
                preview();
            }
        } catch (const std::exception& ex) {
            if (!pending) {
                if (analyzing && !layer && detector->currentIndex() == 1) {
                    fallbackReason = QString::fromUtf8(ex.what());
                    detector->setCurrentIndex(0);
                    begin(true);
                    info->setText("Full is unavailable. Falling back to Tiny.");
                    info->setToolTip(fallbackReason);
                    return;
                }
                scanFailed(QString::fromUtf8(ex.what()));
            }
        }
    }
    if (pending && !debounce.isActive())
        begin(false);
}
void VocalEditor::sync() {
    detector->setItemText(1, fullDevice == PitchDevice::GPU   ? "Full · GPU"
                             : fullDevice == PitchDevice::CPU ? "Full · CPU"
                             : edit.model == PitchModel::Full ? "Full · Saved"
                                                              : "Full · Auto");
    detector->setCurrentIndex(int(edit.model));
    key->setCurrentIndex(edit.key);
    scale->setCurrentIndex(int(edit.scale));
    int index = -1;
    for (int i = 0; i < int(presets.size()); ++i) {
        auto& p = presets[i];
        if (p.strength == edit.strength && p.expression == edit.expression && p.glide == edit.glide &&
            p.formant == edit.formant)
            index = i;
    }
    preset->setCurrentIndex(index);
    for (auto& p : params) {
        QSignalBlocker blocker(p.slider);
        auto value = edit.*p.member;
        p.slider->setValue(value);
        p.label->setText(QString::number(value) + p.unit);
    }
    back->setEnabled(!undo.empty());
    forward->setEnabled(!redo.empty());
    canvas->refresh();
    updateNote();
}
void VocalEditor::checkpoint() {
    if (undo.size() >= 32)
        undo.erase(undo.begin());
    undo.push_back(edit);
    redo.clear();
    apply->setEnabled(false);
}
void VocalEditor::history(bool next) {
    if (analyzing)
        return;
    auto& source = next ? redo : undo;
    if (source.empty())
        return;
    (next ? undo : redo).push_back(std::move(edit));
    edit = std::move(source.back());
    source.pop_back();
    canvas->current = -1;
    change();
}
void VocalEditor::change() {
    if (work.valid())
        job->cancelled = true;
    pending = true;
    detector->setEnabled(false);
    apply->setEnabled(false);
    debounce.start(45);
    info->setText("Updating preview…");
    sync();
}
void VocalEditor::updateNote() {
    int i = canvas->current;
    auto n = i >= 0 ? &edit.notes.at(i) : nullptr;
    loopNote->setEnabled(n);
    if (!n)
        loopNote->setChecked(false);
    Frame from = clip.start, to = clip.end();
    if (n && loopNote->isChecked()) {
        Frame base = clip.start + edit.offset - clip.offset;
        from = std::max(from, base + n->begin * pitchHop - rate / 12);
        to = std::min(to, base + n->end * pitchHop + rate / 12);
    }
    if (from != loopStart || to != loopEnd) {
        loopStart = from;
        loopEnd = to;
        preview();
        if (loopNote->isChecked())
            engine.seek(loopStart);
    }
    if (n) {
        auto describe = [](float v) {
            int note = qRound(v), cents = qRound((v - note) * 100);
            auto label = pitchLabel(note);
            if (cents)
                label += (cents > 0 ? " +" : " ") + QString::number(cents) + " ct";
            return label;
        };
        noteInfo->setText(describe(n->center) + "    →    " +
                          (n->bypass ? "Dry" : describe(vocalTarget(edit, *n))));
    } else {
        int visible = 0;
        for (auto& note : edit.notes) {
            if (edit.offset + note.begin * pitchHop < clip.offset + clip.length &&
                edit.offset + note.end * pitchHop > clip.offset)
                ++visible;
        }
        noteInfo->setText(QString("%1 notes").arg(visible));
    }
    split->setEnabled(n && canvas->cut - n->begin >= 2 && n->end - canvas->cut >= 2);
    merge->setEnabled(n && i + 1 < int(edit.notes.size()) && edit.notes[i + 1].begin == n->end);
    bypass->setEnabled(n);
    bypass->setChecked(n && n->bypass);
    reset->setEnabled(n && (n->bypass || n->manual));
}
void VocalEditor::action(PitchCanvas::Action id) {
    int i = canvas->current;
    if (i < 0)
        return;
    auto& n = edit.notes.at(i);
    if (id == PitchCanvas::Reset && !n.bypass && !n.manual)
        return;
    if ((id == PitchCanvas::Split && !split->isEnabled()) ||
        (id == PitchCanvas::Merge && !merge->isEnabled()))
        return;
    checkpoint();
    switch (id) {
    case PitchCanvas::Split:
        splitVocalNote(edit, i, canvas->cut);
        break;
    case PitchCanvas::Merge:
        mergeVocalNote(edit, i);
        break;
    case PitchCanvas::Reset:
        n.manual = 0;
        n.bypass = false;
        break;
    case PitchCanvas::Bypass:
        n.bypass = !n.bypass;
        break;
    }
    change();
}
} // namespace

void Window::editVocals() {
    if (take) {
        message("Stop recording before editing vocal pitch.");
        return;
    }
    if (!clip()) {
        auto& clips = track().clips;
        auto at = engine.position.load();
        for (int i = 0; i < int(clips.size()); ++i)
            if (clips[i].sample &&
                (clips.size() == 1 || (at >= clips[i].start && at < clips[i].end()))) {
                select(sel.track, i);
                break;
            }
    }
    if (!clip() || !clip()->sample) {
        message("Select a recorded solo vocal, or try File → Vocal pitch demo.");
        return;
    }
    engine.playing = false;
    auto before = engine.position.load();
    protect([&] {
        VocalEditor dialog(engine, p, sel, device.active(), this);
        if (dialog.exec() == QDialog::Accepted && clip()->vocal != dialog.layer) {
            remember();
            clip()->vocal = dialog.layer;
            if (dialog.layer)
                QSettings().setValue("useFullPitch", dialog.layer->edit.model == PitchModel::Full);
            modified(true);
            message(dialog.layer ? "Vocal tuning applied    ·    V to edit again"
                                 : "Vocal tuning removed");
        }
    });
    engine.playing = false;
    engine.publish(p);
    engine.seek(before);
    refresh(false);
}
} // namespace fw
