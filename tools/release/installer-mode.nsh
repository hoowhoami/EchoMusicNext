; Installation scope is independent from the player's asInvoker manifest.
; StdUtils provides the same run-as-user broker used by EchoMusic's installer.
Var InstallScope
Var ScopeForced
Var DirectorySpecified
Var ExistingUserDirectory
Var ExistingMachineDirectory
Var SetupParameters
Var ModeCurrent
Var ModeAll
Var IsAdmin
Var ResumeElevation

LangString ScopeTitle ${LANG_SIMPCHINESE} "选择安装范围"
LangString ScopeTitle ${LANG_ENGLISH} "Choose installation scope"
LangString ScopeDescription ${LANG_SIMPCHINESE} "选择哪些用户可以使用 EchoMusicNext。"
LangString ScopeDescription ${LANG_ENGLISH} "Choose who can use EchoMusicNext."
LangString ScopeCurrent ${LANG_SIMPCHINESE} "仅为我安装（无需管理员权限）"
LangString ScopeCurrent ${LANG_ENGLISH} "Install just for me (no administrator permission required)"
LangString ScopeAll ${LANG_SIMPCHINESE} "为所有用户安装（需要管理员权限）"
LangString ScopeAll ${LANG_ENGLISH} "Install for all users (administrator permission required)"
LangString ScopeHint ${LANG_SIMPCHINESE} "安装到 Program Files 等受保护目录时，请选择为所有用户安装。"
LangString ScopeHint ${LANG_ENGLISH} "Choose all users to install into protected folders such as Program Files."
LangString ScopeWrite ${LANG_SIMPCHINESE} "无法写入此目录：$\r$\n$INSTDIR$\r$\n$\r$\n是否切换为所有用户安装并申请管理员权限？"
LangString ScopeWrite ${LANG_ENGLISH} "Cannot write to:$\r$\n$INSTDIR$\r$\n$\r$\nSwitch to all-users installation and request administrator permission?"
LangString ScopeFailed ${LANG_SIMPCHINESE} "无法写入安装目录，请检查权限或选择其他目录：$\r$\n$INSTDIR"
LangString ScopeFailed ${LANG_ENGLISH} "Cannot write to the installation folder. Check permissions or choose another folder:$\r$\n$INSTDIR"
LangString ScopeElevation ${LANG_SIMPCHINESE} "管理员授权未完成。可以重试，或选择仅为我安装。"
LangString ScopeElevation ${LANG_ENGLISH} "Administrator authorization did not complete. Retry or choose installation just for you."
LangString ScopeLaunch ${LANG_SIMPCHINESE} "无法以普通用户权限启动，请从开始菜单打开 EchoMusicNext。"
LangString ScopeLaunch ${LANG_ENGLISH} "Could not start as a regular user. Open EchoMusicNext from the Start menu."

Function ApplyInstallScope
  ${If} $InstallScope == "all"
    SetShellVarContext all
    ${If} $DirectorySpecified != 1
      ${If} $ExistingMachineDirectory != ""
        StrCpy $INSTDIR $ExistingMachineDirectory
      ${Else}
        StrCpy $INSTDIR "$PROGRAMFILES64\EchoMusicNext"
      ${EndIf}
    ${EndIf}
  ${Else}
    SetShellVarContext current
    ${If} $DirectorySpecified != 1
      ${If} $ExistingUserDirectory != ""
        StrCpy $INSTDIR $ExistingUserDirectory
      ${Else}
        StrCpy $INSTDIR "$LOCALAPPDATA\Programs\EchoMusicNext"
      ${EndIf}
    ${EndIf}
  ${EndIf}
FunctionEnd

; Called in the original user's process after a successful elevated install.
; Retire only a legacy per-user registration pointing to this exact directory.
Function RetireLegacyUserRegistration
  ReadRegStr $0 HKLM "Software\EchoMusicNext" "InstallLocation"
  ReadRegStr $1 HKCU "Software\EchoMusicNext" "InstallLocation"
  ${If} $0 == $INSTDIR
  ${AndIf} $1 == $INSTDIR
    SetShellVarContext current
    Delete "$DESKTOP\EchoMusicNext.lnk"
    RMDir /r "$SMPROGRAMS\EchoMusicNext"
    DeleteRegKey HKCU "Software\EchoMusicNext"
    DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\EchoMusicNext"
    DeleteRegKey HKCU "Software\Classes\echomusicnext"
    DeleteRegKey HKCU "Software\Classes\io.github.hoowhoami.echomusicnext.echomod"
    ReadRegStr $0 HKCU "Software\Classes\.echomod" ""
    ${If} $0 == "io.github.hoowhoami.echomusicnext.echomod"
      DeleteRegKey HKCU "Software\Classes\.echomod"
    ${EndIf}
    SetShellVarContext all
  ${EndIf}
FunctionEnd

Function ElevateInstall
  ${If} $IsAdmin == 1
    Return
  ${EndIf}
  StrCpy $0 "/allusers /elevated"
  ${If} $ResumeElevation == 1
    StrCpy $0 "$0 /resume"
  ${EndIf}
  IfSilent 0 +2
    StrCpy $0 "$0 /S"
  ; NSIS /D must be last and unquoted, including directory names with spaces.
  StrCpy $0 "$0 /D=$INSTDIR"
  ShowWindow $HWNDPARENT ${SW_HIDE}
  Push "$EXEPATH"
  Push "runas"
  Push "$0"
  StdUtils::ExecShellWaitEx /NOUNLOAD
  Pop $0
  Pop $1
  ${If} $0 == "ok"
    Push $1
    StdUtils::WaitForProcEx /NOUNLOAD
    Pop $2
    ${If} $2 == "error"
      StrCpy $2 1
    ${EndIf}
    ${If} $2 == 0
      Call RetireLegacyUserRegistration
    ${EndIf}
    SetErrorLevel $2
    Quit
  ${EndIf}
  ${If} $0 != "error"
    StrCpy $1 1
  ${EndIf}
  ShowWindow $HWNDPARENT ${SW_SHOW}
  MessageBox MB_OK|MB_ICONEXCLAMATION "$(ScopeElevation) ($1)" /SD IDOK
  SetErrorLevel $1
  IfSilent 0 +2
    Quit
  Abort
FunctionEnd

Function .onInit
  SetErrorLevel 1602
  SetRegView 32
  System::Call 'shell32::IsUserAnAdmin()i.r0'
  StrCpy $IsAdmin $0
  StrCpy $InstallScope "current"
  StrCpy $ScopeForced 0
  StrCpy $DirectorySpecified 0
  StrCpy $ResumeElevation 0
  ReadRegStr $ExistingUserDirectory HKCU "Software\EchoMusicNext" "InstallLocation"
  ReadRegStr $ExistingMachineDirectory HKLM "Software\EchoMusicNext" "InstallLocation"
  Push 0
  StdUtils::GetAllParameters /NOUNLOAD
  Pop $SetupParameters
  ClearErrors
  ${GetOptions} $SetupParameters "/D=" $0
  ${IfNot} ${Errors}
    StrCpy $DirectorySpecified 1
    ReadINIStr $0 "$INSTDIR\install-scope.ini" "Install" "Scope"
    ${If} $0 == "all"
    ${OrIf} $ExistingMachineDirectory == $INSTDIR
      StrCpy $InstallScope "all"
      StrCpy $ScopeForced 1
    ${ElseIf} $0 == "current"
    ${OrIf} $ExistingUserDirectory == $INSTDIR
      StrCpy $ScopeForced 1
    ${EndIf}
  ${ElseIf} $ExistingUserDirectory == ""
  ${AndIf} $ExistingMachineDirectory != ""
    StrCpy $InstallScope "all"
  ${EndIf}
  ClearErrors
  ${GetOptions} $SetupParameters "/allusers" $0
  ${IfNot} ${Errors}
    StrCpy $InstallScope "all"
    StrCpy $ScopeForced 1
  ${EndIf}
  ClearErrors
  ${GetOptions} $SetupParameters "/currentuser" $0
  ${IfNot} ${Errors}
    ${If} $ScopeForced == 1
    ${AndIf} $InstallScope == "all"
      SetErrorLevel 87
      Abort
    ${EndIf}
    StrCpy $InstallScope "current"
    StrCpy $ScopeForced 1
  ${EndIf}
  ClearErrors
  ${GetOptions} $SetupParameters "/elevated" $0
  ${IfNot} ${Errors}
  ${AndIf} $IsAdmin != 1
    SetErrorLevel 740
    Abort
  ${EndIf}
  ClearErrors
  ${GetOptions} $SetupParameters "/resume" $0
  ${IfNot} ${Errors}
    StrCpy $ResumeElevation 1
  ${EndIf}
  Call ApplyInstallScope
  ${If} $InstallScope == "all"
    Call ElevateInstall
  ${EndIf}
FunctionEnd

Function SkipElevationPages
  ${If} $ResumeElevation == 1
    Abort
  ${EndIf}
FunctionEnd

Function InstallModePage
  ${If} $ScopeForced == 1
    Abort
  ${EndIf}
  !insertmacro MUI_HEADER_TEXT "$(ScopeTitle)" "$(ScopeDescription)"
  nsDialogs::Create 1018
  Pop $0
  ${If} $0 == "error"
    Abort
  ${EndIf}
  ${NSD_CreateRadioButton} 0 12u 100% 24u "$(ScopeCurrent)"
  Pop $ModeCurrent
  ${NSD_CreateRadioButton} 0 44u 100% 24u "$(ScopeAll)"
  Pop $ModeAll
  ${NSD_CreateLabel} 0 90u 100% 40u "$(ScopeHint)"
  Pop $0
  ${If} $InstallScope == "all"
    ${NSD_Check} $ModeAll
  ${Else}
    ${NSD_Check} $ModeCurrent
  ${EndIf}
  nsDialogs::Show
FunctionEnd

Function InstallModeLeave
  StrCpy $ResumeElevation 1
  ${NSD_GetState} $ModeAll $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $InstallScope "all"
  ${Else}
    StrCpy $InstallScope "current"
  ${EndIf}
  Call ApplyInstallScope
  ${If} $InstallScope == "all"
    Call ElevateInstall
  ${EndIf}
FunctionEnd

Function CheckInstallDirectory
  ${If} $InstallScope == "all"
    Call ElevateInstall
  ${EndIf}
  ClearErrors
  CreateDirectory "$INSTDIR"
  GetTempFileName $0 "$INSTDIR"
  ${If} ${Errors}
    ${If} $InstallScope == "current"
    ${AndIf} $IsAdmin != 1
      IfSilent no_switch
      MessageBox MB_YESNO|MB_ICONQUESTION "$(ScopeWrite)" IDNO no_switch
      StrCpy $InstallScope "all"
      StrCpy $ResumeElevation 1
      StrCpy $DirectorySpecified 1
      Call ApplyInstallScope
      Call ElevateInstall
    ${EndIf}
    no_switch:
    MessageBox MB_OK|MB_ICONSTOP "$(ScopeFailed)" /SD IDOK
    SetErrorLevel 5
    Abort
  ${EndIf}
  Delete "$0"
FunctionEnd

Function LaunchAsUser
  Push "$INSTDIR\bin\EchoMusicNext.exe"
  Push "open"
  Push ""
  StdUtils::ExecShellAsUser /NOUNLOAD
  Pop $0
  ${If} $0 != "ok"
  ${AndIf} $0 != "fallback"
    MessageBox MB_OK|MB_ICONEXCLAMATION "$(ScopeLaunch)" /SD IDOK
  ${EndIf}
FunctionEnd

Function un.onInit
  SetRegView 32
  SetErrorLevel 1602
  ReadINIStr $InstallScope "$INSTDIR\install-scope.ini" "Install" "Scope"
  ${If} $InstallScope == ""
    ; Legacy releases registered only in HKCU. Match the directory before use.
    ReadRegStr $0 HKLM "Software\EchoMusicNext" "InstallLocation"
    ${If} $0 == $INSTDIR
      StrCpy $InstallScope "all"
    ${Else}
      StrCpy $InstallScope "current"
    ${EndIf}
  ${EndIf}
  ${If} $InstallScope == "all"
    SetShellVarContext all
    System::Call 'shell32::IsUserAnAdmin()i.r0'
    ${If} $0 != 1
      StrCpy $0 ""
      IfSilent 0 +2
        StrCpy $0 "/S "
      StrCpy $0 "$0 _?=$INSTDIR"
      Push "$EXEPATH"
      Push "runas"
      Push "$0"
      StdUtils::ExecShellWaitEx /NOUNLOAD
      Pop $0
      Pop $1
      ${If} $0 == "ok"
        Push $1
        StdUtils::WaitForProcEx /NOUNLOAD
        Pop $0
        ${If} $0 == "error"
          StrCpy $0 1
        ${EndIf}
        SetErrorLevel $0
        Quit
      ${EndIf}
      ${If} $0 != "error"
        StrCpy $1 1
      ${EndIf}
      MessageBox MB_OK|MB_ICONSTOP "$(ScopeElevation) ($1)" /SD IDOK
      SetErrorLevel $1
      Abort
    ${EndIf}
  ${Else}
    SetShellVarContext current
  ${EndIf}
FunctionEnd
