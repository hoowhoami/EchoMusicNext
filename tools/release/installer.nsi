Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"
!include "WordFunc.nsh"
!include "nsDialogs.nsh"
!addplugindir /x86-unicode "${NSIS_PLUGINS}"
!ifndef APP_ID
  !define APP_ID "io.github.hoowhoami.echomusicnext"
!endif
Name "EchoMusicNext"
OutFile "${OUTPUT}"
InstallDir "$LOCALAPPDATA\Programs\EchoMusicNext"
RequestExecutionLevel user
SetCompressor /SOLID lzma
!define MUI_ABORTWARNING
!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_PAGE_CUSTOMFUNCTION_PRE SkipElevationPages
!insertmacro MUI_PAGE_WELCOME
!define MUI_PAGE_CUSTOMFUNCTION_PRE SkipElevationPages
!insertmacro MUI_PAGE_LICENSE "${LICENSE}"
Page custom InstallModePage InstallModeLeave
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE CheckInstallDirectory
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_FUNCTION LaunchAsUser
!define MUI_FINISHPAGE_RUN_NOTCHECKED
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "SimpChinese"
!insertmacro MUI_LANGUAGE "English"
!include "installer-mode.nsh"
Section "EchoMusicNext" Main
  Call CheckInstallDirectory
  SetRegView 32
  ReadRegDWORD $0 HKLM "Software\Microsoft\VisualStudio\14.0\VC\Runtimes\${ARCH}" "Installed"
  ReadRegStr $1 HKLM "Software\Microsoft\VisualStudio\14.0\VC\Runtimes\${ARCH}" "Version"
  StrCpy $2 $1 1
  ${If} $2 == "v"
    StrCpy $1 $1 "" 1
  ${EndIf}
  ${VersionCompare} $1 "${REDIST_VERSION}" $2
  ${If} $0 != 1
  ${OrIf} $2 == 2
    InitPluginsDir
    SetOutPath "$PLUGINSDIR"
    File /oname=vc_redist.exe "${REDIST}"
    ClearErrors
    Push "$PLUGINSDIR\vc_redist.exe"
    Push "runas"
    Push "/install /quiet /norestart"
    StdUtils::ExecShellWaitEx /NOUNLOAD
    Pop $0
    Pop $1
    ${If} $0 == "ok"
      Push $1
      StdUtils::WaitForProcEx /NOUNLOAD
      Pop $0
    ${ElseIf} $0 == "error"
      StrCpy $0 $1
    ${Else}
      StrCpy $0 -1
    ${EndIf}
    ${If} ${Errors}
      StrCpy $0 -1
    ${EndIf}
    ${If} $0 == 3010
      SetRebootFlag true
    ${ElseIf} $0 != 0
    ${AndIf} $0 != 1638
      MessageBox MB_ICONSTOP "Microsoft Visual C++ 运行库安装未完成（$0），请重试。" /SD IDOK
      SetErrorLevel 1
      Abort
    ${EndIf}
  ${EndIf}
  SetOutPath "$INSTDIR"
  File /r "${STAGE}\*"
  ClearErrors
  WriteINIStr "$INSTDIR\install-scope.ini" "Install" "Scope" "$InstallScope"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  ${If} ${Errors}
    SetErrorLevel 5
    Abort
  ${EndIf}
  WriteRegStr SHCTX "Software\EchoMusicNext" "InstallLocation" "$INSTDIR"
  WriteRegStr SHCTX "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoMusicNext" "DisplayName" "EchoMusicNext"
  WriteRegStr SHCTX "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoMusicNext" "DisplayVersion" "${VERSION}"
  WriteRegStr SHCTX "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoMusicNext" "Publisher" "hoowhoami"
  WriteRegStr SHCTX "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoMusicNext" "InstallLocation" "$INSTDIR"
  WriteRegStr SHCTX "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoMusicNext" "UninstallString" '$\"$INSTDIR\Uninstall.exe$\"'
  WriteRegStr SHCTX "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoMusicNext" "DisplayIcon" "$INSTDIR\bin\EchoMusicNext.exe"
  WriteRegStr SHCTX "Software\Classes\echomusicnext" "" "URL:EchoMusicNext"
  WriteRegStr SHCTX "Software\Classes\echomusicnext" "URL Protocol" ""
  WriteRegStr SHCTX "Software\Classes\echomusicnext\shell\open\command" "" '$\"$INSTDIR\bin\EchoMusicNext.exe$\" --open-url $\"%1$\"'
  WriteRegStr SHCTX "Software\Classes\.echomod" "" "io.github.hoowhoami.echomusicnext.echomod"
  WriteRegStr SHCTX "Software\Classes\io.github.hoowhoami.echomusicnext.echomod" "" "EchoMusicNext Plugin"
  WriteRegStr SHCTX "Software\Classes\io.github.hoowhoami.echomusicnext.echomod\shell\open\command" "" '$\"$INSTDIR\bin\EchoMusicNext.exe$\" $\"%1$\"'
  CreateDirectory "$SMPROGRAMS\EchoMusicNext"
  CreateShortcut "$SMPROGRAMS\EchoMusicNext\EchoMusicNext.lnk" "$INSTDIR\bin\EchoMusicNext.exe"
  WinShell::SetLnkAUMI "$SMPROGRAMS\EchoMusicNext\EchoMusicNext.lnk" "${APP_ID}"
  CreateShortcut "$DESKTOP\EchoMusicNext.lnk" "$INSTDIR\bin\EchoMusicNext.exe"
  WinShell::SetLnkAUMI "$DESKTOP\EchoMusicNext.lnk" "${APP_ID}"
  ${If} ${Errors}
    SetErrorLevel 5
    Abort
  ${EndIf}
  ${If} $InstallScope == "all"
    Call RetireLegacyUserRegistration
  ${EndIf}
  SetErrorLevel 0
SectionEnd
Section "Uninstall"
  ReadRegStr $0 SHCTX "Software\EchoMusicNext" "InstallLocation"
  ${If} $0 == $INSTDIR
    Delete "$DESKTOP\EchoMusicNext.lnk"
    RMDir /r "$SMPROGRAMS\EchoMusicNext"
    DeleteRegKey SHCTX "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoMusicNext"
    DeleteRegKey SHCTX "Software\EchoMusicNext"
    DeleteRegKey SHCTX "Software\Classes\echomusicnext"
    DeleteRegKey SHCTX "Software\Classes\io.github.hoowhoami.echomusicnext.echomod"
    ReadRegStr $0 SHCTX "Software\Classes\.echomod" ""
    ${If} $0 == "io.github.hoowhoami.echomusicnext.echomod"
      DeleteRegKey SHCTX "Software\Classes\.echomod"
    ${EndIf}
  ${EndIf}
  !include "${UNINSTALL_FILES}"
  Delete "$INSTDIR\install-scope.ini"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  SetErrorLevel 0
SectionEnd
