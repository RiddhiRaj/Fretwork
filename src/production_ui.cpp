#include "warp.h"
#include "window.h"
#include <QtWidgets>
#include <future>
namespace fw {
namespace {
QPushButton* action(QString text, QString id = {}) {
    auto b = new QPushButton(text);
    b->setAutoDefault(false);
    b->setObjectName(id);
    return b;
}
QLabel* caption(QString text, QString style = "dim") {
    auto label = new QLabel(text);
    label->setObjectName(style);
    return label;
}
QDoubleSpinBox* number(double low, double high, double value, QString suffix) {
    auto box = new QDoubleSpinBox;
    box->setRange(low, high);
    box->setDecimals(2);
    box->setValue(value);
    box->setSuffix(suffix);
    box->setKeyboardTracking(false);
    return box;
}
class WarpCanvas final : public QWidget {
    Warp& edit;
    int drag = -1;
    int pixel(Frame at, Frame length) const { return 14 + int(double(at) * (width() - 28) / length); }
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        g.fillRect(rect(), QColor("#12181f"));
        auto& m = edit.markers;
        auto [input, output] = m.back();
        int mid = height() / 2;
        for (int i = 0; i <= 16; ++i) {
            g.setPen(QColor(i % 4 ? "#222b34" : "#344250"));
            int x = 14 + (width() - 28) * i / 16;
            g.drawLine(x, 0, x, height());
        }
        int k = 1;
        for (int x = 14; x < width() - 14; ++x) {
            Frame dst = output * (x - 14) / (width() - 28);
            while (k + 1 < int(m.size()) && m[k].second <= dst)
                ++k;
            auto [a, b] = m[k - 1];
            auto [c, d] = m[k];
            auto draw = [&](int y, Frame at, QColor col) {
                int h = std::clamp(
                    int(edit.source->peak(
                            at, std::min(input, at + std::max<Frame>(1, input / (width() - 28)))) *
                        (mid / 2 - 20)),
                    1, mid / 2 - 5);
                g.setPen(col);
                g.drawLine(x, y - h, x, y + h);
            };
            draw(mid / 2, input * (x - 14) / (width() - 28), color(1));
            draw(mid + mid / 2, a + (dst - b) * (c - a) / (d - b), color(0));
        }
        for (int i = 0; i < int(m.size()); ++i) {
            int x = pixel(m[i].first, input), y = pixel(m[i].second, output);
            g.setPen(QPen(i == drag ? Qt::white : color(3), 2));
            g.drawLine(x, 8, x, mid - 20);
            g.drawLine(x, mid - 20, y, mid + 20);
            g.drawLine(y, mid + 20, y, height() - 10);
            g.fillRect(y - 4, mid + 15, 9, 10, color(3));
        }
        g.setPen(Qt::white);
        g.drawText(24, 22, "SOURCE    /    " + clockText(input));
        g.drawText(24, mid + 20, "WARP    /    " + clockText(output));
    }
    void mousePressEvent(QMouseEvent* e) override {
        auto& m = edit.markers;
        auto [input, output] = m.back();
        bool top = e->y() < height() / 2;
        for (int i = 1; i + 1 < int(m.size()); ++i) {
            int x = top ? pixel(m[i].first, input) : pixel(m[i].second, output);
            if (std::abs(e->x() - x) > 8)
                continue;
            if (e->button() == Qt::RightButton)
                m.erase(m.begin() + i);
            else
                drag = i;
            update();
            return;
        }
        if (e->button() != Qt::LeftButton || m.size() >= 2048)
            return;
        Frame pos = (top ? input : output) * (e->x() - 14) / (width() - 28);
        for (int i = 1; i < int(m.size()); ++i) {
            auto [a, b] = m[i - 1];
            auto [c, d] = m[i];
            if (pos <= (top ? a : b) || pos >= (top ? c : d))
                continue;
            Frame x = top ? pos : a + (pos - b) * (c - a) / (d - b);
            Frame y = top ? b + (pos - a) * (d - b) / (c - a) : pos;
            if (x <= a || x >= c || y <= b || y >= d)
                return;
            m.insert(m.begin() + i, {x, y});
            drag = i;
            update();
            return;
        }
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if (drag < 1)
            return;
        auto& m = edit.markers;
        auto [a, b] = m[drag - 1];
        auto [c, d] = m[drag + 1];
        Frame x = m[drag].first;
        Frame low = std::max(b + (x - a + 7) / 8, d - 8 * (c - x)),
              high = std::min(d - (c - x + 7) / 8, b + 8 * (x - a));
        if (low <= high)
            m[drag].second = std::clamp(m.back().second * (e->x() - 14) / (width() - 28), low, high);
        update();
    }
    void mouseReleaseEvent(QMouseEvent*) override {
        drag = -1;
        update();
    }

  public:
    WarpCanvas(Warp& edit) : edit(edit) {
        setMinimumSize(610, 280);
        setObjectName("warpCanvas");
        setCursor(Qt::CrossCursor);
    }
};
class Steps final : public QWidget {
    Clip& clip;
    Frame bar;
    int rows;
    static constexpr int header = 22;
    int body() const { return height() - header; }
    int pitch(int row) const { return rows == 16 ? 36 + row : 60; }
    Frame at(int col) const { return clip.offset + page * bar + bar * col / 16; }
    int painting = 0, prior = -1;
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        int span = width() - 146;
        g.setPen(QColor("#a7b7ca"));
        g.drawText(QRect(4, 0, 140, header), Qt::AlignVCenter, "NOTE    /    SAMPLE");
        for (int col = 0; col < 16; ++col) {
            g.setPen(col == playhead ? Qt::white : col % 4 == 0 ? color(0) : QColor("#93a3b9"));
            g.drawText(QRect(146 + col * span / 16, 0, span / 16 - 3, header), Qt::AlignCenter,
                       QString::number(col + 1));
        }
        g.translate(0, header);
        for (int row = 0; row < rows; ++row) {
            int top = body() * row / rows;
            if (row == selected)
                g.fillRect(0, top + 2, 140, body() / rows - 4, QColor("#203d3b"));
            g.setPen(row == selected ? color(0) : QColor("#a7b7ca"));
            QString label = bank[row].sample ? bank[row].name : QString("Pad %1").arg(row + 1);
            g.drawText(QRect(4, top, 140, body() / rows), Qt::AlignVCenter,
                       QString("%1   ").arg(pitch(row)) +
                           fontMetrics().elidedText(label, Qt::ElideRight, 103));
            for (int col = 0; col < 16; ++col) {
                int w = width() - 146;
                QRect cell(146 + col * w / 16, top + 2, w / 16 - 3, body() / rows - 4);
                QColor bg((col / 4) % 2 ? "#303946" : "#25303b");
                if (at(col) >= clip.offset + clip.length)
                    bg = QColor("#13181e");
                g.fillRect(cell, bg);
                if (col == playhead)
                    g.fillRect(cell.left(), top, cell.width(), 2, Qt::white);
            }
        }
        for (auto& n : clip.notes) {
            int row = n.pitch - pitch(0);
            if (row < 0 || row >= rows || n.start < at(0) || n.start >= at(16))
                continue;
            int col = std::clamp(int(std::llround((n.start - at(0)) * 16. / bar)), 0, 15);
            int w = width() - 146, top = body() * row / rows;
            QRect cell(146 + col * w / 16, top + 2, w / 16 - 3, body() / rows - 4);
            auto accent = color(row % 8);
            g.fillRect(cell, accent.darker(230));
            cell.setTop(cell.bottom() - int((cell.height() - 1) * n.velocity));
            g.fillRect(cell, accent);
        }
    }
    void paintCell(QPoint pos, bool start, bool erase) {
        if (!rect().contains(pos) || pos.y() < header)
            return;
        int row = (pos.y() - header) * rows / body();
        if (pos.x() < 146) {
            if (start)
                choose(row);
            return;
        }
        int col = (pos.x() - 146) * 16 / (width() - 146);
        if (!start && (prior == row * 16 + col || !painting))
            return;
        prior = row * 16 + col;
        auto frame = at(col);
        if (frame >= clip.offset + clip.length)
            return;
        auto match = [&](auto& n) {
            return n.pitch == pitch(row) && n.start >= at(0) && n.start < at(16) &&
                   std::clamp(int(std::llround((n.start - at(0)) * 16. / bar)), 0, 15) == col;
        };
        bool hit = std::any_of(clip.notes.begin(), clip.notes.end(), match);
        if (start)
            painting = erase || hit ? -1 : 1;
        std::erase_if(clip.notes, match);
        if (painting > 0)
            clip.notes.push_back({frame, std::min(bar / 16, clip.offset + clip.length - frame),
                                  pitch(row), velocity / 127.f});
        changed();
        update();
    }
    void mousePressEvent(QMouseEvent* e) override {
        paintCell(e->pos(), true, e->button() == Qt::RightButton);
    }
    void mouseMoveEvent(QMouseEvent* e) override { paintCell(e->pos(), false, false); }
    void mouseReleaseEvent(QMouseEvent*) override {
        painting = 0;
        prior = -1;
    }

  public:
    PadBank& bank;
    int selected = 0, page = 0, velocity = 105, playhead = -1;
    std::function<void()> changed;
    std::function<void(int)> choose;
    Steps(Clip& c, Frame bar, PadBank& b, bool drums)
        : clip(c), bar(bar), rows(drums ? 16 : 1), bank(b) {
        setObjectName("steps");
        setMinimumSize(690, drums ? 350 : 68);
        setCursor(Qt::PointingHandCursor);
    }
};
} // namespace
void Window::warpClip() {
    if (take)
        return;
    if (!clip() || !clip()->sample) {
        message("Select a recorded or imported audio clip to stretch it.");
        return;
    }
    auto original = *clip();
    auto edit = warpSource(original);
    QDialog d(this);
    d.setWindowTitle("Stretch and warp");
    d.setObjectName("warpDialog");
    d.resize(850, 480);
    auto box = new QVBoxLayout(&d);
    box->setContentsMargins(20, 18, 20, 18);
    box->setSpacing(12);
    auto top = new QHBoxLayout;
    box->addLayout(top);
    top->addWidget(caption("Stretch and warp", "big"));
    top->addStretch();
    top->addWidget(caption("Duration"));
    auto seconds = number(.001, maxSample / double(rate), 1, " s");
    seconds->setDecimals(5);
    seconds->setMinimum(1. / rate);
    seconds->setValue(edit.markers.back().second / double(rate));
    seconds->setObjectName("duration");
    top->addWidget(seconds);
    auto beats = number(.01, 20000, edit.markers.back().second / double(p.beat()), " beats");
    top->addWidget(beats);
    auto canvas = new WarpCanvas(edit);
    box->addWidget(canvas, 1);
    box->addWidget(
        caption("Click a transient to anchor it. Drag to retime it. Right-click to remove an anchor."));
    if (original.vocal || original.sample->takes)
        box->addWidget(caption(
            "Applying creates a rendered copy of this edit. Undo restores the original layers."));
    auto row = new QHBoxLayout;
    box->addLayout(row);
    auto clear = action("Clear anchors"), reset = action("Original timing"), cancel = action("Cancel"),
         apply = action("Apply warp", "primary");
    row->addWidget(clear);
    row->addWidget(reset);
    row->addStretch();
    row->addWidget(cancel);
    row->addWidget(apply);
    auto resize = [&](Frame length) {
        auto old = edit.markers.back().second;
        length = std::clamp<Frame>(length, 1, maxSample);
        auto candidate = edit.markers;
        for (auto& pair : candidate)
            pair.second = std::llround(double(pair.second) * length / old);
        bool ordered = true;
        for (size_t i = 1; i < candidate.size(); ++i)
            ordered &= candidate[i].second > candidate[i - 1].second;
        if (ordered)
            edit.markers = std::move(candidate);
        else
            length = old;
        QSignalBlocker a(seconds), b(beats);
        seconds->setValue(length / double(rate));
        beats->setValue(length / double(p.beat()));
        canvas->update();
    };
    connect(seconds, qOverload<double>(&QDoubleSpinBox::valueChanged), &d,
            [&](double v) { resize(std::llround(v * rate)); });
    connect(beats, qOverload<double>(&QDoubleSpinBox::valueChanged), &d,
            [&](double v) { resize(std::llround(v * p.beat())); });
    connect(clear, &QPushButton::clicked, &d, [&] {
        edit.markers = {edit.markers.front(), edit.markers.back()};
        canvas->update();
    });
    connect(reset, &QPushButton::clicked, &d, [&] {
        clear->click();
        resize(edit.source->frames());
    });
    connect(cancel, &QPushButton::clicked, &d, &QDialog::reject);
    connect(apply, &QPushButton::clicked, &d, [&] {
        try {
            validateWarp(edit, edit.markers.back().second);
            if (original.start + edit.markers.back().second > maxTime)
                fail("The clip exceeds the session limit.");
            d.accept();
        } catch (const std::exception& e) {
            QMessageBox::warning(&d, "Timing", e.what());
        }
    });
    if (!d.exec())
        return;
    protect([&] {
        auto result = edit.source;
        bool originalTiming =
            edit.markers.size() == 2 && edit.markers.back().second == edit.source->frames();
        if (!originalTiming) {
            QProgressDialog progress("Stretching stereo audio…", "Cancel", 0, 100, this);
            progress.setWindowModality(Qt::ApplicationModal);
            progress.setMinimumDuration(0);
            progress.show();
            std::atomic<int> done{0};
            std::atomic<bool> cancelled{false};
            auto task = std::async(std::launch::async, [&] {
                return stretch(edit, [&](double p) {
                    done = int(100 * p);
                    return !cancelled.load();
                });
            });
            while (task.wait_for(std::chrono::milliseconds(16)) != std::future_status::ready) {
                progress.setValue(done);
                QCoreApplication::processEvents();
                if (progress.wasCanceled())
                    cancelled = true;
            }
            result = task.get();
            if (!result || cancelled)
                return;
        } else if (!original.warp)
            return;
        remember();
        auto& c = *clip();
        c.sample = result;
        c.length = result->frames();
        c.offset = 0;
        c.vocal.reset();
        c.fadeIn = std::min(c.fadeIn, c.length);
        c.fadeOut = std::min(c.fadeOut, c.length);
        c.warp = originalTiming ? nullptr : std::make_shared<Warp>(edit);
        modified(true);
        message("Timing applied    ·    W to reopen    ·    Ctrl+Z to undo");
    });
}
void Window::addSampler(bool drums) {
    if (take)
        return;
    auto count = p.tracks.size();
    addTrack(drums ? Voice::Drums : Voice::Sampler);
    if (p.tracks.size() > count)
        sampleEditor();
}
void Window::sampleEditor() {
    if (take)
        return;
    if (!track().sampled()) {
        message("Choose Studio → New drum rack or New sampler, then press B to edit.");
        return;
    }
    if (!clip() || clip()->sample)
        newPattern();
    if (!clip() || clip()->sample)
        return;
    auto draft = p;
    auto& tr = draft.tracks[sel.track];
    auto& c = tr.clips[sel.clip];
    bool drums = tr.voice == Voice::Drums;
    auto bank = tr.pads ? *tr.pads : PadBank{};
    auto before = engine.position.load();
    bool wasPlaying = engine.playing.exchange(false);
    engine.seek(c.start);
    engine.targetMidi(sel.track);
    draft.loop = true;
    draft.left = c.start;
    draft.right = c.end();
    QDialog d(this);
    d.setWindowTitle(drums ? "Drum rack" : "Sampler");
    d.setObjectName("sampleEditor");
    d.resize(970, drums ? 650 : 370);
    auto root = new QVBoxLayout(&d);
    root->setContentsMargins(18, 16, 18, 16);
    root->setSpacing(10);
    auto header = new QHBoxLayout;
    root->addLayout(header);
    header->addWidget(caption(drums ? "Drum rack" : "Sampler", "big"));
    header->addWidget(caption("    /    " + c.name.left(24)));
    header->addStretch();
    auto play = action("Play pattern", "patternPlay");
    play->setCheckable(true);
    auto page = new QSpinBox;
    page->setPrefix("Bar  ");
    page->setRange(1, int((c.length + p.bar() - 1) / p.bar()));
    auto velocity = new QSpinBox;
    velocity->setPrefix("Velocity  ");
    velocity->setRange(1, 127);
    velocity->setValue(105);
    header->addWidget(velocity);
    header->addWidget(page);
    header->addWidget(play);
    auto grid = new Steps(c, p.bar(), bank, drums);
    root->addWidget(grid, 1);
    root->addWidget(caption(
        "Click a name to select and audition. Drag across the grid to draw or erase sixteenth notes."));
    auto strip = new QHBoxLayout;
    root->addLayout(strip);
    auto name = caption("", "heading");
    strip->addWidget(name, 1);
    auto load = action(drums ? "Load samples…" : "Load sample…", "loadSample"),
         audition = action("Audition", "previewPad"), clear = action("Clear sample");
    strip->addWidget(load);
    strip->addWidget(audition);
    strip->addWidget(clear);
    auto controls = new QHBoxLayout;
    root->addLayout(controls);
    auto gain = number(-60, 12, 0, " dB"), tune = number(-36, 36, 0, " st"),
         start = number(0, 100, 0, " %"), end = number(0, 100, 100, " %");
    auto rootKey = new QSpinBox(&d);
    rootKey->setObjectName("sampleRoot");
    rootKey->setRange(0, 127);
    rootKey->setValue(60);
    rootKey->setPrefix("Root  ");
    auto reverse = new QCheckBox("Reverse");
    gain->setObjectName("padGain");
    controls->addWidget(caption("Gain"));
    controls->addWidget(gain);
    controls->addWidget(caption("Tune"));
    controls->addWidget(tune);
    controls->addWidget(caption("Start"));
    controls->addWidget(start);
    controls->addWidget(caption("End"));
    controls->addWidget(end);
    if (!drums)
        controls->addWidget(rootKey);
    else
        rootKey->hide();
    controls->addWidget(reverse);
    auto buttons = new QHBoxLayout;
    root->addLayout(buttons);
    auto cancel = action("Cancel"), apply = action("Apply pattern", "primary");
    buttons->addWidget(caption(drums ? "MIDI 36 – 51    ·    One-shot"
                                     : "Pitched playback    ·    Press M after applying to play live"));
    buttons->addStretch();
    buttons->addWidget(cancel);
    buttons->addWidget(apply);
    bool updating = false, changed = false;
    auto current = [&]() -> Pad& { return bank[grid->selected]; };
    auto refreshPad = [&] {
        updating = true;
        auto& pad = current();
        auto n = pad.sample ? pad.sample->frames() : 1;
        name->setText((drums ? QString("Pad %1    /    ").arg(grid->selected + 1) : QString()) +
                      (pad.sample ? pad.name.left(32) : "No sample loaded"));
        gain->setValue(pad.db);
        tune->setValue(pad.tune);
        start->setValue(100. * pad.first / n);
        end->setValue(pad.end ? 100. * pad.end / n : 100);
        reverse->setChecked(pad.reverse);
        if (!drums)
            rootKey->setValue(pad.root);
        clear->setEnabled(bool(pad.sample));
        audition->setEnabled(bool(pad.sample));
        updating = false;
        grid->update();
    };
    auto publish = [&] {
        tr.pads = std::make_shared<const PadBank>(bank);
        engine.publish(draft);
        changed = true;
    };
    auto modify = [&] {
        if (updating)
            return;
        auto& pad = current();
        pad.db = gain->value();
        pad.tune = tune->value();
        pad.reverse = reverse->isChecked();
        if (!drums)
            pad.root = rootKey->value();
        if (pad.sample) {
            Frame n = pad.sample->frames();
            pad.first = std::clamp<Frame>(std::llround(start->value() * n / 100), 0, n - 1);
            pad.end = std::clamp<Frame>(std::llround(end->value() * n / 100), pad.first + 1, n);
            if (start->value() >= end->value())
                refreshPad();
        }
        publish();
    };
    for (auto* field : {gain, tune, start, end})
        connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), &d, modify);
    connect(reverse, &QCheckBox::toggled, &d, modify);
    if (!drums)
        connect(rootKey, qOverload<int>(&QSpinBox::valueChanged), &d, modify);
    auto preview = [&] {
        int pitch = drums ? 36 + grid->selected : current().root;
        engine.midi.send(pitch, velocity->value() / 127.f);
        if (!drums)
            QTimer::singleShot(850, &d, [this, pitch] { engine.midi.send(pitch, 0); });
    };
    grid->choose = [&](int row) {
        grid->selected = row;
        refreshPad();
        preview();
    };
    grid->changed = publish;
    connect(audition, &QPushButton::clicked, &d, preview);
    connect(clear, &QPushButton::clicked, &d, [&] {
        current() = Pad{};
        refreshPad();
        publish();
    });
    connect(load, &QPushButton::clicked, &d, [&] {
        auto files =
            QFileDialog::getOpenFileNames(&d, "Load samples from selected pad", QDir::homePath(),
                                          "Audio (*.wav *.flac *.aiff *.ogg *.mp3);;All files (*)");
        if (files.empty())
            return;
        try {
            if (files.size() > (drums ? 16 - grid->selected : 1))
                fail("Choose fewer files or select an earlier pad.");
            PadBank next = bank;
            for (int i = 0; i < files.size(); ++i) {
                Pad pad;
                pad.name = QFileInfo(files[i]).completeBaseName();
                pad.sample = readAudio(files[i]);
                next[grid->selected + i] = std::move(pad);
            }
            bank = std::move(next);
            refreshPad();
            publish();
            preview();
        } catch (const std::exception& e) {
            QMessageBox::warning(&d, "Samples", e.what());
        }
    });
    connect(play, &QPushButton::clicked, &d, [&](bool run) {
        engine.seek(c.start + grid->page * p.bar());
        engine.playing = run;
        play->setText(run ? "Stop pattern" : "Play pattern");
    });
    connect(velocity, qOverload<int>(&QSpinBox::valueChanged), &d, [&](int n) { grid->velocity = n; });
    connect(page, qOverload<int>(&QSpinBox::valueChanged), &d, [&](int n) {
        grid->page = n - 1;
        grid->update();
    });
    connect(cancel, &QPushButton::clicked, &d, &QDialog::reject);
    connect(apply, &QPushButton::clicked, &d, &QDialog::accept);
    QTimer clock;
    connect(&clock, &QTimer::timeout, &d, [&] {
        Frame pos = engine.position - c.start - grid->page * p.bar();
        int step = engine.playing && pos >= 0 && pos < p.bar() ? int(pos * 16 / p.bar()) : -1;
        if (step != grid->playhead) {
            grid->playhead = step;
            grid->update();
        }
    });
    refreshPad();
    engine.publish(draft);
    clock.start(30);
    bool ok = d.exec();
    clock.stop();
    engine.playing = false;
    engine.targetMidi(-1);
    if (ok && changed) {
        remember();
        track() = std::move(tr);
        modified(true);
    } else
        engine.publish(p);
    engine.seek(before);
    engine.playing = wasPlaying;
    refresh(false);
}
} // namespace fw
