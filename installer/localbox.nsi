Unicode true
!include "LogicLib.nsh"
!include "x64.nsh"
!include "FileFunc.nsh"

!ifndef PAYLOAD_DIR
!error "Передайте -DPAYLOAD_DIR=папка_файлов через tools/build-installers.py"
!endif
!ifndef OUTPUT_FILE
!define OUTPUT_FILE "setup.exe"
!endif
Name "LocalBox"
Caption "LocalBox"
OutFile "${OUTPUT_FILE}"
RequestExecutionLevel user
SilentInstall silent
WindowIcon off
SetCompressor /SOLID lzma
Var SetupArgs
Var LatestSwitch

; NSIS only unpacks the bundle. The single-window UI works before Python is installed.
Section "LocalBox"
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "LocalBox requires 64-bit Windows 10/11.$\r$\nНужна 64-битная Windows 10/11."
    SetErrorLevel 1
    Quit
  ${EndIf}
  InitPluginsDir
  SetOutPath "$PLUGINSDIR\payload"
  File /r "${PAYLOAD_DIR}\*.*"
  !ifdef BUNDLED_SETUP
    StrCpy $LatestSwitch ""
  !else
    StrCpy $LatestSwitch " -Latest"
  !endif
  ${GetParameters} $SetupArgs
  ClearErrors
  ${GetOptions} "$SetupArgs" "/local" $0
  ${IfNot} ${Errors}
    StrCpy $LatestSwitch ""
  ${EndIf}
  ExecWait '"$WINDIR\Sysnative\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -STA -WindowStyle Hidden -ExecutionPolicy Bypass -File "$PLUGINSDIR\payload\installer\windows-ui.ps1" -Source "$PLUGINSDIR\payload"$LatestSwitch' $0
  SetErrorLevel $0
SectionEnd
