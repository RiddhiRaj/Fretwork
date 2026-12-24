#include "window.h"
#include <QtWidgets>

namespace fw {
void Window::editRouting(int index) {
    if (take)
        return;
    auto draft = p;
    auto& t = draft.tracks.at(index);
    QDialog dialog(this);
    dialog.setObjectName("routingEditor");
    dialog.setWindowTitle("Routing   /   " + t.name);
    dialog.setMinimumWidth(600);
    auto root = new QVBoxLayout(&dialog);
    root->setContentsMargins(20, 16, 20, 16);
    root->setSpacing(12);
    auto heading = new QHBoxLayout;
    root->addLayout(heading);
    auto number = [](int i) { return QString("%1").arg(i + 1, 2, 10, QChar('0')); };
    auto name = [&](int i) { return number(i) + "   " + p.tracks[i].name; };
    auto title = new QLabel(dialog.fontMetrics().elidedText(name(index), Qt::ElideRight, 335));
    title->setObjectName("big");
    title->setStyleSheet("color:" + color(t.color).name());
    heading->addWidget(title, 1);
    auto kind = new QLabel(t.voice == Voice::Return ? "RETURN"
                           : t.voice == Voice::Bus  ? "BUS"
                           : t.instrument()         ? "INSTRUMENT"
                                                    : "AUDIO");
    kind->setObjectName("dim");
    heading->addWidget(kind);

    auto viewport = new QScrollArea;
    auto page = new QWidget;
    viewport->setWidget(page);
    viewport->setWidgetResizable(true);
    viewport->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport->viewport()->setAutoFillBackground(false);
    page->setAutoFillBackground(false);
    root->addWidget(viewport, 1);
    auto sections = new QVBoxLayout(page);
    sections->setContentsMargins(0, 0, 4, 0);
    sections->setSpacing(12);
    auto section = [&](const QString& label, const QString& help) {
        auto panel = new QFrame;
        panel->setObjectName("module");
        sections->addWidget(panel);
        auto grid = new QGridLayout(panel);
        grid->setContentsMargins(15, 12, 15, 14);
        grid->setSpacing(9);
        auto h = new QLabel(label);
        h->setObjectName("heading");
        grid->addWidget(h, 0, 0, 1, 4);
        auto hint = new QLabel(help);
        hint->setObjectName("dim");
        grid->addWidget(hint, 1, 0, 1, 4);
        grid->setColumnStretch(2, 1);
        return grid;
    };
    auto footer = new QLabel;
    footer->setObjectName("routeStatus");
    footer->setWordWrap(true);
    footer->setMinimumHeight(34);
    root->addWidget(footer);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto apply = buttons->button(QDialogButtonBox::Ok);
    apply->setObjectName("primary");
    apply->setText("Apply routing");
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    bool previewed = false;
    auto preview = [&] {
        try {
            engine.publish(draft);
            previewed = true;
            footer->setStyleSheet("color:#65e4c0");
            footer->setText("Preview active    ·    Cancel restores the original mix");
            apply->setEnabled(true);
            updateLatency();
        } catch (const std::exception& e) {
            footer->setStyleSheet("color:#ff9d86");
            footer->setText(QString::fromUtf8(e.what()));
            apply->setEnabled(false);
        }
    };
    auto combo = [] {
        auto box = new QComboBox;
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(10);
        box->setMaxVisibleItems(12);
        return box;
    };
    auto output = combo();
    output->setObjectName("outputBus");
    output->addItem("Master", -1);
    int count = int(p.tracks.size());
    for (int i = 0; i < count; ++i)
        if (i != index && p.tracks[i].voice == Voice::Bus)
            output->addItem(name(i), i);
    output->setCurrentIndex(output->findData(t.output));
    auto main =
        section("Output", output->count() > 1
                              ? "Send this channel to one destination."
                              : "Use + Bus in the mixer to group channels under a shared fader.");
    main->addWidget(output, 2, 0, 1, 4);
    connect(output, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&, output] {
        t.output = output->currentData().toInt();
        preview();
    });

    auto sends = section(
        "Sends", "Pre taps after inserts. Post follows the channel fader and pan. Mute closes both.");
    for (int i = 0; i < count; ++i) {
        if (i == index || p.tracks[i].voice != Voice::Return)
            continue;
        auto enable = new QCheckBox(dialog.fontMetrics().elidedText(name(i), Qt::ElideRight, 157));
        enable->setObjectName(QString("send%1").arg(i));
        enable->setToolTip(name(i));
        enable->setMinimumWidth(170);
        auto where = new QComboBox;
        where->setObjectName(QString("tap%1").arg(i));
        where->addItems({"Post", "Pre"});
        auto db = new QDoubleSpinBox;
        db->setObjectName(QString("level%1").arg(i));
        db->setDecimals(1);
        db->setRange(-60, 12);
        db->setSuffix(" dB");
        db->setSpecialValueText("Off");
        db->setSingleStep(.5);
        db->setFixedWidth(100);
        auto level = new QSlider(Qt::Horizontal);
        level->setRange(-600, 120);
        auto active =
            std::find_if(t.sends.begin(), t.sends.end(), [i](auto& s) { return s.target == i; });
        enable->setChecked(active != t.sends.end());
        where->setCurrentIndex(enable->isChecked() && active->pre ? 1 : 0);
        db->setValue(enable->isChecked() ? active->db : -12);
        level->setValue(qRound(db->value() * 10));
        int row = sends->rowCount();
        sends->addWidget(enable, row, 0);
        sends->addWidget(where, row, 1);
        sends->addWidget(level, row, 2);
        sends->addWidget(db, row, 3);
        auto toggle = [=] {
            where->setEnabled(enable->isChecked());
            db->setEnabled(enable->isChecked());
            level->setEnabled(enable->isChecked());
        };
        toggle();
        auto change = [&, i, enable, where, db, toggle] {
            toggle();
            auto found =
                std::find_if(t.sends.begin(), t.sends.end(), [i](auto& s) { return s.target == i; });
            Send send{i, float(db->value()), where->currentIndex() == 1};
            if (!enable->isChecked()) {
                if (found != t.sends.end())
                    t.sends.erase(found);
            } else if (found == t.sends.end())
                t.sends.push_back(send);
            else
                *found = send;
            preview();
        };
        connect(level, &QSlider::valueChanged, &dialog, [db](int v) { db->setValue(v * .1); });
        connect(db, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog,
                [level, change](double v) {
                    QSignalBlocker block(level);
                    level->setValue(qRound(v * 10));
                    change();
                });
        connect(enable, &QCheckBox::toggled, &dialog, change);
        connect(where, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, change);
    }
    if (sends->rowCount() == 2)
        sends->addWidget(new QLabel("Add a return in the mixer to share an effect."), 2, 0, 1, 4);

    auto keys =
        section("Sidechains",
                "Select a post-fader signal to drive an insert without mixing it into this channel.");
    for (int j = 0; j < int(t.rack.size()); ++j) {
        auto& slot = t.rack[j];
        if ((!slot.unit || !slot.unit->acceptsSidechain) && slot.sidechain < 0)
            continue;
        auto input = combo();
        input->setObjectName(QString("key%1").arg(j));
        input->addItem("Off   ·   No external key", -1);
        for (int i = 0; i < count; ++i)
            if (i != index)
                input->addItem(name(i), i);
        input->setCurrentIndex(input->findData(slot.sidechain));
        int row = keys->rowCount();
        auto text =
            dialog.fontMetrics().elidedText(number(j) + "   " + slot.desc.name, Qt::ElideRight, 205);
        keys->addWidget(new QLabel(text), row, 0, 1, 2);
        keys->addWidget(input, row, 2, 1, 2);
        connect(input, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&, j, input] {
            t.rack[j].sidechain = input->currentData().toInt();
            preview();
        });
    }
    if (keys->rowCount() == 2)
        keys->addWidget(
            new QLabel("Insert Compressor, Noise gate or a plug-in with a sidechain input."), 2, 0, 1,
            4);
    sections->addStretch();
    footer->setText("Changes preview during playback. Apply saves them as one undo step.");
    footer->setStyleSheet("color:#abc0d3");
    dialog.resize(652, std::min(660, sections->sizeHint().height() + 162));
    if (dialog.exec() && apply->isEnabled() && previewed) {
        remember();
        p = std::move(draft);
        modified(true);
    } else if (previewed) {
        engine.publish(p);
        updateLatency();
    }
}
} // namespace fw
