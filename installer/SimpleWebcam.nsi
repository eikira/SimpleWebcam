; SimpleWebcam installer (NSIS 3, Unicode). Build: makensis -DVERSION=x.y.z -DBIN=<dir with binaries> SimpleWebcam.nsi
Unicode true
ManifestDPIAware true
SetCompressor /SOLID lzma

!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!ifndef BIN
  !define BIN "..\out"
!endif
!define APPNAME "SimpleWebcam"
!define CLSID "{8E3B5A1C-4F2D-4C6B-9A7E-53D1F0B2C9A4}"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\SimpleWebcam"
!define WNDCLASS "SimpleWebcamControlWindow"
!define SERVICE "SimpleWebcamService"
!define ID_QUIT 104 ; must match ID_QUIT in src/app/main.cpp

!include "MUI2.nsh"
!include "x64.nsh"
!include "WinVer.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "WinMessages.nsh"

Name "${APPNAME}"
OutFile "SimpleWebcam-Setup-${VERSION}.exe"
InstallDir "$PROGRAMFILES64\SimpleWebcam"
RequestExecutionLevel admin
BrandingText "${APPNAME} ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APPNAME}"
VIAddVersionKey "FileDescription" "${APPNAME} Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" ""

!define MUI_ICON "../src/app/res/app.ico"
!define MUI_UNICON "../src/app/res/app.ico"
!define MUI_ABORTWARNING
!ifdef NO_VBCABLE
  !define VBNOTE ""
!else
  !define VBNOTE "$\r$\n$\r$\nIt also installs the free VB-CABLE driver (VB-Audio) for the virtual microphone. Windows needs a restart afterwards."
!endif
!define MUI_WELCOMEPAGE_TEXT "This installs SimpleWebcam, a virtual camera called $\"SimpleWebcam$\" that shows your webcam.$\r$\n$\r$\nSimpleWebcam runs in the notification area (tray). Click its icon to choose the camera and resolution.$\r$\n$\r$\nIf SimpleWebcam is running, it will be closed.${VBNOTE}"
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Start SimpleWebcam now"
!define MUI_FINISHPAGE_RUN_FUNCTION StartAppAsUser

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

!macro CloseRunningApp
  ; Stop the camera service first (it removes the virtual camera and releases the DLL).
  nsExec::Exec '"$SYSDIR\net.exe" stop ${SERVICE}'
  Pop $0
  ; Ask the app to quit cleanly, then make sure.
  FindWindow $0 "${WNDCLASS}"
  ${If} $0 <> 0
    SendMessage $0 ${WM_COMMAND} ${ID_QUIT} 0 /TIMEOUT=8000
    Sleep 500
  ${EndIf}
  nsExec::Exec '"$SYSDIR\taskkill.exe" /f /im SimpleWebcam.exe'
  Pop $0
  ; The camera service may have the DLL loaded; stopping it releases the file.
  nsExec::Exec '"$SYSDIR\sc.exe" stop FrameServer'
  Pop $0
  Sleep 1500
!macroend

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "SimpleWebcam needs 64-bit Windows 11."
    Abort
  ${EndIf}
  ${IfNot} ${AtLeastBuild} 22000
    MessageBox MB_ICONSTOP "SimpleWebcam needs Windows 11. Virtual cameras are not available on this Windows version."
    Abort
  ${EndIf}
  SetRegView 64
  ; Windows N / KN editions come without Media Foundation; the app cannot even start there.
  ${DisableX64FSRedirection}
  ${IfNot} ${FileExists} "$SYSDIR\mfplat.dll"
    ${EnableX64FSRedirection}
    MessageBox MB_ICONSTOP "This Windows edition has no Media Foundation, which SimpleWebcam needs.$\r$\n$\r$\nInstall the optional feature $\"Media Feature Pack$\" (Settings, System, Optional features) and run this setup again."
    Abort
  ${EndIf}
  ${EnableX64FSRedirection}
FunctionEnd

Function un.onInit
  SetRegView 64
FunctionEnd

Function StartAppAsUser
  ; The installer runs as administrator; starting through Explorer runs the app as the normal user.
  Exec '"$WINDIR\explorer.exe" "$INSTDIR\SimpleWebcam.exe"'
FunctionEnd

Section "Install"
  ${DisableX64FSRedirection}
  SetShellVarContext all
  DetailPrint "Closing SimpleWebcam if it is running..."
  !insertmacro CloseRunningApp

  SetOutPath "$INSTDIR"
  SetOverwrite on
  File "${BIN}\SimpleWebcam.exe"
  File "${BIN}\SimpleWebcamSource.dll"
  File "${BIN}\SimpleWebcamService.exe"
  File "../third_party/WebView2Loader.dll"
  File "../third_party/THIRD-PARTY-NOTICES.txt"

  ; Log folder: written by the app and by the camera service (LOCAL SERVICE).
  ReadEnvStr $1 "ProgramData"
  CreateDirectory "$1\SimpleWebcam\logs"
  nsExec::Exec '"$SYSDIR\icacls.exe" "$1\SimpleWebcam\logs" /grant *S-1-5-19:(OI)(CI)M *S-1-5-32-545:(OI)(CI)M'
  Pop $0
  ; Output settings of the virtual camera: written by the app, read by the camera service.
  CreateDirectory "$1\SimpleWebcam\config"
  nsExec::Exec '"$SYSDIR\icacls.exe" "$1\SimpleWebcam\config" /grant *S-1-5-19:(OI)(CI)RX *S-1-5-32-545:(OI)(CI)M'
  Pop $0
  ; the output size chosen in the app
  Delete "$1\SimpleWebcam\config\output.cfg.tmp"

  DetailPrint "Registering the virtual camera..."
  nsExec::ExecToLog '"$SYSDIR\regsvr32.exe" /s "$INSTDIR\SimpleWebcamSource.dll"'
  Pop $0
  ${If} $0 != 0
    MessageBox MB_ICONEXCLAMATION "Registering the virtual camera failed (code $0)."
  ${EndIf}
  DetailPrint "Installing the camera service..."
  nsExec::Exec '"$SYSDIR\sc.exe" query ${SERVICE}'
  Pop $0
  ${If} $0 == 0
    nsExec::Exec '"$SYSDIR\sc.exe" config ${SERVICE} binPath= "\"$INSTDIR\SimpleWebcamService.exe\"" start= auto'
  ${Else}
    nsExec::Exec '"$SYSDIR\sc.exe" create ${SERVICE} binPath= "\"$INSTDIR\SimpleWebcamService.exe\"" start= auto DisplayName= "SimpleWebcam Camera Service"'
  ${EndIf}
  Pop $0
  nsExec::Exec '"$SYSDIR\sc.exe" description ${SERVICE} "Keeps the SimpleWebcam virtual camera available to your video apps."'
  Pop $0
  nsExec::Exec '"$SYSDIR\sc.exe" failure ${SERVICE} reset= 86400 actions= restart/5000/restart/5000/restart/30000'
  Pop $0
  nsExec::ExecToLog '"$SYSDIR\sc.exe" start ${SERVICE}'
  Pop $0

  CreateShortcut "$SMPROGRAMS\SimpleWebcam.lnk" "$INSTDIR\SimpleWebcam.exe"

!ifndef NO_VBCABLE
  ; Virtual microphone driver: VB-CABLE (VB-Audio), free donationware version, bundled unmodified and
  ; installed silently as VB-Audio's licensing page allows. Skipped when it is already installed.
  ClearErrors
  ReadRegStr $2 HKLM "SYSTEM\CurrentControlSet\Services\VBAudioVACMME" "ImagePath"
  ${IfNot} ${Errors}
    DetailPrint "VB-CABLE is already installed."
  ${Else}
    DetailPrint "Installing the virtual microphone driver (VB-CABLE)..."
    InitPluginsDir
    SetOutPath "$PLUGINSDIR\vbcable"
    File "../third_party/vbcable46/*.*"
    ExecWait '"$PLUGINSDIR\vbcable\VBCABLE_Setup_x64.exe" -i -h' $0
    DetailPrint "VB-CABLE setup finished (code $0)."
    SetOutPath "$INSTDIR"
    ClearErrors
    ReadRegStr $2 HKLM "SYSTEM\CurrentControlSet\Services\VBAudioVACMME" "ImagePath"
    ${IfNot} ${Errors}
      SetRebootFlag true
    ${Else}
      MessageBox MB_ICONEXCLAMATION "The virtual microphone driver (VB-CABLE) could not be installed. The virtual camera works without it. You can install VB-CABLE yourself from vb-audio.com/Cable."
    ${EndIf}
  ${EndIf}

!endif

  WriteUninstaller "$INSTDIR\Uninstall.exe"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayName" "${APPNAME}"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINSTKEY}" "Publisher" "${APPNAME}"
  WriteRegStr HKLM "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\SimpleWebcam.exe,0"
  WriteRegStr HKLM "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "${UNINSTKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKLM "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKLM "${UNINSTKEY}" "EstimatedSize" "$0"
SectionEnd

Section "Uninstall"
  ${DisableX64FSRedirection}
  SetShellVarContext all
  !insertmacro CloseRunningApp

  ; remove a camera the service may have left behind, then the service itself
  nsExec::Exec '"$INSTDIR\SimpleWebcamService.exe" --remove-camera'
  Pop $0
  nsExec::Exec '"$SYSDIR\sc.exe" delete ${SERVICE}'
  Pop $0
  nsExec::ExecToLog '"$SYSDIR\regsvr32.exe" /u /s "$INSTDIR\SimpleWebcamSource.dll"'
  Pop $0
  ; just in case regsvr32 could not load the DLL
  DeleteRegKey HKLM "Software\Classes\CLSID\${CLSID}"

  Delete /REBOOTOK "$INSTDIR\SimpleWebcamSource.dll"
  Delete "$INSTDIR\SimpleWebcam.exe"
  Delete "$INSTDIR\SimpleWebcamService.exe"
  Delete "$INSTDIR\WebView2Loader.dll"
  Delete "$INSTDIR\THIRD-PARTY-NOTICES.txt"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir /REBOOTOK "$INSTDIR"
  Delete "$SMPROGRAMS\SimpleWebcam.lnk"

  ReadEnvStr $1 "ProgramData"
  RMDir /r "$1\SimpleWebcam\logs"
  Delete "$1\SimpleWebcam\config\output.cfg"
  RMDir "$1\SimpleWebcam\config"
  RMDir "$1\SimpleWebcam"

  ; settings of the user who runs the uninstaller
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "SimpleWebcam"
  DeleteRegKey HKCU "Software\SimpleWebcam"
  RMDir /r "$LOCALAPPDATA\SimpleWebcam"
  DeleteRegKey HKLM "${UNINSTKEY}"
SectionEnd
