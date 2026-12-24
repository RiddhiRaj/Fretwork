#include "comp.h"
#include "window.h"
#include <QtWidgets>

namespace fw {
void Window::message(QString text) {
    status->setText(text);
    status->setToolTip(text);
}
void Window::error(QString text) {
    message(text);
    QMessageBox::warning(this, "Fretwork", text);
}
void Window::protect(const std::function<void()>& fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        error(QString::fromUtf8(e.what()));
    }
}
void Window::refresh(bool rebuild) {
    QSignalBlocker mt(master), bt(tempo);
    master->setValue(qRound(p.master * 10));
    tempo->setValue(p.tempo);
    master->setToolTip(QString("Master   %1 dB").arg(p.master, 0, 'f', 1));
    tempo->setEnabled(!take);
    loop->setEnabled(!take);
    automationButton->setEnabled(!take);
    for (auto* b : {routingButton, addBus, addReturn, lowLatency})
        b->setEnabled(!take);
    lowLatency->setChecked(p.lowLatency);
    updateLatency();
    play->setChecked(engine.playing);
    record->setChecked(bool(take));
    play->setIcon(engine.playing ? symbol("pause", color(0)) : symbol("play", "#15231f"));
    loop->setChecked(p.loop);
    click->setChecked(p.click);
    QString display = p.name + (isDemo ? "  ·  Demo" : "") + (dirty ? "  *" : "");
    title->setText(title->fontMetrics().elidedText(display, Qt::ElideRight, 148));
    setWindowTitle(display + "   —   Fretwork");
    if (rebuild)
        rack();
    view->ranges();
    view->update();
    if (roll)
        roll->update();
}
void Window::remember() {
    if (undo.size() >= 64)
        undo.erase(undo.begin());
    undo.push_back(p);
    redo.clear();
}
void Window::modified(bool rebuild) {
    dirty = true;
    recovery.changed();
    engine.publish(p);
    refresh(rebuild);
}
void Window::history(bool forward) {
    if (take)
        return;
    auto& source = forward ? redo : undo;
    if (source.empty())
        return;
    auto& dest = forward ? undo : redo;
    view->resetEditing();
    dest.push_back(p);
    p = std::move(source.back());
    source.pop_back();
    sel.track = std::clamp(sel.track, 0, int(p.tracks.size()) - 1);
    sel.clip = -1;
    modified(true);
}
Clip* Window::clip() {
    auto& clips = track().clips;
    return sel.clip >= 0 && sel.clip < int(clips.size()) ? &clips[sel.clip] : nullptr;
}
Frame Window::grid() const {
    return snap < 0 ? p.bar() : (snap == 0 ? 1 : p.beat() / snap);
}
Frame Window::snapped(Frame f) const {
    auto step = grid();
    return std::max(Frame(0), (f + step / 2) / step * step);
}
void Window::select(int tr, int c) {
    if (tr == sel.track && c == sel.clip)
        return;
    sel = {tr, c};
    refresh();
}
void Window::addTrack(Voice voice) {
    if (take)
        return;
    if (p.tracks.size() >= maxTracks) {
        error("Track limit reached");
        return;
    }
    remember();
    Track t;
    t.voice = voice;
    t.color = int(p.tracks.size() % 8);
    if (t.sampled())
        t.name = voice == Voice::Drums ? "Drum rack" : "Sampler";
    else if (t.mixChannel()) {
        int number = 1 + std::count_if(p.tracks.begin(), p.tracks.end(),
                                       [voice](const auto& old) { return old.voice == voice; });
        t.name = QString(voice == Voice::Bus ? "Bus %1" : "Return %1").arg(number);
        if (voice == Voice::Return) {
            t.rack.push_back(load({"Built-in", {}, "Room", "Room"}));
            t.rack.front().values[2] = 1;
        }
    } else
        t.name = QString(t.instrument() ? "Instrument %1" : "Audio %1").arg(p.tracks.size() + 1);
    sel = {int(p.tracks.size()), -1};
    p.tracks.push_back(t);
    modified(true);
    for (auto bar : view->findChildren<QScrollBar*>())
        if (bar->orientation() == Qt::Vertical)
            bar->setValue(bar->maximum());
    if (t.instrument())
        newPattern();
    if (t.mixChannel())
        message("Select a source and open Routing to connect it to " + t.name);
}
void Window::trackMenu(int index, QPoint global) {
    if (take)
        return;
    QMenu menu;
    menu.addAction("Routing…", [this, index] { editRouting(index); });
    menu.addAction(view->showingAutomation(index) ? "Hide automation lanes" : "Show automation lanes",
                   [this, index] { view->showAutomation(index); });
    menu.addAction("Rename…", [this, index] {
        auto name = QInputDialog::getText(this, "Rename track", "Name", QLineEdit::Normal,
                                          p.tracks[index].name);
        if (!name.trimmed().isEmpty()) {
            remember();
            p.tracks[index].name = name;
            modified(true);
        }
    });
    auto colors = menu.addMenu("Track color");
    QStringList labels = {"Mint", "Blue", "Violet", "Amber", "Rose", "Yellow", "Cyan", "Green"};
    for (int j = 0; j < 8; ++j) {
        QPixmap chip(14, 14);
        chip.fill(color(j));
        colors->addAction(QIcon(chip), labels[j], [this, j, index] {
            remember();
            p.tracks[index].color = j;
            modified(true);
        });
    }
    for (int d : {-1, 1})
        if (index + d >= 0 && index + d < int(p.tracks.size()))
            menu.addAction(d < 0 ? "Move up" : "Move down", [this, index, d] {
                remember();
                view->resetEditing(true);
                p.swapTracks(index, index + d);
                sel.track = index + d;
                modified(true);
            });
    if (p.tracks.size() > 1)
        menu.addAction("Remove track", [this, index] {
            remember();
            view->resetEditing(true);
            p.removeTrack(index);
            sel = {std::min(index, int(p.tracks.size()) - 1), -1};
            modified(true);
        });
    menu.exec(global);
}
void Window::clipMenu(QPoint global) {
    QMenu menu;
    auto* c = clip();
    if (!c || take)
        return;
    menu.addAction("Rename…", [this, c] {
        auto name = QInputDialog::getText(this, "Rename clip", "Name", QLineEdit::Normal, c->name);
        if (!name.trimmed().isEmpty()) {
            remember();
            c->name = name;
            modified();
        }
    });
    menu.addAction("Set loop to clip", [this, c] {
        remember();
        p.left = c->start;
        p.right = c->end();
        p.loop = true;
        modified();
    });
    menu.addAction("Duplicate", this, &Window::duplicate);
    menu.addAction("Split at playhead", this, &Window::splitClipHere);
    if (c->sample) {
        menu.addAction("Edit take lanes…", this, &Window::editComp);
        menu.addAction("Stretch and warp…    W", this, &Window::warpClip);
        menu.addAction("Edit vocal pitch…", this, &Window::editVocals);
        menu.addAction("Clip gain…", [this, c] {
            bool ok = false;
            double gain =
                QInputDialog::getDouble(this, "Clip gain", "Gain in dB", c->gain, -60, 24, 1, &ok);
            if (ok) {
                remember();
                c->gain = gain;
                modified();
            }
        });
        for (bool in : {true, false})
            menu.addAction(in ? "Fade in…" : "Fade out…", [this, c, in] {
                bool ok = false;
                Frame& f = in ? c->fadeIn : c->fadeOut;
                double ms = QInputDialog::getDouble(this, "Clip fade", "Length in ms", f * 1000. / rate,
                                                    0, c->length * 1000. / rate, 1, &ok);
                if (ok) {
                    remember();
                    f = Frame(ms * rate / 1000.);
                    modified();
                }
            });
    }
    menu.addAction("Delete", this, &Window::removeClip);
    menu.exec(global);
}
void Window::newPattern() {
    if (take)
        return;
    if (!track().instrument()) {
        addTrack(Voice::Keys);
        return;
    }
    Frame start = snapped(engine.position);
    if (start > maxTime - p.bar() * 2)
        return;
    remember();
    Clip c;
    c.start = start;
    c.length = 2 * p.bar();
    c.name = "Pattern " + QString::number(track().clips.size() + 1);
    sel.clip = int(track().clips.size());
    track().clips.push_back(c);
    tabs->setCurrentIndex(1);
    modified(true);
}
void Window::duplicate() {
    auto* c = clip();
    if (take || !c || c->end() + c->length > maxTime)
        return;
    remember();
    Clip copy = *c;
    copy.start = c->end();
    sel.clip = int(track().clips.size());
    track().clips.push_back(copy);
    modified(true);
}
void Window::removeClip() {
    if (take || !clip())
        return;
    remember();
    auto& clips = track().clips;
    clips.erase(clips.begin() + sel.clip);
    sel.clip = -1;
    modified(true);
}
void Window::splitClipHere() {
    auto* c = clip();
    Frame at = engine.position;
    if (take || !c || at <= c->start || at >= c->end()) {
        message("Select a clip and place the playhead inside it first");
        return;
    }
    remember();
    splitClip(track(), sel.clip, at);
    ++sel.clip;
    modified(true);
}
void Window::seek(Frame f) {
    if (take)
        return;
    returnTo = f;
    engine.seek(f);
    view->update();
    if (roll)
        roll->update();
}
void Window::togglePlay() {
    if (take) {
        stop();
        return;
    }
    if (!device.active())
        configure();
    if (device.active()) {
        if (!engine.playing)
            returnTo = engine.position;
        engine.playing = !engine.playing;
    }
    refresh(false);
}
void Window::stop(bool rewind) {
    if (take) {
        engine.stopTake();
        const bool dropped = device.dropouts() != startDrops;
        auto finished = std::move(take);
        finished->finish();
        protect([&] {
            auto next = p;
            auto place = [&](const Recorder& item) {
                if (!item.frames)
                    fail("No frames captured. Check the input device.");
                auto source = readAudio(item.path);
                auto& tr = next.tracks.at(item.track);
                auto& clips = tr.clips;
                if (item.cycle) {
                    int match = -1;
                    for (int i = int(clips.size()) - 1; i >= 0; --i)
                        if (clips[i].sample && clips[i].start == item.start &&
                            clips[i].length == item.cycle) {
                            match = i;
                            break;
                        }
                    auto edit = loopTakes(source, item.cycle, config.offset,
                                          match >= 0 ? clipTakes(clips[match]) : CompEdit{},
                                          match >= 0 ? clips[match].offset : 0);
                    if (match < 0) {
                        match = int(clips.size());
                        Clip c;
                        c.name = tr.name + " comp";
                        c.start = item.start;
                        c.length = item.cycle;
                        clips.push_back(c);
                    }
                    clips[match].sample = compSample(std::move(edit));
                    clips[match].vocal.reset();
                    clips[match].warp.reset();
                    return match;
                }
                Clip c;
                c.name = QFileInfo(item.path).completeBaseName();
                c.sample = std::move(source);
                Frame start = item.start - config.offset;
                c.start = std::max(Frame(0), start);
                c.offset = std::max(Frame(0), -start);
                c.length = std::min(c.sample->frames() - c.offset, maxTime - c.start);
                if (c.length <= 0)
                    fail("Take shorter than the recording offset");
                clips.push_back(std::move(c));
                return int(clips.size()) - 1;
            };
            int first = place(*finished);
            for (auto& other : finished->linked)
                place(*other);
            remember();
            p = std::move(next);
            sel = {finished->track, first};
            modified();
            message(
                QString("Saved %1 synchronized track(s)    ·    ").arg(1 + finished->linked.size()) +
                (finished->cycle ? "Press C to comp    ·    " : "") + finished->path);
        });
        if (finished->failed) {
            error("Recording was interrupted. Check the take at\n" + finished->path);
        } else if (dropped) {
            const auto text =
                "Samples were dropped during recording. Check the take at\n" + finished->path;
            message(text);
            QMessageBox warning(QMessageBox::Warning, "Fretwork", text, QMessageBox::Ok, this);
            warning.setObjectName("recordingDropout");
            warning.exec();
        }
    } else
        engine.playing = false;
    seek(rewind ? 0 : returnTo);
    view->follow();
    refresh();
}
void Window::recording() {
    startRecording(false);
}
void Window::recordTakes() {
    startRecording(true);
}
void Window::startRecording(bool cycle) {
    if (take) {
        stop();
        return;
    }
    if (cycle && (!p.loop || p.right - p.left < rate / 20 || p.right - p.left > maxSample)) {
        message(
            "Shift-drag the ruler to mark a loop between 50 ms and 40 minutes, then press Shift+R.");
        return;
    }
    refresh(false);
    std::vector<int> armed;
    for (int i = 0; i < int(p.tracks.size()); ++i)
        if (p.tracks[i].armed && p.tracks[i].voice == Voice::Audio)
            armed.push_back(i);
    if (armed.empty()) {
        if (track().voice != Voice::Audio) {
            message("Select an audio track or arm tracks with R");
            return;
        }
        armed.push_back(sel.track);
    }
    if (!device.captureActive())
        configure();
    if (!device.captureActive())
        return;
    for (int index : armed) {
        if (p.tracks[index].inputsNeeded() > config.channels) {
            error(p.tracks[index].name +
                  " needs more capture channels. Enable the input in Audio setup.");
            return;
        }
    }
    auto stamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
    protect([&] {
        returnTo = cycle ? p.left : engine.position.load();
        auto writer = [&](int i) {
            QString name = QString("/Takes/Take %1 - %2.wav").arg(stamp).arg(i + 1, 2, 10, QChar('0'));
            return std::make_unique<Recorder>(sessionsDir() + name, i, returnTo,
                                              cycle ? p.right - p.left : 0);
        };
        auto group = writer(armed.front());
        for (size_t i = 1; i < armed.size(); ++i)
            group->linked.push_back(writer(armed[i]));
        take = std::move(group);
        sel = {armed.front(), -1};
        track().armed = true;
        startDrops = device.dropouts();
        engine.publish(p);
        engine.startTake(*take);
        message(cycle ? "Recording takes    ·    Each pass adds a lane    ·    R to finish"
                      : QString("Recording %1 dry track(s)    ·    R to finish").arg(armed.size()));
        refresh();
    });
}
bool Window::discard() {
    if (take)
        stop();
    if (!dirty)
        return true;
    auto choice = QMessageBox::question(this, "Unsaved session", "Save changes to " + p.name + "?",
                                        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
                                        QMessageBox::Save);
    return choice == QMessageBox::Discard || (choice == QMessageBox::Save && save());
}
bool Window::save(bool as) {
    if (take)
        stop();
    QString file = path;
    if (file.isEmpty() || as) {
        QDir().mkpath(sessionsDir());
        file = QFileDialog::getSaveFileName(
            this, "Save session", sessionsDir() + "/" + p.name + ".fret", "Fretwork (*.fret)");
        if (file.isEmpty())
            return false;
        if (!file.endsWith(".fret"))
            file += ".fret";
    }
    try {
        if (recovery.owns(file))
            fail("Choose another name for the project. Fretwork is using this file for autosave.");
        Project saved = p;
        saved.name = QFileInfo(file).completeBaseName();
        engine.captureState(saved);
        writeProject(saved, file);
        recovery.clear();
        for (size_t i = 0; i < p.tracks.size(); ++i)
            for (size_t j = 0; j < p.tracks[i].rack.size(); ++j)
                p.tracks[i].rack[j].state = saved.tracks[i].rack[j].state;
        p.name = saved.name;
        isDemo = false;
        path = file;
        dirty = false;
        refresh(false);
        message("Saved    ·    " + path);
        return true;
    } catch (const std::exception& e) {
        error(e.what());
        return false;
    }
}
void Window::replace(Project project, QString file, bool demo) {
    if (dirty)
        recovery.clear();
    view->resetEditing(true);
    engine.playing = false;
    engine.seek(0);
    returnTo = 0;
    path = file;
    p = std::move(project);
    sel = {};
    isDemo = demo;
    undo.clear();
    redo.clear();
    dirty = false;
    tabs->setCurrentIndex(0);
    engine.publish(p);
    refresh();
    QTimer::singleShot(0, view, &Arrangement::fit);
    message(demo ? "Demo session    ·    Space to play    /    Ctrl+N for a blank session"
                 : "Drop audio to import    /    Ctrl+T to add a track");
}
void Window::recover(QString file) {
    try {
        QStringList warnings;
        auto project = readProject(file, false, warnings);
        replace(std::move(project));
        dirty = true;
        recovery.changed();
        refresh(false);
        message(
            "Recovered unsaved session    ·    External inserts offline    ·    Ctrl+S to save a copy");
    } catch (const std::exception& e) {
        message("Could not recover " + file + "    ·    " + QString::fromUtf8(e.what()));
    }
}
void Window::open(QString file) {
    if (!discard())
        return;
    if (file.isEmpty())
        file = QFileDialog::getOpenFileName(this, "Open session", sessionsDir(), "Fretwork (*.fret)");
    if (file.isEmpty())
        return;
    protect([&] {
        QStringList warnings;
        auto project = readProject(file, false, warnings);
        if (!warnings.empty()) {
            if (QMessageBox::question(
                    this, "Third-party plug-ins",
                    "This project references native code. Load third-party plug-ins only if you trust "
                    "the session and its plug-in paths.\n\nLoad them? Choose No for safe mode.",
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
                warnings.clear();
                project = Project();
                project = readProject(file, true, warnings);
            }
        }
        replace(std::move(project), file);
        if (!warnings.empty())
            message("Unavailable inserts    ·    " + warnings.join(", "));
    });
}
void Window::importAudio(QStringList files) {
    if (take)
        return;
    if (files.empty())
        files = QFileDialog::getOpenFileNames(
            this, "Import audio", QDir::homePath(),
            "Audio (*.wav *.flac *.aif *.aiff *.ogg *.mp3 *.au);;All files (*)");
    if (files.empty())
        return;
    protect([&] {
        std::vector<Clip> incoming;
        Frame at = snapped(engine.position);
        for (auto& file : files) {
            Clip c;
            c.sample = readAudio(file);
            c.name = QFileInfo(file).completeBaseName();
            c.start = at;
            c.length = c.sample->audio.size();
            if (c.end() > maxTime)
                fail("Audio extends past session limit");
            incoming.push_back(c);
        }
        if (int(p.tracks.size() + incoming.size()) - (track().voice == Voice::Audio ? 1 : 0) >
            maxTracks)
            fail("Too many tracks");
        remember();
        bool add = track().voice != Voice::Audio;
        for (auto& c : incoming) {
            if (add) {
                Track t;
                t.name = c.name;
                t.color = p.tracks.size() % 8;
                sel.track = p.tracks.size();
                p.tracks.push_back(t);
            }
            sel.clip = track().clips.size();
            track().clips.push_back(c);
            add = true;
        }
        modified(true);
        view->fit();
        message("Imported    ·    " + files.join(", "));
    });
}
void Window::closeEvent(QCloseEvent* e) {
    if (discard()) {
        recovery.clear();
        e->accept();
    } else
        e->ignore();
}
void Window::dragEnterEvent(QDragEnterEvent* e) {
    if (!take && e->mimeData()->hasUrls())
        e->acceptProposedAction();
}
void Window::dropEvent(QDropEvent* e) {
    QStringList paths;
    for (auto& url : e->mimeData()->urls())
        if (url.isLocalFile())
            paths << url.toLocalFile();
    if (paths.empty())
        return;
    if (paths.first().endsWith(".fret"))
        open(paths.first());
    else if (paths.size() == 1 &&
             QStringList{"mid", "midi"}.contains(QFileInfo(paths.first()).suffix().toLower()))
        importMidi(paths.first());
    else
        importAudio(paths);
}
} // namespace fw
namespace fw {
void Window::importMidi(QString file) {
    if (take)
        return;
    if (file.isEmpty())
        file = QFileDialog::getOpenFileName(this, "Import notes at session tempo", QDir::homePath(),
                                            "MIDI (*.mid *.midi)");
    if (file.isEmpty())
        return;
    protect([&] {
        auto parts = readMidi(file, p.beat(), snapped(engine.position));
        if (p.tracks.size() + parts.size() > maxTracks)
            fail("Too many tracks");
        remember();
        sel = {int(p.tracks.size()), 0};
        for (auto& part : parts) {
            part.color = int(p.tracks.size()) % 8;
            p.tracks.push_back(std::move(part));
        }
        tabs->setCurrentIndex(1);
        modified(true);
        view->fit();
        message("Imported notes at session tempo    ·    " + file);
    });
}
void Window::exportMidi() {
    if (take)
        return;
    auto file = QFileDialog::getSaveFileName(this, "Export note tracks",
                                             sessionsDir() + "/" + p.name + ".mid", "MIDI (*.mid)");
    if (file.isEmpty())
        return;
    if (!file.endsWith(".mid"))
        file += ".mid";
    protect([&] {
        writeMidi(p, file);
        message("Exported note tracks    ·    " + file);
    });
}
} // namespace fw
