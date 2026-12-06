#pragma once
#include <windows.h>

class AudioEngine;

// Modal window with the logging options, the overlay ducking and the requirements check.
// saveAudio is called whenever a ducking value changes (the caller stores it).
void ShowSettingsDialog(HWND owner, HINSTANCE inst, bool cableFound, UINT dpi, AudioEngine* audio, void (*saveAudio)());

// Small "About" window: version, the VB-Audio credit with its link, log folder and the MIT notice.
void ShowAboutDialog(HWND owner, HINSTANCE inst, UINT dpi);
