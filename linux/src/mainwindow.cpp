#include "mainwindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMenu>
#include <QSettings>
#include <QStandardPaths>
#include <QStyle>
#include <QVBoxLayout>
#include <unistd.h>

#include "log.h"
#include "settingsdialog.h"
#include "util.h"

namespace
{
QSettings& Cfg()
{
    static QSettings s(QStringLiteral("SimpleWebcam"), QStringLiteral("SimpleWebcam"));
    return s;
}

const char* const kAudioNames[4] = { "MicOut", "MicMon", "OvOut", "OvMon" };

// Names of the programs that have the virtual camera open (only what this user can see).
QStringList CameraUsers(const QString& device)
{
    QStringList names;
    if (device.isEmpty()) return names;
    const qint64 self = QCoreApplication::applicationPid();
    const QStringList pids = QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& pid : pids)
    {
        bool isNum = false;
        const qint64 n = pid.toLongLong(&isNum);
        if (!isNum || n == self) continue;
        const QDir fdDir(QStringLiteral("/proc/") + pid + QStringLiteral("/fd"));
        for (const QString& fd : fdDir.entryList(QDir::Files | QDir::System | QDir::NoDotAndDotDot))
        {
            if (QFile::symLinkTarget(fdDir.filePath(fd)) != device) continue;
            QFile comm(QStringLiteral("/proc/") + pid + QStringLiteral("/comm"));
            QString name = comm.open(QIODevice::ReadOnly) ? QString::fromLocal8Bit(comm.readAll()).trimmed() : pid;
            if (!names.contains(name)) names << name;
            break;
        }
    }
    return names;
}
} // namespace

MainWindow::MainWindow(Overlay* overlay, AudioEngine* audio, Pipeline* pipeline, LoopbackOutput* output)
    : overlay_(overlay), audio_(audio), pipeline_(pipeline), output_(output)
{
    setWindowTitle(QStringLiteral("SimpleWebcam"));
    setWindowIcon(QIcon(QStringLiteral(":/simplewebcam.png")));
    BuildUi();

    RefreshMics();
    RefreshCameras();
    LoadAudioSettings();
    overlayEdit_->setText(Cfg().value(QStringLiteral("OverlaySource")).toString());
    overlayOn_->setChecked(Cfg().value(QStringLiteral("OverlayEnabled"), false).toBool());
    autostart_->setChecked(AutostartEnabled());
    loading_ = false;
    OnOverlayChanged();

    // Cameras come and go: /dev changes are noticed and the lists are refreshed a moment later.
    devWatch_.addPath(QStringLiteral("/dev"));
    devTimer_.setSingleShot(true);
    devTimer_.setInterval(700);
    connect(&devWatch_, &QFileSystemWatcher::directoryChanged, this, [this] { devTimer_.start(); });
    connect(&devTimer_, &QTimer::timeout, this, [this] { RefreshCameras(); });

    pollTimer_.setInterval(2000);
    connect(&pollTimer_, &QTimer::timeout, this, [this] { Poll(); });
    pollTimer_.start();
    Poll();
    statusTimer_.setInterval(500);
    connect(&statusTimer_, &QTimer::timeout, this, [this] { UpdateStatus(); });
    statusTimer_.start();
    UpdateStatus();
}

MainWindow::~MainWindow() { StopCamera(); }

std::atomic<float>& MainWindow::Gain(int i)
{
    AudioMix& m = audio_->mix;
    return i == 0 ? m.micOut : i == 1 ? m.micMon : i == 2 ? m.ovOut : m.ovMon;
}

std::atomic<bool>& MainWindow::Mute(int i)
{
    AudioMix& m = audio_->mix;
    return i == 0 ? m.micOutMute : i == 1 ? m.micMonMute : i == 2 ? m.ovOutMute : m.ovMonMute;
}

// ------------------------------------------------------------------------------------------------------------------ layout

void MainWindow::BuildUi()
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 12);
    root->setSpacing(6);
    auto bold = [](const QString& t) {
        auto* l = new QLabel(t);
        QFont f = l->font();
        f.setBold(true);
        l->setFont(f);
        return l;
    };

    // input device and its resolution, side by side
    auto* top = new QGridLayout;
    top->setHorizontalSpacing(12);
    top->addWidget(bold(tr("Input Device")), 0, 0);
    top->addWidget(bold(tr("Device Resolution")), 0, 1);
    camCombo_ = new QComboBox;
    modeCombo_ = new QComboBox;
    camCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    modeCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    camCombo_->setMinimumContentsLength(16);
    modeCombo_->setMinimumContentsLength(16);
    top->addWidget(camCombo_, 1, 0);
    top->addWidget(modeCombo_, 1, 1);
    root->addLayout(top);
    root->addSpacing(6);

    // output
    auto* outRow = new QHBoxLayout;
    outLabel_ = bold(tr("SimpleWebcam Output"));
    outRow->addWidget(outLabel_);
    outRow->addStretch();
    link_ = new QToolButton;
    link_->setCheckable(true);
    link_->setText(QStringLiteral("↔"));
    link_->setToolTip(tr("Sync: SimpleWebcam Output follows the Device Resolution. Turn off to choose it yourself."));
    outRow->addWidget(link_);
    root->addLayout(outRow);
    outCombo_ = new QComboBox;
    root->addWidget(outCombo_);
    root->addSpacing(6);

    // overlay
    root->addWidget(bold(tr("HTML Overlay (web address or file)")));
    overlayEdit_ = new QLineEdit;
    overlayEdit_->setPlaceholderText(QStringLiteral("https://example.com/overlay.html  or  /home/you/overlay.html"));
    root->addWidget(overlayEdit_);
    auto* ovRow = new QHBoxLayout;
    overlayOn_ = new QCheckBox(tr("Show overlay"));
    ovRow->addWidget(overlayOn_);
    ovRow->addStretch();
    interactBtn_ = new QPushButton(tr("Interact"));
    auto* reload = new QPushButton(tr("Reload"));
    auto* browse = new QPushButton(tr("Browse…"));
    ovRow->addWidget(interactBtn_);
    ovRow->addWidget(reload);
    ovRow->addWidget(browse);
    root->addLayout(ovRow);
    root->addSpacing(6);

    // virtual microphone
    auto* micHead = new QHBoxLayout;
    micHead->addWidget(bold(tr("Virtual Microphone")));
    micHead->addStretch();
    micLevel_ = new QLabel;
    micHead->addWidget(micLevel_);
    root->addLayout(micHead);
    micCombo_ = new QComboBox;
    root->addWidget(micCombo_);

    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(8);
    grid->addWidget(new QLabel(tr("To virtual mic")), 0, 1, 1, 2);
    grid->addWidget(new QLabel(tr("You hear (monitor)")), 0, 3, 1, 2);
    const QString rows[2] = { tr("Microphone"), tr("HTML overlay") };
    for (int row = 0; row < 2; ++row)
    {
        grid->addWidget(new QLabel(rows[row]), row + 1, 0);
        for (int col = 0; col < 2; ++col)
        {
            const int i = row * 2 + col;
            mute_[i] = new QToolButton;
            mute_[i]->setCheckable(true);
            mute_[i]->setToolTip(col == 0 ? tr("Mute towards the virtual microphone") : tr("Mute what you hear"));
            slider_[i] = new QSlider(Qt::Horizontal);
            slider_[i]->setRange(0, 100);
            slider_[i]->setValue(100);
            grid->addWidget(mute_[i], row + 1, 1 + col * 2);
            grid->addWidget(slider_[i], row + 1, 2 + col * 2);
            connect(mute_[i], &QToolButton::toggled, this, [this, i] { OnAudioChanged(i); });
            connect(slider_[i], &QSlider::valueChanged, this, [this, i] { OnAudioChanged(i); });
        }
    }
    grid->setColumnStretch(2, 1);
    grid->setColumnStretch(4, 1);
    root->addLayout(grid);
    audioNote_ = new QLabel;
    audioNote_->setWordWrap(true);
    audioNote_->setMinimumHeight(36);
    root->addWidget(audioNote_);
    root->addSpacing(6);

    // status, buttons
    auto* bottom = new QHBoxLayout;
    status_ = new QLabel;
    status_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    status_->setMinimumHeight(88);
    bottom->addWidget(status_, 1);
    auto* col = new QVBoxLayout;
    auto* hide = new QPushButton(tr("Hide"));
    auto* quit = new QPushButton(tr("Quit"));
    auto* settings = new QPushButton(tr("Settings"));
    col->addWidget(hide);
    col->addWidget(quit);
    col->addWidget(settings);
    col->addStretch();
    bottom->addLayout(col);
    root->addLayout(bottom);

    auto* foot = new QHBoxLayout;
    autostart_ = new QCheckBox(tr("Start with login"));
    foot->addWidget(autostart_);
    foot->addStretch();
    auto* ver = new QLabel(QStringLiteral("SimpleWebcam %1").arg(QStringLiteral(SW_VERSION_STR)));
    ver->setEnabled(false);
    foot->addWidget(ver);
    root->addLayout(foot);

    connect(camCombo_, qOverload<int>(&QComboBox::activated), this, [this] { OnCameraChosen(); });
    connect(modeCombo_, qOverload<int>(&QComboBox::activated), this, [this] { OnModeChosen(); });
    connect(outCombo_, qOverload<int>(&QComboBox::activated), this, [this] { OnOutputChosen(); });
    connect(link_, &QToolButton::toggled, this, [this](bool on) { OnLinkToggled(on); });
    connect(overlayEdit_, &QLineEdit::editingFinished, this, [this] { OnOverlayChanged(); });
    connect(overlayOn_, &QCheckBox::toggled, this, [this] { OnOverlayChanged(); });
    connect(interactBtn_, &QPushButton::clicked, this, [this] { ToggleInteract(); });
    connect(reload, &QPushButton::clicked, this, [this] { overlay_->Reload(); });
    connect(browse, &QPushButton::clicked, this, [this] { BrowseOverlay(); });
    connect(micCombo_, qOverload<int>(&QComboBox::activated), this, [this] {
        const int i = micCombo_->currentIndex();
        const QString name = i > 0 && i <= mics_.size() ? mics_[i - 1].name : QString();
        Cfg().setValue(QStringLiteral("MicDevice"), name);
        audio_->SetMicDevice(name);
    });
    connect(hide, &QPushButton::clicked, this, [this] { close(); });
    connect(quit, &QPushButton::clicked, qApp, &QCoreApplication::quit);
    connect(settings, &QPushButton::clicked, this, [this] {
        ShowSettingsDialog(this, audio_, [this] { SaveDucking(); });
        swlog::Cleanup(swlog::Load().keepDays);
    });
    connect(autostart_, &QCheckBox::toggled, this, [this](bool on) {
        if (!loading_) SetAutostart(on);
    });
}

// --------------------------------------------------------------------------------------------------------- camera and output

namespace
{
// 1920 x 1080 or smaller at 30 fps or more when the camera has it (the list is sorted largest first), else the first.
int DefaultModeIndex(const QList<CamMode>& modes)
{
    for (int i = 0; i < modes.size(); ++i)
        if (modes[i].width * modes[i].height <= 1920 * 1080 && modes[i].Fps() >= 29) return i;
    return 0;
}
} // namespace

void MainWindow::RefreshCameras()
{
    const QString keep = haveCamera_ ? camera_.Key() : Cfg().value(QStringLiteral("Camera")).toString();
    cameras_ = ListCameras();
    camCombo_->blockSignals(true);
    camCombo_->clear();
    int sel = 0;
    for (int i = 0; i < cameras_.size(); ++i)
    {
        camCombo_->addItem(cameras_[i].name);
        if (cameras_[i].Key() == keep) sel = i;
    }
    camCombo_->setCurrentIndex(cameras_.isEmpty() ? -1 : sel);
    camCombo_->blockSignals(false);

    if (cameras_.isEmpty())
    {
        StopCamera();
        haveCamera_ = false;
        modes_.clear();
        modeCombo_->clear();
        FillOutputs();
        return;
    }
    if (haveCamera_ && cameras_[sel].Key() == camera_.Key() && capture_.Running())
    {
        camera_ = cameras_[sel]; // same camera; its node name may have changed
        return;
    }
    SelectCamera(cameras_[sel]);
}

void MainWindow::SelectCamera(const CamInfo& c)
{
    camera_ = c;
    haveCamera_ = true;
    Cfg().setValue(QStringLiteral("Camera"), c.Key());
    modes_ = ListModes(c.path);
    modeCombo_->blockSignals(true);
    modeCombo_->clear();
    for (const CamMode& m : modes_) modeCombo_->addItem(m.Label());
    int sel = modes_.isEmpty() ? -1 : DefaultModeIndex(modes_);
    const QString saved = Cfg().value(QStringLiteral("Mode/") + c.Key()).toString();
    for (int i = 0; i < modes_.size(); ++i)
        if (modes_[i].Key() == saved) sel = i;
    modeCombo_->setCurrentIndex(sel);
    modeCombo_->blockSignals(false);
    FillOutputs();
    StartCamera();
}

void MainWindow::OnCameraChosen()
{
    const int i = camCombo_->currentIndex();
    if (i >= 0 && i < cameras_.size()) SelectCamera(cameras_[i]);
}

void MainWindow::OnModeChosen()
{
    const int i = modeCombo_->currentIndex();
    if (i < 0 || i >= modes_.size()) return;
    Cfg().setValue(QStringLiteral("Mode/") + camera_.Key(), modes_[i].Key());
    FillOutputs();
    StartCamera();
}

void MainWindow::FillOutputs()
{
    outModes_.clear();
    for (const CamMode& m : modes_)
    {
        const OutMode o{ m.width & ~1, m.height, int(m.Fps() + 0.5) };
        if (o.fps > 0 && !outModes_.contains(o)) outModes_.append(o);
    }
    if (outModes_.isEmpty()) outModes_ = { { 1280, 720, 30 }, { 1920, 1080, 30 } };

    const int mi = modeCombo_->currentIndex();
    if (linked_ && mi >= 0 && mi < modes_.size()) out_ = { modes_[mi].width & ~1, modes_[mi].height, qMax(1, int(modes_[mi].Fps() + 0.5)) };
    else if (!linked_)
    {
        const QString saved = Cfg().value(QStringLiteral("Output")).toString(); // "1920x1080@30"
        for (const OutMode& o : outModes_)
            if (QStringLiteral("%1x%2@%3").arg(o.w).arg(o.h).arg(o.fps) == saved) out_ = o;
    }
    if (!outModes_.contains(out_)) outModes_.append(out_);

    outCombo_->blockSignals(true);
    outCombo_->clear();
    for (const OutMode& o : outModes_) outCombo_->addItem(QStringLiteral("%1 × %2, %3 fps").arg(o.w).arg(o.h).arg(o.fps));
    outCombo_->setCurrentIndex(int(outModes_.indexOf(out_)));
    outCombo_->blockSignals(false);
    outCombo_->setEnabled(!linked_);
    outLabel_->setText(linked_ ? tr("SimpleWebcam Output  (follows device)") : tr("SimpleWebcam Output"));
    link_->blockSignals(true);
    link_->setChecked(linked_);
    link_->blockSignals(false);
    ApplyOutput();
}

void MainWindow::ApplyOutput()
{
    pipeline_->SetOutput(out_.w, out_.h, out_.fps);
    if (!linked_) Cfg().setValue(QStringLiteral("Output"), QStringLiteral("%1x%2@%3").arg(out_.w).arg(out_.h).arg(out_.fps));
}

void MainWindow::OnLinkToggled(bool linked)
{
    linked_ = linked;
    Cfg().setValue(QStringLiteral("OutputLinked"), linked);
    FillOutputs();
}

void MainWindow::OnOutputChosen()
{
    const int i = outCombo_->currentIndex();
    if (i < 0 || i >= outModes_.size()) return;
    out_ = outModes_[i];
    ApplyOutput();
}

void MainWindow::StartCamera()
{
    StopCamera();
    const int mi = modeCombo_->currentIndex();
    if (!haveCamera_ || mi < 0 || mi >= modes_.size())
    {
        pipeline_->SetCameraActive(false);
        return;
    }
    cameraError_.clear();
    if (capture_.Start(camera_.path, modes_[mi], [this](const QImage& f) { pipeline_->PushCameraFrame(f); }))
        pipeline_->SetCameraActive(true);
    else
    {
        cameraError_ = capture_.Error();
        swlog::Write(QStringLiteral("camera: ") + cameraError_);
        pipeline_->SetCameraActive(false);
        retryAt_ = QDateTime::currentMSecsSinceEpoch() + 3000;
    }
}

void MainWindow::StopCamera()
{
    capture_.Stop();
    pipeline_->SetCameraActive(false);
}

// ------------------------------------------------------------------------------------------------------------------ overlay

void MainWindow::OnOverlayChanged()
{
    if (loading_) return;
    const QString text = overlayEdit_->text().trimmed();
    const bool on = overlayOn_->isChecked();
    Cfg().setValue(QStringLiteral("OverlaySource"), text);
    Cfg().setValue(QStringLiteral("OverlayEnabled"), on);
    overlay_->SetSource(text);
    overlay_->SetEnabled(on);
    pipeline_->SetOverlayShown(on && !text.isEmpty());
}

void MainWindow::ToggleInteract()
{
    if (interact_ && interact_->isVisible())
    {
        interact_->close();
        return;
    }
    if (!interact_)
    {
        interact_ = std::make_unique<InteractWindow>(overlay_);
        connect(interact_.get(), &InteractWindow::closed, this, [this] { interactBtn_->setText(tr("Interact")); });
    }
    interact_->show();
    interact_->raise();
    interactBtn_->setText(tr("Stop interacting"));
}

void MainWindow::BrowseOverlay()
{
    const QString start = QDir::homePath();
    const QString file = QFileDialog::getOpenFileName(this, tr("Choose the overlay page"), start, tr("Web pages (*.html *.htm);;All files (*)"));
    if (file.isEmpty()) return;
    overlayEdit_->setText(file);
    overlayOn_->setChecked(true);
    OnOverlayChanged();
}

// -------------------------------------------------------------------------------------------------------------------- audio

void MainWindow::RefreshMics()
{
    const QList<pulse::Source> list = pulse::Microphones();
    QStringList names;
    for (const pulse::Source& s : list) names << s.name;
    QStringList old;
    for (const pulse::Source& s : mics_) old << s.name;
    mics_ = list;
    if (names == old && micCombo_->count() > 0) return;

    const QString keep = Cfg().value(QStringLiteral("MicDevice")).toString();
    micCombo_->blockSignals(true);
    micCombo_->clear();
    micCombo_->addItem(tr("System default microphone"));
    int sel = 0;
    for (int i = 0; i < mics_.size(); ++i)
    {
        micCombo_->addItem(mics_[i].description);
        if (mics_[i].name == keep) sel = i + 1;
    }
    micCombo_->setCurrentIndex(sel);
    micCombo_->blockSignals(false);
    audio_->SetMicDevice(sel > 0 ? mics_[sel - 1].name : QString());
}

void MainWindow::LoadAudioSettings()
{
    for (int i = 0; i < 4; ++i)
    {
        const QString base = QStringLiteral("Audio/") + QLatin1String(kAudioNames[i]);
        const int level = qBound(0, Cfg().value(base + QStringLiteral("Level"), 100).toInt(), 100);
        const bool muted = Cfg().value(base + QStringLiteral("Mute"), i == 1).toBool(); // your own microphone is not played back by default
        Gain(i) = level / 100.f;
        Mute(i) = muted;
        slider_[i]->blockSignals(true);
        slider_[i]->setValue(level);
        slider_[i]->blockSignals(false);
        mute_[i]->blockSignals(true);
        mute_[i]->setChecked(muted);
        mute_[i]->blockSignals(false);
        UpdateMuteButton(i);
        if (i >= 2 && !app::overlayRouted) // the overlay's sound cannot be captured
        {
            slider_[i]->setEnabled(false);
            mute_[i]->setEnabled(false);
        }
    }
    AudioMix& m = audio_->mix;
    m.duckOn = Cfg().value(QStringLiteral("Audio/DuckOn"), false).toBool();
    m.duckThr = qBound(1, Cfg().value(QStringLiteral("Audio/DuckThreshold"), 8).toInt(), 80) / 100.f;
    m.duckTo = qBound(0, Cfg().value(QStringLiteral("Audio/DuckTo"), 25).toInt(), 90) / 100.f;
}

void MainWindow::SaveDucking()
{
    AudioMix& m = audio_->mix;
    Cfg().setValue(QStringLiteral("Audio/DuckOn"), m.duckOn.load());
    Cfg().setValue(QStringLiteral("Audio/DuckThreshold"), int(m.duckThr.load() * 100.f + 0.5f));
    Cfg().setValue(QStringLiteral("Audio/DuckTo"), int(m.duckTo.load() * 100.f + 0.5f));
}

void MainWindow::OnAudioChanged(int i)
{
    if (loading_) return;
    Gain(i) = slider_[i]->value() / 100.f;
    Mute(i) = mute_[i]->isChecked();
    UpdateMuteButton(i);
    SaveAudioSetting(i);
}

void MainWindow::SaveAudioSetting(int i)
{
    const QString base = QStringLiteral("Audio/") + QLatin1String(kAudioNames[i]);
    Cfg().setValue(base + QStringLiteral("Level"), slider_[i]->value());
    Cfg().setValue(base + QStringLiteral("Mute"), mute_[i]->isChecked());
}

void MainWindow::UpdateMuteButton(int i)
{
    mute_[i]->setIcon(style()->standardIcon(mute_[i]->isChecked() ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume));
}

// ------------------------------------------------------------------------------------------------------------ status, polling

void MainWindow::Poll()
{
    const pulse::ServerInfo si = pulse::Info();
    if (si.ok)
    {
        audio_->SetMonitorSink(si.defaultSink);
        defaultSource_ = si.defaultSource;
    }
    RefreshMics();
    int level = -1;
    const int sel = micCombo_->currentIndex();
    const QString src = sel > 0 && sel <= mics_.size() ? mics_[sel - 1].name : defaultSource_;
    for (const pulse::Source& s : mics_)
        if (s.name == src) level = s.volumePercent;
    micLevel_->setText(level >= 0 ? tr("System level: %1%").arg(level) : QString());

    users_ = CameraUsers(output_->Path());

    if (haveCamera_ && !capture_.Running() && QDateTime::currentMSecsSinceEpoch() >= retryAt_)
    {
        if (cameraError_.isEmpty()) cameraError_ = capture_.Error();
        retryAt_ = QDateTime::currentMSecsSinceEpoch() + 3000;
        const QString was = cameraError_;
        StartCamera();
        if (cameraError_.isEmpty() && !was.isEmpty()) swlog::Write(QStringLiteral("camera: running again"));
    }
}

void MainWindow::UpdateStatus()
{
    const Pipeline::Stats st = pipeline_->GetStats();
    QStringList lines;
    if (!st.sinkOk)
        lines << QStringLiteral("⚠ ") + (st.sinkError.isEmpty() ? tr("Starting the virtual camera…") : st.sinkError);
    else if (!users_.isEmpty())
        lines << tr("●  Live:") << tr("%1 using “SimpleWebcam” (%2 fps)").arg(users_.join(QStringLiteral(", ")), QString::number(st.outFps, 'f', 0));
    else
        lines << tr("○  Ready:") << tr("No app is using “SimpleWebcam” yet");

    if (!cameraError_.isEmpty()) lines << tr("Camera: ") + cameraError_;
    else if (haveCamera_ && capture_.Running()) lines << tr("Device %1 fps → output %2 × %3").arg(QString::number(st.inFps, 'f', 0)).arg(out_.w).arg(out_.h);
    else lines << tr("No camera: a dark card is sent");
    lines << (overlayOn_->isChecked() ? tr("Overlay: on") : tr("Overlay: off"));
    status_->setText(lines.join(QLatin1Char('\n')));

    if (!app::overlayRouted)
        audioNote_->setText(tr("The overlay sound cannot be captured: the virtual audio devices could not be created (see Settings).\nIn your video app, choose “SimpleWebcam Microphone”."));
    else
        audioNote_->setText(tr("In your video app, choose “SimpleWebcam Microphone”.\nIgnore the entry “Monitor of SimpleWebcam Microphone (internal)”."));
}

// ----------------------------------------------------------------------------------------------------------- tray, autostart

void MainWindow::ShowTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
    tray_ = new QSystemTrayIcon(QIcon(QStringLiteral(":/simplewebcam.png")), this);
    auto* menu = new QMenu(this);
    menu->addAction(tr("Open SimpleWebcam"), this, [this] { Raise(); });
    menu->addAction(tr("About"), this, [this] { ShowAboutDialog(this); });
    menu->addSeparator();
    menu->addAction(tr("Quit"), qApp, &QCoreApplication::quit);
    tray_->setContextMenu(menu);
    tray_->setToolTip(QStringLiteral("SimpleWebcam"));
    connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) Raise();
    });
    tray_->show();
}

void MainWindow::Raise()
{
    showNormal();
    raise();
    activateWindow();
}

void MainWindow::closeEvent(QCloseEvent* e)
{
    if (qGuiApp->isSavingSession())
    {
        e->accept();
        return;
    }
    e->ignore();
    if (tray_ && tray_->isVisible())
    {
        hide();
        if (!trayHintShown_ && !Cfg().value(QStringLiteral("TrayHintShown"), false).toBool())
        {
            tray_->showMessage(QStringLiteral("SimpleWebcam"), tr("SimpleWebcam keeps running here. Use Quit in its window or in this menu to end it."), QSystemTrayIcon::Information, 5000);
            Cfg().setValue(QStringLiteral("TrayHintShown"), true);
            trayHintShown_ = true;
        }
    }
    else
        showMinimized();
}

bool MainWindow::AutostartEnabled() { return QFile::exists(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/autostart/simplewebcam.desktop")); }

void MainWindow::SetAutostart(bool on)
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/autostart/simplewebcam.desktop");
    if (!on)
    {
        QFile::remove(path);
        return;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    f.write(("[Desktop Entry]\nType=Application\nName=SimpleWebcam\nComment=Virtual webcam with an HTML overlay\nExec=\"" + QCoreApplication::applicationFilePath() +
             "\" --tray\nIcon=simplewebcam\nTerminal=false\nX-GNOME-Autostart-enabled=true\n").toUtf8());
}
