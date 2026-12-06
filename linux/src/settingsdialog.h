// Settings window (logging, overlay ducking, requirements check) and the About window.
#pragma once
#include <QDialog>
#include <functional>

class AudioEngine;

// saveDucking is called whenever a ducking value changes (the caller stores it).
void ShowSettingsDialog(QWidget* owner, AudioEngine* audio, std::function<void()> saveDucking);
void ShowAboutDialog(QWidget* owner);
