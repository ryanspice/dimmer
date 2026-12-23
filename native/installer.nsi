Unicode true
RequestExecutionLevel user
ManifestDPIAware true
SetCompressor /SOLID lzma
!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "x64.nsh"

!define APP "Dimmer Native"
!define RUNKEY "Software\Microsoft\Windows\CurrentVersion\Run"
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\DimmerNative"
!define LOCATION "$LOCALAPPDATA\Programs\DimmerNative"
!define STARTCMD '"$INSTDIR\DimmerNative.exe" --tray'

Var PreviousStartup
Var StartupMode
Name "${APP}"
OutFile "${OUTPUT}"
InstallDir "${LOCATION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "FileDescription" "Dimmer Native Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "Ryan Spice"
!define MUI_ABORTWARNING
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\DimmerNative.exe"
!define MUI_FINISHPAGE_RUN_PARAMETERS "--tray"
!define MUI_FINISHPAGE_RUN_TEXT "Start Dimmer in the system tray"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

!macro RequireClosed
  check:
    FindWindow $0 "Canopy.Dimmer.Native"
    StrCmp $0 0 ready
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Choose Exit Dimmer from the tray menu, then click Retry." /SD IDCANCEL IDRETRY check
    SetErrorLevel 2
    Abort
  ready:
!macroend

Section "Dimmer Native (current user)" Core
  SectionIn RO
  StrCpy $INSTDIR "${LOCATION}"
  !insertmacro RequireClosed
  SetOutPath "$INSTDIR"
  SetOverwrite on
  File "/oname=DimmerNative.exe" "${BINARY}"
  ClearErrors
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateShortcut "$SMPROGRAMS\Dimmer Native.lnk" "$INSTDIR\DimmerNative.exe"
  WriteRegStr HKCU "${ARP}" "DisplayName" "${APP}"
  WriteRegStr HKCU "${ARP}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${ARP}" "Publisher" "Ryan Spice"
  WriteRegStr HKCU "${ARP}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${ARP}" "DisplayIcon" "$INSTDIR\DimmerNative.exe"
  WriteRegStr HKCU "${ARP}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${ARP}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${ARP}" "NoModify" 1
  WriteRegDWORD HKCU "${ARP}" "NoRepair" 1
  IfErrors 0 +3
    SetErrorLevel 1
    Abort "Could not register Dimmer Native."
SectionEnd

Section /o "Start with Windows" Startup
  ClearErrors
  StrCmp $PreviousStartup "" +2
    WriteRegStr HKCU "${RUNKEY}" "DimmerNative" '${STARTCMD}'
  ExecWait '"$INSTDIR\DimmerNative.exe" $StartupMode' $0
  IfErrors +2
  StrCmp $0 0 +3
    SetErrorLevel 1
    Abort "Could not enable startup."
SectionEnd

Section -Finalize
  SectionGetFlags ${Startup} $0
  IntOp $0 $0 & ${SF_SELECTED}
  StrCmp $0 0 0 done
  ExecWait '"$INSTDIR\DimmerNative.exe" --startup-off'
  ReadRegStr $0 HKCU "${RUNKEY}" "DimmerNative"
  StrCmp $0 "" done
  StrCmp $0 $PreviousStartup 0 done
    DeleteRegValue HKCU "${RUNKEY}" "DimmerNative"
  done:
SectionEnd

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_OK "Dimmer Native requires 64-bit Windows." /SD IDOK
    Abort
  ${EndIf}
  SetShellVarContext current
  StrCpy $StartupMode "--startup-on"
  ReadRegStr $0 HKCU "${RUNKEY}" "DimmerNative"
  StrCpy $PreviousStartup $0
  StrCmp $0 "" checkTask
  ; Recognize an earlier portable app without taking over an unrelated Run entry.
  StrLen $1 '\DimmerNative.exe" --tray'
  IntOp $1 0 - $1
  StrCpy $2 $0 "" $1
  StrCmp $2 '\DimmerNative.exe" --tray' upgrade
  MessageBox MB_ICONSTOP|MB_OK "An unrecognized DimmerNative startup command already exists. Review it before installing." /SD IDOK
  SetErrorLevel 3
  Abort
  checkTask:
  ReadEnvStr $1 USERNAME
  nsExec::Exec '"$SYSDIR\schtasks.exe" /Query /TN "DimmerNative-$1"'
  Pop $0
  StrCmp $0 0 0 checkOption
  upgrade:
    ; Keeps startup off if it was turned off in Task Manager or Task Scheduler.
    StrCpy $StartupMode "--startup-upgrade"
    SectionSetFlags ${Startup} ${SF_SELECTED}
  checkOption:
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/STARTUP" $1
  IfErrors done
    StrCpy $StartupMode "--startup-on"
    SectionSetFlags ${Startup} ${SF_SELECTED}
  done:
FunctionEnd

Function un.onInit
  SetShellVarContext current
  StrCmp $INSTDIR "${LOCATION}" +2
    Abort
FunctionEnd

Section "Uninstall"
  !insertmacro RequireClosed
  ExecWait '"$INSTDIR\DimmerNative.exe" --startup-off'
  ClearErrors
  Delete "$INSTDIR\DimmerNative.exe"
  IfErrors 0 +3
    SetErrorLevel 1
    Abort "Close Dimmer and retry."
  ReadRegStr $0 HKCU "${RUNKEY}" "DimmerNative"
  StrCmp $0 '${STARTCMD}' 0 +2
    DeleteRegValue HKCU "${RUNKEY}" "DimmerNative"
  Delete "$SMPROGRAMS\Dimmer Native.lnk"
  DeleteRegKey HKCU "${ARP}"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
SectionEnd
