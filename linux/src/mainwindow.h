// The control window: camera and output choice, overlay, virtual microphone levels, status.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QFileSystemWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QToolButton>
#include <QWidget>
#include <memory>

#include "audio.h"
#include "overlay.h"
#include "pipeline.h"
#include "pulsectl.h"
#include "v4l2cam.h"
#include "v4l2out.h"

class MainWindow : public QWidget
{
    Q_OBJECT
public:
    MainWindow(Overlay* overlay, AudioEngine* audio, Pipeline* pipeline, LoopbackOutput* output);
    ~MainWindow() override;

    void ShowTray(); // the tray icon (when the desktop has a tray)
    void Raise();

protected:
    void closeEvent(QCloseEvent* e) override;

private:
    struct OutMode
    {
        int w, h, fps;
        bool operator==(const OutMode& o) const { return w == o.w && h == o.h && fps == o.fps; }
    };

    void BuildUi();
    void RefreshCameras();
    void SelectCamera(const CamInfo& c);
    void RefreshMics();
    void OnCameraChosen();
    void OnModeChosen();
    void FillOutputs();
    void StartCamera();
    void StopCamera();
    void ApplyOutput();
    void OnLinkToggled(bool linked);
    void OnOutputChosen();
    void OnOverlayChanged();
    void ToggleInteract();
    void BrowseOverlay();
    void LoadAudioSettings();
    void SaveDucking();
    void SaveAudioSetting(int i);
    void OnAudioChanged(int i);
    void UpdateMuteButton(int i);
    void UpdateStatus();
    void Poll();
    void SetAutostart(bool on);
    static bool AutostartEnabled();
    std::atomic<float>& Gain(int i);
    std::atomic<bool>& Mute(int i);

    Overlay* overlay_;
    AudioEngine* audio_;
    Pipeline* pipeline_;
    LoopbackOutput* output_;
    CameraCapture capture_;
    std::unique_ptr<InteractWindow> interact_;

    QList<CamInfo> cameras_;
    QList<CamMode> modes_;
    QList<OutMode> outModes_;
    CamInfo camera_;
    bool haveCamera_ = false;
    QString cameraError_;
    qint64 retryAt_ = 0;
    bool linked_ = true;
    OutMode out_{ 1280, 720, 30 };
    QList<pulse::Source> mics_;
    QString defaultSource_;
    QStringList users_; // programs that have the virtual camera open

    QComboBox *camCombo_, *modeCombo_, *outCombo_, *micCombo_;
    QToolButton* link_;
    QLabel *outLabel_, *micLevel_, *audioNote_, *status_;
    QLineEdit* overlayEdit_;
    QCheckBox *overlayOn_, *autostart_;
    QPushButton* interactBtn_;
    QToolButton* mute_[4];
    QSlider* slider_[4];

    QTimer pollTimer_, devTimer_, statusTimer_;
    QFileSystemWatcher devWatch_;
    QSystemTrayIcon* tray_ = nullptr;
    bool trayHintShown_ = false;
    bool loading_ = true; // no saving while the controls are being filled
};
