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
Var PowerShellPath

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
  StrCpy $PowerShellPath "$WINDIR\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
  IfFileExists "$PowerShellPath" launch_ui
  StrCpy $PowerShellPath "$WINDIR\System32\WindowsPowerShell\v1.0\powershell.exe"
  IfFileExists "$PowerShellPath" launch_ui
  MessageBox MB_ICONSTOP "Windows PowerShell was not found.$\r$\nНе найден Windows PowerShell, необходимый для открытия установщика."
  SetErrorLevel 1
  Quit
launch_ui:
  ClearErrors
  ExecWait '"$PowerShellPath" -NoLogo -NoProfile -NonInteractive -STA -WindowStyle Hidden -ExecutionPolicy Bypass -File "$PLUGINSDIR\payload\installer\windows-start-setup.ps1" -Source "$PLUGINSDIR\payload"$LatestSwitch' $0
  ${If} ${Errors}
    MessageBox MB_ICONSTOP "Could not start the LocalBox setup window.$\r$\nНе удалось запустить окно установщика LocalBox.$\r$\n$PowerShellPath"
    SetErrorLevel 1
    Quit
  ${EndIf}
  ${If} $0 == 2
    MessageBox MB_ICONSTOP "LocalBox setup could not open.$\r$\nУстановщик LocalBox не смог открыть окно.$\r$\nЖурнал / Log: $TEMP\LocalBox-setup-*.log"
  ${EndIf}
  SetErrorLevel $0
SectionEnd
