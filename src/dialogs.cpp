#include "plugin_paths.h"
#include "window.h"
#include <QtWidgets>
namespace fw {
namespace {
void buttons(QDialog& dialog, QBoxLayout* layout, QString accept) {
    auto box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    box->button(QDialogButtonBox::Ok)->setText(accept);
    box->button(QDialogButtonBox::Ok)->setObjectName("primary");
    QObject::connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(box);
}
} // namespace
void Window::configure() {
    if (take)
        return;
    engine.playing = false;
    QDialog dialog(this);
    dialog.setWindowTitle("Audio setup");
    dialog.setMinimumWidth(480);
    auto box = new QVBoxLayout(&dialog);
    box->setSpacing(16);
    auto form = new QFormLayout;
    form->setSpacing(11);
    box->addLayout(form);
    QComboBox driver, output, capture, channels, buffer;
    QSpinBox offset;
    offset.setRange(-48000, 48000);
    offset.setSuffix(" samples");
    offset.setValue(config.offset);
    auto choices = device.drivers();
    for (auto& d : choices)
        driver.addItem(d.isEmpty() ? "System default" : d, d);
    driver.setCurrentIndex(std::max(0, driver.findData(config.driver)));
    form->addRow("Audio system", &driver);
    form->addRow("Playback", &output);
    form->addRow("Capture", &capture);
    for (auto n : {0, 1, 2, 4, 6, 8})
        channels.addItem(n ? QString::number(n) : "Off", n);
    channels.setCurrentIndex(channels.findData(config.channels ? config.channels : 2));
    form->addRow("Input channels", &channels);
    for (int n : {64, 128, 256, 512, 1024, 2048})
        buffer.addItem(
            QString("%1 frames   ·   %2 ms per block").arg(n).arg(n * 1000. / rate, 0, 'f', 2), n);
    buffer.setCurrentIndex(buffer.findData(config.buffer));
    form->addRow("Buffer", &buffer);
    form->addRow("Shift takes earlier", &offset);
    auto note = new QLabel;
    note->setWordWrap(true);
    note->setMinimumWidth(390);
    box->addWidget(note);
    auto scan = [&] {
        auto backend = driver.currentData().toString();
        bool jack = backend == "jack";
        try {
            device.select(backend);
            note->setText(
                jack ? "48 kHz JACK graph. The server controls the buffer. Repatch Fretwork ports in "
                       "your graph manager as needed."
                     : "48 kHz session. Use the same interface for capture and playback. Buffer time "
                       "excludes driver and hardware latency. Use headphones for monitoring.");
        } catch (const std::exception& e) {
            note->setText(e.what());
        }
        auto fill = [&](QComboBox& choice, QString selected, bool in) {
            choice.clear();
            choice.addItem(jack ? "JACK graph" : "Default device", QString());
            for (auto& s : device.names(in))
                choice.addItem(s, s);
            choice.setCurrentIndex(std::max(0, choice.findData(selected)));
            choice.setEnabled(!jack);
        };
        fill(output, config.output, false);
        fill(capture, config.input, true);
        buffer.setEnabled(!jack);
    };
    connect(&driver, qOverload<int>(&QComboBox::activated), &dialog, scan);
    buttons(dialog, box, "Apply");
    scan();
    auto prev = config;
    if (dialog.exec()) {
        config = {driver.currentData().toString(), capture.currentData().toString(),
                  output.currentData().toString(), channels.currentData().toInt(),
                  buffer.currentData().toInt(),    offset.value()};
    }
    try {
        device.open(config);
        QSettings s;
        s.setValue("driver", config.driver);
        s.setValue("input", config.input);
        s.setValue("output", config.output);
        s.setValue("buffer", config.buffer);
        s.setValue("offset", config.offset);
        message(config.channels ? "Capture enabled   ·   Choose a channel on the selected track"
                                : "Capture off");
    } catch (const std::exception& e) {
        config = prev;
        QString text = e.what();
        try {
            device.open(prev);
            text += "\nPrevious audio configuration restored.";
        } catch (...) {
            text += "\nAudio offline. You can still edit and export.";
        }
        error(text);
    }
    if (!device.captureActive()) {
        for (auto& t : p.tracks)
            t.monitor = false;
        engine.publish(p);
    }
    refresh();
}
void Window::exportAudio() {
    if (take)
        stop();
    if (!p.end()) {
        message("Create or import a clip before exporting");
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle("Export stereo mix");
    dialog.setMinimumWidth(360);
    auto box = new QVBoxLayout(&dialog);
    auto form = new QFormLayout;
    box->addLayout(form);
    QComboBox range, format;
    range.addItems({"Entire arrangement", "Loop range"});
    format.addItems({"WAV  ·  24-bit / 48 kHz", "FLAC  ·  24-bit / 48 kHz"});
    QDoubleSpinBox tail;
    tail.setRange(0, 30);
    tail.setSuffix(" seconds");
    tail.setValue(1);
    form->addRow("Range", &range);
    form->addRow("Format", &format);
    form->addRow("Effect tail", &tail);
    buttons(dialog, box, "Choose file");
    if (!dialog.exec())
        return;
    QDir().mkpath(sessionsDir());
    QString ext = format.currentIndex() ? ".flac" : ".wav";
    QString file = QFileDialog::getSaveFileName(this, "Export mix", sessionsDir() + "/" + p.name + ext,
                                                "Audio (*" + ext + ")");
    if (file.isEmpty())
        return;
    if (!file.endsWith(ext, Qt::CaseInsensitive))
        file += ext;
    if (QFileInfo(file).absoluteDir().dirName().endsWith(".fret.media")) {
        error("Choose a location outside project media.");
        return;
    }
    engine.playing = false;
    refresh(false);
    protect([&] {
        QProgressDialog progress("Rendering mix…", "Cancel", 0, 100, this);
        progress.setWindowModality(Qt::WindowModal);
        engine.park();
        timer.stop();
        try {
            bounce(
                p, file, range.currentIndex() ? p.left : 0, range.currentIndex() ? p.right : p.end(),
                [&](double n) {
                    progress.setValue(int(100 * n));
                    return !progress.wasCanceled();
                },
                Frame(tail.value() * rate));
        } catch (...) {
            resetPlugins(p);
            engine.resume();
            timer.start();
            throw;
        }
        engine.resume();
        timer.start();
        message("Exported    ·    " + file);
    });
}
void Window::insert() {
    if (take)
        return;
    QDialog dialog(this);
    dialog.setWindowTitle("Insert on " + track().name);
    dialog.setObjectName("pluginPicker");
    dialog.resize(565, 450);
    auto box = new QVBoxLayout(&dialog);
    box->setSpacing(10);
    auto query = new QLineEdit;
    query->setPlaceholderText("Find an effect or instrument");
    box->addWidget(query);
    auto list = new QListWidget;
    box->addWidget(list);
    auto row = new QHBoxLayout;
    box->addLayout(row);
    auto scan = new QPushButton("Scan plug-ins"), choose = new QPushButton("Choose file…");
    auto windows = new QPushButton("Windows plug-ins…");
    auto test = new QPushButton("Test editor");
    test->setObjectName("testEditor");
    test->setEnabled(false);
    test->setToolTip("Run a temporary copy of a trusted VST and check its X11 window twice.");
    windows->setObjectName("windowsPlugins");
    row->addWidget(scan);
    row->addWidget(windows);
    row->addWidget(choose);
    row->addWidget(test);
    auto note = new QLabel(
        "Only scan and load plug-ins you trust. Each external insert runs in a separate process.");
    note->setWordWrap(true);
    note->setTextFormat(Qt::PlainText);
    box->addWidget(note);
    std::vector<Descriptor> units = builtins();
    static std::vector<Descriptor> known;
    connect(list, &QListWidget::currentRowChanged, &dialog, [&](int index) {
        test->setEnabled(index >= 0 && index < int(units.size()) &&
                         (units[index].format == "VST3" || units[index].format == "VST2"));
    });
    connect(test, &QPushButton::clicked, &dialog, [&] {
        int index = list->currentRow();
        if (index < 0 || index >= int(units.size()))
            return;
        const auto file = units[index].path;
        QProgressDialog wait("Checking the plug-in. Keep its editor visible…", "Cancel", 0, 0, &dialog);
        wait.setWindowModality(Qt::WindowModal);
        wait.setMinimumDuration(0);
        QProcess check;
        check.setProcessChannelMode(QProcess::MergedChannels);
        check.start(QCoreApplication::applicationFilePath(), {"--check-vst-gui", file});
        QElapsedTimer watch;
        watch.start();
        while (!check.waitForFinished(40) && check.state() != QProcess::NotRunning) {
            QApplication::processEvents();
            if (wait.wasCanceled() || watch.elapsed() > 135000) {
                check.kill();
                check.waitForFinished(500);
                note->setText("Editor test cancelled or timed out.");
                return;
            }
        }
        auto report = QString::fromLocal8Bit(check.readAll()).trimmed();
        note->setToolTip(report.right(2000));
        note->setText(report.isEmpty() ? "Editor test could not start." : report.right(360));
    });
    auto populate = [&] {
        units = builtins();
        units.insert(units.end(), known.begin(), known.end());
        list->clear();
        for (auto& item : units) {
            auto platform = windowsWrapper(item.path) ? "Windows  /  " : "";
            auto widget = new QListWidgetItem(item.name + "     ·     " + platform + item.format, list);
            widget->setToolTip(item.path.isEmpty() ? item.id : item.path);
            widget->setHidden(!widget->text().contains(query->text(), Qt::CaseInsensitive));
        }
        for (int i = 0; i < list->count(); ++i)
            if (!list->item(i)->isHidden()) {
                list->setCurrentRow(i);
                break;
            }
    };
    populate();
    connect(query, &QLineEdit::textChanged, &dialog, populate);
    auto probe = [&](QStringList files) {
        if (files.isEmpty()) {
            note->setText("No Linux wrappers found. Add a directory containing Windows plug-ins and "
                          "sync it with yabridge.");
            return;
        }
        QProgressDialog progress("Scanning plug-ins…", "Cancel", 0, files.size(), &dialog);
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(100);
        int i = 0, failed = 0;
        QStringList problems;
        int selected = -1;
        for (auto& file : files) {
            progress.setLabelText("Scanning " + QFileInfo(file).fileName());
            progress.setValue(i++);
            if (progress.wasCanceled())
                break;
            QProcess child;
            child.start(QCoreApplication::applicationFilePath(), {"--probe", file});
            QElapsedTimer watch;
            watch.start();
            while (!child.waitForFinished(40) && child.state() != QProcess::NotRunning) {
                QApplication::processEvents();
                if (progress.wasCanceled() || watch.elapsed() > (windowsWrapper(file) ? 45000 : 8000)) {
                    child.kill();
                    child.waitForFinished(500);
                    break;
                }
            }
            auto result = child.readAllStandardOutput();
            auto tag = result.lastIndexOf("FRETWORK:");
            auto rows = tag >= 0
                            ? QJsonDocument::fromJson(result.mid(tag + 9).split('\n').first()).array()
                            : QJsonArray{};
            if (child.exitStatus() != QProcess::NormalExit || child.exitCode() || tag < 0 ||
                (rows.empty() && file != "@lv2")) {
                auto why = QString::fromLocal8Bit(child.readAllStandardError().right(600)).trimmed();
                if (problems.size() < 10)
                    problems << QFileInfo(file).fileName() + "  " +
                                    (why.isEmpty() ? "Probe failed or no supported entry" : why);
                ++failed;
                continue;
            }
            for (auto v : rows) {
                auto a = v.toArray();
                if (a.size() != 4)
                    continue;
                Descriptor d{a[0].toString(), a[1].toString(), a[2].toString(), a[3].toString()};
                auto it = std::find_if(known.begin(), known.end(), [&](auto& q) {
                    return d.format == q.format && d.id == q.id && d.path == q.path;
                });
                if (selected < 0)
                    selected = int(builtins().size() + std::distance(known.begin(), it));
                if (it == known.end())
                    known.push_back(d);
                else
                    *it = d;
            }
        }
        query->clear();
        populate();
        if (selected >= 0)
            list->setCurrentRow(selected);
        note->setToolTip(problems.join("\n"));
        note->setText(files.size() == 1 && !problems.empty()
                          ? problems.first().left(240)
                          : QString("%1 external entries   ·   %2 failed probes%3")
                                .arg(known.size())
                                .arg(failed)
                                .arg(failed ? "   ·   Hover here for details." : ""));
    };
    connect(scan, &QPushButton::clicked, &dialog, [&] {
        auto files = pluginFiles();
        files.prepend("@lv2");
        probe(files);
    });
    connect(choose, &QPushButton::clicked, &dialog, [&] {
        auto path = QFileDialog::getOpenFileName(&dialog, "Choose a plug-in binary", QDir::homePath(),
                                                 "Plug-in (*.so *.clap *.vst3 *.dll *.DLL)", nullptr,
                                                 QFileDialog::DontResolveSymlinks);
        if (!path.isEmpty())
            protect([&] { probe({pluginBinary(path)}); });
    });
    connect(windows, &QPushButton::clicked, &dialog, [&] {
        QDialog setup(&dialog);
        setup.setObjectName("windowsSetup");
        setup.setWindowTitle("Windows plug-ins");
        setup.resize(650, 375);
        auto layout = new QVBoxLayout(&setup);
        auto description =
            new QLabel("Fretwork uses Wine and yabridge. Add a trusted Windows VST folder or scan "
                       "existing wrappers. "
                       "Only run plug-ins you trust. Wine programs can access your files.");
        description->setWordWrap(true);
        layout->addWidget(description);
        auto prefix = new QLabel("Private Wine prefix    /    " + pluginHome() + "/wine");
        prefix->setTextInteractionFlags(Qt::TextSelectableByMouse);
        prefix->setWordWrap(true);
        layout->addWidget(prefix);
        auto log = new QPlainTextEdit;
        log->setReadOnly(true);
        log->setPlainText(
            "Install Windows VSTs in the private prefix, then choose Sync defaults.\n"
            "For an existing Wine prefix, add its VST folder directly.\n\n"
            "To get the bridge and free examples, run tools/try-vsts in the Fretwork source folder.");
        layout->addWidget(log);
        auto commands = new QHBoxLayout;
        layout->addLayout(commands);
        auto add = new QPushButton("Add folder and sync…");
        auto defaults = new QPushButton("Sync defaults");
        auto sync = new QPushButton("Resync");
        auto status = new QPushButton("Status");
        auto search = new QPushButton("Scan wrappers");
        search->setObjectName("scanWrappers");
        for (auto b : {add, defaults, sync, status, search}) {
            commands->addWidget(b);
            b->setAutoDefault(false);
        }
        auto execute = [&](QStringList args) {
            auto exe = QCoreApplication::applicationDirPath() + "/fretwork-windows";
            if (!QFileInfo(exe).isExecutable()) {
                log->setPlainText("Install fretwork-windows beside the app and try again.");
                return;
            }
            auto env = QProcessEnvironment::systemEnvironment();
            env.insert("FRETWORK_PLUGIN_HOME", pluginHome());
            QProcess proc;
            proc.setProcessEnvironment(env);
            proc.setProcessChannelMode(QProcess::MergedChannels);
            QProgressDialog wait("Updating Windows plug-ins…", "Cancel", 0, 0, &setup);
            wait.setWindowModality(Qt::WindowModal);
            wait.setMinimumDuration(0);
            log->clear();
            proc.start(exe, args);
            QElapsedTimer watch;
            watch.start();
            while (!proc.waitForFinished(60) && proc.state() != QProcess::NotRunning) {
                auto text = proc.readAll();
                if (!text.isEmpty())
                    log->appendPlainText(QString::fromLocal8Bit(text).trimmed());
                QApplication::processEvents();
                if (wait.wasCanceled() || watch.elapsed() > 120000) {
                    proc.kill();
                    proc.waitForFinished(500);
                    log->appendPlainText("Stopped. Check the bridge status before rescanning.");
                    return;
                }
            }
            log->appendPlainText(QString::fromLocal8Bit(proc.readAll()).trimmed());
            if (proc.exitStatus() == QProcess::NormalExit && !proc.exitCode() &&
                proc.error() != QProcess::FailedToStart) {
                if (args.first() != "--status")
                    setup.accept();
            } else
                log->appendPlainText("Check Wine and yabridge, then try again.");
        };
        connect(status, &QPushButton::clicked, &setup, [&] { execute({"--status"}); });
        connect(defaults, &QPushButton::clicked, &setup, [&] { execute({"--defaults"}); });
        connect(sync, &QPushButton::clicked, &setup, [&] { execute({"--sync"}); });
        connect(add, &QPushButton::clicked, &setup, [&] {
            auto folder = QFileDialog::getExistingDirectory(&setup, "Trusted Windows plug-in folder",
                                                            QDir::homePath());
            if (!folder.isEmpty())
                execute({"--add", folder});
        });
        connect(search, &QPushButton::clicked, &setup, &QDialog::accept);
        if (setup.exec()) {
            std::erase_if(known, [](const auto& d) { return windowsWrapper(d.path); });
            populate();
            probe(discoverPlugins(windowsRoots()));
            query->setText("Windows  /");
        }
    });
    buttons(dialog, box, "Insert");
    connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    if (!dialog.exec() || list->currentRow() < 0 || list->currentItem()->isHidden())
        return;
    protect([&] {
        auto s = load(units.at(list->currentRow()));
        if (s.unit->instrument && !track().instrument())
            fail("Select an instrument track first");
        if (s.unit->instrument)
            for (auto& old : track().rack)
                if (old.unit && old.unit->instrument)
                    fail("Remove the current instrument first");
        remember();
        if (s.unit->instrument)
            track().rack.insert(track().rack.begin(), s);
        else
            track().rack.push_back(s);
        tabs->setCurrentIndex(0);
        modified(true);
        message("Inserted   ·   " + s.desc.name);
    });
}
} // namespace fw
namespace fw {
void Window::tune() {
    if (take)
        return;
    if (!device.captureActive())
        configure();
    if (!device.captureActive())
        return;
    int channel = track().input;
    if (track().inputsNeeded() > config.channels) {
        error("Choose an enabled input channel first.");
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle("Guitar tuner");
    dialog.setMinimumWidth(420);
    auto box = new QVBoxLayout(&dialog);
    box->setContentsMargins(28, 22, 28, 22);
    box->setSpacing(15);
    auto title =
        new QLabel((channel < 0 ? QString("Inputs %1 + %2").arg(-channel * 2 - 1).arg(-channel * 2)
                                : QString("Input %1").arg(channel + 1)) +
                   "    /    A4 = 440 Hz");
    auto note = new QLabel("—");
    auto status = new QLabel("Play a single string");
    auto meter = new QSlider(Qt::Horizontal);
    meter->setRange(-50, 50);
    meter->setValue(0);
    meter->setAttribute(Qt::WA_TransparentForMouseEvents);
    meter->setFocusPolicy(Qt::NoFocus);
    for (auto* label : {title, note, status})
        label->setAlignment(Qt::AlignCenter);
    box->addWidget(title);
    box->addWidget(note);
    box->addWidget(meter);
    box->addWidget(status);
    auto close = new QPushButton("Close");
    box->addWidget(close);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    QTimer update;
    note->setStyleSheet("font-size:52px;font-weight:bold;");
    connect(&update, &QTimer::timeout, &dialog, [&] {
        float f = engine.tuner.frequency();
        if (f < 0)
            return;
        if (f == 0) {
            meter->setValue(0);
            note->setText("—");
            status->setText("Play a single string");
            return;
        }
        double key = 69 + 12 * std::log2(f / 440.);
        int nearest = qRound(key), cents = qRound((key - nearest) * 100);
        const QStringList names = {"C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"};
        note->setText(names[nearest % 12] + QString::number(nearest / 12 - 1));
        meter->setValue(cents);
        QString hint = std::abs(cents) <= 4 ? "In tune" : (cents < 0 ? "Flat" : "Sharp");
        note->setStyleSheet("font-size:52px;font-weight:bold;color:" +
                            QString(std::abs(cents) <= 4 ? "#5ee4bf" : "#ffbb71"));
        status->setText(
            QString("%1 Hz    /    %2 cents    /    %3").arg(f, 0, 'f', 1).arg(cents).arg(hint));
    });
    engine.tuner.listen(channel);
    update.start(110);
    dialog.exec();
    engine.tuner.stop();
}
} // namespace fw
