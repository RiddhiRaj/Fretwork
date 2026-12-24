#include "live_midi.h"
#include "window.h"
#include <QtWidgets>
#include <alsa/asoundlib.h>
namespace fw {
void MidiPerformance::input(int status, int pitch, int value, Frame at) {
    if (pitch < 0 || pitch > 127 || value < 0 || value > 127)
        return;
    status &= 0xf0;
    if (status == 0xb0) {
        if (pitch == 120 || pitch == 123)
            panic(at);
        else if (pitch == 64) {
            sustain = value >= 64;
            if (!sustain)
                for (int i = 0; i < 128; ++i)
                    if (held[i].deferred)
                        input(0x80, i, 0, at);
        } else if (control)
            control(pitch, value);
        return;
    }
    if (status != 0x90 && status != 0x80)
        return;
    auto& h = held[pitch];
    bool down = status == 0x90 && value;
    if (!down && sustain && h.start >= 0) {
        h.deferred = true;
        return;
    }
    if (h.start >= 0) {
        if (start >= 0 && h.start >= start && h.start < maxTime) {
            Frame duration = std::clamp<Frame>(at - h.start, 1, maxTime - h.start);
            take.notes.push_back({h.start - start, duration, pitch, h.velocity});
        }
        note(pitch, 0);
        h = {};
    }
    if (down) {
        h = {at, value / 127.f, false};
        note(pitch, h.velocity);
    }
}
void MidiPerformance::panic(Frame at) {
    sustain = false;
    for (int i = 0; i < 128; ++i)
        if (held[i].start >= 0)
            input(0x80, i, 0, at);
}
void MidiPerformance::begin(Frame at) {
    panic(at);
    start = at;
    take = {};
    take.name = "MIDI take";
    take.start = at;
}
Clip MidiPerformance::finish(Frame at) {
    panic(at);
    take.length = std::max<Frame>(1, at - start);
    for (auto& n : take.notes)
        take.length = std::max(take.length, n.start + n.length);
    start = -1;
    return std::move(take);
}
namespace {
class MidiPort {
    snd_seq_t* seq = nullptr;
    int port = -1, client = -1, source = -1;

  public:
    MidiPort() {
        if (!QFileInfo::exists("/dev/snd/seq") ||
            snd_seq_open(&seq, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0) {
            seq = nullptr;
            return;
        }
        snd_seq_set_client_name(seq, "Fretwork");
        port = snd_seq_create_simple_port(
            seq, "Performance", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
            SND_SEQ_PORT_TYPE_APPLICATION | SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    }
    ~MidiPort() {
        if (seq)
            snd_seq_close(seq);
    }
    void devices(QComboBox& list) {
        list.addItem("Computer keyboard", -1);
        if (port < 0)
            return;
        list.addItem("ALSA   ·   External routing", -2);
        snd_seq_client_info_t* info;
        snd_seq_client_info_alloca(&info);
        snd_seq_port_info_t* item;
        snd_seq_port_info_alloca(&item);
        snd_seq_client_info_set_client(info, -1);
        while (snd_seq_query_next_client(seq, info) >= 0) {
            int c = snd_seq_client_info_get_client(info);
            if (!c || c == snd_seq_client_id(seq))
                continue;
            snd_seq_port_info_set_client(item, c);
            snd_seq_port_info_set_port(item, -1);
            while (snd_seq_query_next_port(seq, item) >= 0) {
                unsigned flags = SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ;
                if ((snd_seq_port_info_get_capability(item) & flags) != flags)
                    continue;
                int p = snd_seq_port_info_get_port(item);
                list.addItem(QString("%1:%2    %3")
                                 .arg(c)
                                 .arg(p)
                                 .arg(QString::fromLocal8Bit(snd_seq_port_info_get_name(item))),
                             c * 256 + p);
            }
        }
    }
    bool connectInput(int id) {
        if (client >= 0)
            snd_seq_disconnect_from(seq, port, client, source);
        client = -1;
        if (id < 0)
            return true;
        if (port < 0 || snd_seq_connect_from(seq, port, id / 256, id % 256) < 0)
            return false;
        client = id / 256;
        source = id % 256;
        return true;
    }
    template <class Send> void read(int device, int channel, Send send) {
        if (port < 0)
            return;
        snd_seq_event_t* e = nullptr;
        for (int n = 0; n < 512; ++n) {
            int rc = snd_seq_event_input(seq, &e);
            if (rc < 0) {
                if (rc == -ENOSPC)
                    send(0xb0, 123, 0);
                break;
            }
            if (!e)
                break;
            if (device == -1 ||
                (device >= 0 && (e->source.client != client || e->source.port != source)))
                continue;
            if (e->type == SND_SEQ_EVENT_NOTEON || e->type == SND_SEQ_EVENT_NOTEOFF) {
                auto& v = e->data.note;
                if (!channel || channel == v.channel + 1)
                    send(e->type == SND_SEQ_EVENT_NOTEON ? 0x90 : 0x80, v.note, v.velocity);
            } else if (e->type == SND_SEQ_EVENT_CONTROLLER) {
                auto& v = e->data.control;
                if (!channel || channel == v.channel + 1)
                    send(0xb0, v.param, v.value);
            } else if (e->type == SND_SEQ_EVENT_PORT_UNSUBSCRIBED)
                send(0xb0, 123, 0);
        }
    }
};
class Keyboard : public QDialog {
  public:
    std::function<void(int, bool)> key;
    std::function<void()> silence;
    using QDialog::QDialog;
    bool eventFilter(QObject*, QEvent* ev) override {
        if (QApplication::activeModalWidget() != this)
            return false;
        if (ev->type() == QEvent::KeyPress || ev->type() == QEvent::KeyRelease) {
            auto* k = static_cast<QKeyEvent*>(ev);
            if (ev->type() == QEvent::KeyPress &&
                (k->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
                return false;
            auto index = QString("AWSEDFTGYHUJKOLP").indexOf(QChar(k->key()));
            if (k->key() > 127 || index < 0)
                return false;
            if (!k->isAutoRepeat())
                key(index, ev->type() == QEvent::KeyPress);
            return true;
        }
        return false;
    }
    void changeEvent(QEvent* event) override {
        if (event->type() == QEvent::ActivationChange && !isActiveWindow() && silence)
            silence();
        QDialog::changeEvent(event);
    }
};
} // namespace
void Window::liveMidi() {
    if (take)
        return;
    if (!track().instrument())
        addTrack(Voice::Keys);
    if (!track().instrument())
        return;
    auto& tr = track();
    int selected = sel.track;
    Keyboard d(this);
    d.setWindowTitle("Live MIDI");
    d.setObjectName("liveMidi");
    d.setMinimumWidth(740);
    auto box = new QVBoxLayout(&d);
    box->setContentsMargins(20, 18, 20, 18);
    box->setSpacing(14);
    auto title = new QLabel("Live MIDI    /    " + tr.name.left(30));
    title->setObjectName("big");
    box->addWidget(title);
    auto input = new QHBoxLayout;
    box->addLayout(input);
    auto devices = new QComboBox;
    auto channels = new QComboBox;
    devices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    MidiPort port;
    port.devices(*devices);
    QSettings settings;
    int previous = devices->findText(settings.value("performanceDevice").toString());
    if (previous > 0)
        devices->setCurrentIndex(previous);
    channels->addItem("All channels");
    for (int i = 1; i <= 16; ++i)
        channels->addItem(QString("Channel %1").arg(i));
    channels->setCurrentIndex(std::clamp(settings.value("performanceChannel", 0).toInt(), 0, 16));
    input->addWidget(new QLabel("Input"));
    input->addWidget(devices, 1);
    input->addWidget(channels);
    auto octave = new QSpinBox;
    octave->setRange(-1, 8);
    octave->setPrefix("Octave  ");
    octave->setValue(tr.voice == Voice::Drums || tr.voice == Voice::Kit ? 2 : 4);
    input->addWidget(octave);
    auto velocity = new QSpinBox;
    velocity->setPrefix("Velocity  ");
    velocity->setRange(1, 127);
    velocity->setValue(100);
    input->addWidget(velocity);
    auto keys = new QHBoxLayout;
    keys->setSpacing(3);
    box->addLayout(keys, 1);
    std::array<QPushButton*, 16> buttons{};
    auto status = new QLabel;
    status->setObjectName("midiStatus");
    auto learn = new QPushButton("Learn CC");
    learn->setCheckable(true);
    auto mapping = new QComboBox;
    mapping->addItems({"Track volume", "Track pan"});
    struct Mapping {
        int slot, param;
    };
    std::vector<Mapping> targets{{-1, 0}, {-1, 1}};
    for (int i = 0; i < int(tr.rack.size()); ++i) {
        auto& s = tr.rack[i];
        if (!s.unit)
            continue;
        for (int j = 0; j < int(s.values.size()); ++j) {
            targets.push_back({i, j});
            mapping->addItem(s.desc.name + "   /   " + s.unit->params[j].name);
        }
    }
    std::array<int, 128> map;
    map.fill(-1);
    map[7] = 0;
    map[10] = 1;
    for (int cc = 0; cc < 128; ++cc) {
        QString name = settings.value(QString("ccMap/%1").arg(cc)).toString();
        if (!name.isEmpty() && mapping->findText(name) >= 0)
            map[cc] = mapping->findText(name);
    }
    auto strip = new QHBoxLayout;
    box->addLayout(strip);
    strip->addWidget(learn);
    strip->addWidget(mapping, 1);
    auto panic = new QPushButton("All notes off");
    strip->addWidget(panic);
    box->addWidget(status);
    auto transport = new QHBoxLayout;
    box->addLayout(transport);
    auto play = new QPushButton("Play backing"), capture = new QPushButton("Record MIDI"),
         close = new QPushButton("Done");
    capture->setObjectName("midiRecord");
    close->setObjectName("primary");
    transport->addWidget(play);
    transport->addWidget(capture);
    transport->addStretch();
    transport->addWidget(close);
    MidiPerformance performance;
    bool touched = false;
    auto keyBase = [&] { return (octave->value() + 1) * 12; };
    performance.note = [&](int pitch, float v) {
        engine.midi.send(pitch, v);
        int idx = pitch - keyBase();
        if (idx >= 0 && idx < 16)
            buttons[idx]->setChecked(v > 0);
        if (v > 0)
            status->setText(QString("Note %1    ·    Velocity %2").arg(pitch).arg(qRound(v * 127)));
    };
    performance.control = [&](int cc, int value) {
        if (learn->isChecked()) {
            map[cc] = mapping->currentIndex();
            learn->setChecked(false);
            settings.setValue(QString("ccMap/%1").arg(cc), mapping->currentText());
        }
        if (map[cc] < 0)
            return;
        if (!touched) {
            remember();
            touched = true;
        }
        auto target = targets[map[cc]];
        float v = value / 127.f;
        if (target.slot >= 0)
            tr.rack[target.slot].values[target.param] = v;
        else if (target.param)
            tr.pan = std::clamp((value - 64) / 63.f, -1.f, 1.f);
        else
            tr.db = -60 + 72 * v;
        modified();
        status->setText(
            QString("CC %1    /    %2    ·    %3").arg(cc).arg(mapping->itemText(map[cc])).arg(value));
    };
    auto send = [&](int kind, int pitch, int v) { performance.input(kind, pitch, v, engine.position); };
    d.key = [&](int i, bool down) {
        if (keyBase() + i <= 127)
            send(0x90, keyBase() + i, down ? velocity->value() : 0);
    };
    d.silence = [&] {
        performance.panic(engine.position);
        engine.midi.panic = true;
    };
    for (int i = 0; i < 16; ++i) {
        auto b = new QPushButton;
        buttons[i] = b;
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setMinimumSize(36, 112);
        b->setStyleSheet("QPushButton {padding:2px;background:#303946} QPushButton:checked "
                         "{color:#102125;background:#61e0bc}");
        keys->addWidget(b);
        connect(b, &QPushButton::pressed, &d, [&, i] { d.key(i, true); });
        connect(b, &QPushButton::released, &d, [&, i] {
            d.key(i, false);
            buttons[i]->setChecked(false);
        });
    }
    auto labelKeys = [&] {
        performance.panic(engine.position);
        for (int i = 0; i < 16; ++i) {
            buttons[i]->setEnabled(keyBase() + i < 128);
            buttons[i]->setText(
                QString("%1\n\n%2").arg(QString("AWSEDFTGYHUJKOLP")[i]).arg(keyBase() + i));
        }
    };
    labelKeys();
    connect(octave, qOverload<int>(&QSpinBox::valueChanged), &d, labelKeys);
    auto choose = [&] {
        performance.panic(engine.position);
        bool ok = port.connectInput(devices->currentData().toInt());
        if (ok)
            settings.setValue("performanceDevice", devices->currentText());
        status->setText(
            !ok ? "Could not connect. Reopen Live MIDI after reconnecting the controller."
            : devices->count() == 1
                ? "ALSA sequencer unavailable. Play the keys below with your keyboard or mouse."
                : "Play the letter keys or use a MIDI controller. CC 7 controls volume and CC 10 "
                  "controls pan.");
    };
    choose();
    connect(devices, qOverload<int>(&QComboBox::activated), &d, choose);
    connect(channels, qOverload<int>(&QComboBox::activated), &d, [&](int i) {
        performance.panic(engine.position);
        settings.setValue("performanceChannel", i);
    });
    connect(panic, &QPushButton::clicked, &d, d.silence);
    connect(close, &QPushButton::clicked, &d, &QDialog::accept);
    connect(learn, &QPushButton::clicked, &d, [&] {
        if (learn->isChecked())
            status->setText("Move a controller knob or fader to assign it.");
    });
    for (auto* button : d.findChildren<QPushButton*>())
        button->setAutoDefault(false);
    auto finish = [&] {
        engine.playing = false;
        engine.midiRecording = false;
        auto result = performance.finish(engine.position);
        if (!result.notes.empty()) {
            remember();
            if (clip() && !clip()->sample && clip()->notes.empty() && clip()->start == result.start)
                *clip() = std::move(result);
            else {
                sel = {selected, int(tr.clips.size())};
                tr.clips.push_back(std::move(result));
            }
            modified(true);
            touched = false;
            status->setText("MIDI clip added to the arrangement.");
        } else
            engine.publish(p);
        play->setEnabled(true);
        capture->setText("Record MIDI");
        play->setText("Play backing");
    };
    connect(capture, &QPushButton::clicked, &d, [&] {
        if (performance.start >= 0) {
            finish();
            return;
        }
        if (!device.active() || engine.position >= maxTime) {
            status->setText("Open Audio setup or move the playhead before recording.");
            return;
        }
        engine.midiRecording = true;
        performance.begin(engine.position);
        returnTo = performance.start;
        engine.seek(returnTo);
        engine.playing = true;
        play->setEnabled(false);
        capture->setText("Stop and keep");
        status->setText("Recording MIDI into a new clip");
    });
    connect(play, &QPushButton::clicked, &d, [&] {
        engine.playing = !engine.playing;
        play->setText(engine.playing ? "Pause" : "Play backing");
    });
    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer, &QTimer::timeout, &d, [&] {
        port.read(devices->currentData().toInt(), channels->currentIndex(), send);
        if (performance.start >= 0 && !engine.playing)
            finish();
    });
    engine.targetMidi(selected);
    qApp->installEventFilter(&d);
    timer.start(3);
    d.exec();
    timer.stop();
    qApp->removeEventFilter(&d);
    if (performance.start >= 0)
        finish();
    d.silence();
    d.silence = {};
    engine.targetMidi(-1);
    engine.publish(p);
    refresh(true);
}
} // namespace fw
