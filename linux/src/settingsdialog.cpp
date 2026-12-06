#include "settingsdialog.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QtWebEngineCore/qtwebenginecoreversion.h>

#include "audio.h"
#include "log.h"
#include "pulsectl.h"
#include "util.h"
#include "v4l2cam.h"
#include "v4l2out.h"

namespace
{
struct Req
{
    QString name;
    bool ok = true;
    QString result;
    QString fix; // what to do, with the command to copy; empty when fine
};

QList<Req> RunChecks()
{
    QList<Req> r;

    const pulse::ServerInfo si = pulse::Info();
    Req audio{ QStringLiteral("Sound server (PulseAudio or PipeWire)"), si.ok, si.ok ? si.serverName : QStringLiteral("not reachable"), QString() };
    if (!si.ok) audio.fix = QStringLiteral("Install pulseaudio-utils and make sure PipeWire-Pulse or PulseAudio runs:\nsudo apt install pulseaudio-utils pipewire-pulse");
    r << audio;

    const QString problem = LoopbackOutput::Problem();
    Req cam{ QStringLiteral("Virtual camera (v4l2loopback)"), problem.isEmpty(), problem.isEmpty() ? LoopbackOutput::FindDevice() : QStringLiteral("not available"), QString() };
    if (!problem.isEmpty())
        cam.fix = problem + QStringLiteral("\nInstall and load it once:\nsudo apt install v4l2loopback-dkms\nsudo modprobe v4l2loopback devices=1 video_nr=42 card_label=SimpleWebcam exclusive_caps=1\n"
                                           "(The SimpleWebcam package does this for you. With Secure Boot, Ubuntu asks for a one-time key enrollment at the install.)");
    r << cam;

    const int cams = ListCameras().size();
    r << Req{ QStringLiteral("Webcam"), cams > 0, cams > 0 ? QStringLiteral("%1 found").arg(cams) : QStringLiteral("none found"),
              cams > 0 ? QString() : QStringLiteral("Connect a webcam. If it is connected, check that you are in the \"video\" group:\nsudo usermod -aG video $USER   (then log in again)") };

    const bool devices = si.ok && pulse::VirtualDevicesPresent();
    r << Req{ QStringLiteral("Virtual microphone"), devices, devices ? QStringLiteral("SimpleWebcam Microphone") : QStringLiteral("not created"),
              devices ? QString() : QStringLiteral("Restart SimpleWebcam. If it stays missing, the sound server did not accept the devices (see the log).") };

    r << Req{ QStringLiteral("Overlay engine (QtWebEngine)"), true, QStringLiteral("Qt %1").arg(QString::fromLatin1(qVersion())), QString() };

    r << Req{ QStringLiteral("Overlay isolation (browser sandbox)"), !app::sandboxOff, app::sandboxOff ? QStringLiteral("off") : QStringLiteral("on"),
              app::sandboxOff ? QStringLiteral("The sandbox is off because this Ubuntu blocks it for programs without an AppArmor profile. The SimpleWebcam package installs one;\n"
                                               "from a source build, copy linux/packaging/apparmor-simplewebcam to /etc/apparmor.d/simplewebcam and run: sudo apparmor_parser -r /etc/apparmor.d/simplewebcam")
                              : QString() };
    return r;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------- settings

namespace
{
class SettingsDialog : public QDialog
{
public:
    SettingsDialog(QWidget* owner, AudioEngine* audio, std::function<void()> saveDucking) : QDialog(owner), audio_(audio), save_(std::move(saveDucking))
    {
        setWindowTitle(QStringLiteral("SimpleWebcam Settings"));
        auto* root = new QVBoxLayout(this);
        root->setSpacing(8);

        // --- logging
        root->addWidget(Bold(QStringLiteral("Logging")));
        const swlog::Settings ls = swlog::Load();
        logOn_ = new QCheckBox(QStringLiteral("Write log files (they help to find problems and stay on this computer)"));
        logOn_->setChecked(ls.enabled);
        root->addWidget(logOn_);
        auto* keepRow = new QHBoxLayout;
        keepRow->addWidget(new QLabel(QStringLiteral("Delete log files older than")));
        keep_ = new QSpinBox;
        keep_->setRange(1, 365);
        keep_->setValue(ls.keepDays);
        keepRow->addWidget(keep_);
        keepRow->addWidget(new QLabel(QStringLiteral("days")));
        keepRow->addStretch();
        root->addLayout(keepRow);
        auto* logBtns = new QHBoxLayout;
        auto* open = new QPushButton(QStringLiteral("Open log folder"));
        auto* del = new QPushButton(QStringLiteral("Delete logs now"));
        logMsg_ = new QLabel;
        logBtns->addWidget(open);
        logBtns->addWidget(del);
        logBtns->addWidget(logMsg_, 1);
        root->addLayout(logBtns);
        connect(logOn_, &QCheckBox::toggled, this, [this] { SaveLogging(); });
        connect(keep_, qOverload<int>(&QSpinBox::valueChanged), this, [this] { SaveLogging(); });
        connect(open, &QPushButton::clicked, this, [] { OpenExternal(swlog::Dir()); });
        connect(del, &QPushButton::clicked, this, [this] {
            const int n = swlog::Cleanup(0);
            logMsg_->setText(n == 1 ? QStringLiteral("Deleted 1 log file.") : QStringLiteral("Deleted %1 log files.").arg(n));
        });

        // --- overlay ducking
        root->addSpacing(6);
        root->addWidget(Bold(QStringLiteral("Overlay sound")));
        duckOn_ = new QCheckBox(QStringLiteral("Lower the overlay sound while I speak (in the virtual microphone)"));
        duckOn_->setChecked(audio_->mix.duckOn);
        root->addWidget(duckOn_);
        auto* grid = new QGridLayout;
        grid->addWidget(new QLabel(QStringLiteral("When my microphone is louder than")), 0, 0);
        thr_ = MakeSlider(1, 80, int(audio_->mix.duckThr * 100.f + 0.5f));
        thrVal_ = new QLabel;
        grid->addWidget(thr_, 0, 1);
        grid->addWidget(thrVal_, 0, 2);
        grid->addWidget(new QLabel(QStringLiteral("Lower the overlay to")), 1, 0);
        low_ = MakeSlider(0, 90, int(audio_->mix.duckTo * 100.f + 0.5f));
        lowVal_ = new QLabel;
        grid->addWidget(low_, 1, 1);
        grid->addWidget(lowVal_, 1, 2);
        grid->setColumnStretch(1, 1);
        root->addLayout(grid);
        live_ = new QLabel;
        live_->setEnabled(false);
        root->addWidget(live_);
        connect(duckOn_, &QCheckBox::toggled, this, [this] { ApplyDucking(); });
        connect(thr_, &QSlider::valueChanged, this, [this] { ApplyDucking(); });
        connect(low_, &QSlider::valueChanged, this, [this] { ApplyDucking(); });
        UpdateDuckUi();
        liveTimer_.setInterval(100);
        connect(&liveTimer_, &QTimer::timeout, this, [this] { UpdateLive(); });
        liveTimer_.start();

        // --- requirements
        root->addSpacing(6);
        auto* head = new QHBoxLayout;
        head->addWidget(Bold(QStringLiteral("Requirements")));
        head->addStretch();
        auto* again = new QPushButton(QStringLiteral("Check again"));
        head->addWidget(again);
        root->addLayout(head);
        reqGrid_ = new QGridLayout;
        reqGrid_->setColumnStretch(1, 1);
        root->addLayout(reqGrid_);
        connect(again, &QPushButton::clicked, this, [this] { FillRequirements(); });
        FillRequirements();

        // --- footer
        auto* foot = new QHBoxLayout;
        auto* mit = new QLabel(QStringLiteral("Open source, MIT License"));
        mit->setEnabled(false); // faded
        foot->addWidget(mit);
        foot->addStretch();
        auto* close = new QPushButton(QStringLiteral("Close"));
        close->setDefault(true);
        foot->addWidget(close);
        root->addLayout(foot);
        connect(close, &QPushButton::clicked, this, &QDialog::accept);
        setMinimumWidth(560);
    }

private:
    static QLabel* Bold(const QString& t)
    {
        auto* l = new QLabel(t);
        QFont f = l->font();
        f.setBold(true);
        l->setFont(f);
        return l;
    }
    QSlider* MakeSlider(int lo, int hi, int v)
    {
        auto* s = new QSlider(Qt::Horizontal);
        s->setRange(lo, hi);
        s->setValue(v);
        return s;
    }
    void SaveLogging() { swlog::Save({ logOn_->isChecked(), keep_->value() }); }
    void UpdateDuckUi()
    {
        thrVal_->setText(QStringLiteral("%1%").arg(thr_->value()));
        lowVal_->setText(QStringLiteral("%1%").arg(low_->value()));
        thr_->setEnabled(duckOn_->isChecked());
        low_->setEnabled(duckOn_->isChecked());
    }
    void ApplyDucking()
    {
        UpdateDuckUi();
        audio_->mix.duckOn = duckOn_->isChecked();
        audio_->mix.duckThr = thr_->value() / 100.f;
        audio_->mix.duckTo = low_->value() / 100.f;
        if (save_) save_();
    }
    void UpdateLive() // helps to find a threshold
    {
        const AudioEngine::Status st = audio_->GetStatus();
        live_->setText(QStringLiteral("Microphone now: %1%  ·  overlay %2").arg(int(st.micPeak * 100.f + 0.5f)).arg(st.overlayLowered ? QStringLiteral("lowered") : QStringLiteral("normal")));
    }
    void FillRequirements()
    {
        while (QLayoutItem* it = reqGrid_->takeAt(0))
        {
            delete it->widget();
            delete it;
        }
        int row = 0;
        for (const Req& r : RunChecks())
        {
            auto* result = new QLabel(r.result);
            result->setStyleSheet(r.ok ? QStringLiteral("color: #107c10") : QStringLiteral("color: #c42b1c"));
            reqGrid_->addWidget(new QLabel(r.name), row, 0);
            reqGrid_->addWidget(result, row, 1);
            ++row;
            if (!r.fix.isEmpty())
            {
                auto* fix = new QLabel(r.fix);
                fix->setWordWrap(true);
                fix->setTextInteractionFlags(Qt::TextSelectableByMouse);
                fix->setStyleSheet(QStringLiteral("color: palette(mid); padding-left: 12px"));
                reqGrid_->addWidget(fix, row, 0, 1, 2);
                ++row;
            }
        }
    }

    AudioEngine* audio_;
    std::function<void()> save_;
    QCheckBox *logOn_, *duckOn_;
    QSpinBox* keep_;
    QLabel *logMsg_, *thrVal_, *lowVal_, *live_;
    QSlider *thr_, *low_;
    QGridLayout* reqGrid_;
    QTimer liveTimer_;
};
} // namespace

void ShowSettingsDialog(QWidget* owner, AudioEngine* audio, std::function<void()> saveDucking)
{
    SettingsDialog d(owner, audio, std::move(saveDucking));
    d.exec();
}

// -------------------------------------------------------------------------------------------------------------------- about

void ShowAboutDialog(QWidget* owner)
{
    QDialog d(owner);
    d.setWindowTitle(QStringLiteral("About SimpleWebcam"));
    auto* root = new QVBoxLayout(&d);
    auto* top = new QHBoxLayout;
    auto* icon = new QLabel;
    icon->setPixmap(QIcon(QStringLiteral(":/simplewebcam.png")).pixmap(48, 48));
    icon->setAlignment(Qt::AlignTop);
    top->addWidget(icon);
    auto* text = new QVBoxLayout;
    auto* head = new QLabel(QStringLiteral("SimpleWebcam %1").arg(QStringLiteral(SW_VERSION_STR)));
    QFont f = head->font();
    f.setBold(true);
    head->setFont(f);
    text->addWidget(head);
    text->addWidget(new QLabel(QStringLiteral("Virtual webcam with an HTML overlay, and a virtual microphone.")));
    auto* links = new QLabel(QStringLiteral("Built on Qt, v4l2loopback, PulseAudio and PipeWire."));
    text->addWidget(links);
    text->addWidget(new QLabel(QStringLiteral("Logs: ") + swlog::Dir()));
    top->addLayout(text, 1);
    root->addLayout(top);
    auto* foot = new QHBoxLayout;
    auto* mit = new QLabel(QStringLiteral("Open source, MIT License"));
    mit->setEnabled(false); // faded, left of OK
    foot->addWidget(mit);
    foot->addStretch();
    auto* ok = new QPushButton(QStringLiteral("OK"));
    ok->setDefault(true);
    foot->addWidget(ok);
    root->addLayout(foot);
    QObject::connect(ok, &QPushButton::clicked, &d, &QDialog::accept);
    d.exec();
}
