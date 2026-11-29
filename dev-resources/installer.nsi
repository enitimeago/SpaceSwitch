; Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md
;--------------------------------
; Include Modern UI

!include "MUI2.nsh"

;--------------------------------
; General Configuration

!define APP_VERSION "2.6.0"
!define APP_VERSION_META "2.6.0.0"
!define APP_NAME "SpaceSwitch"
!define EXE_NAME "SpaceSwitch.exe"
; SpaceSwitch is a fork of SpaceSync; the two cannot run side by side.
!define UPSTREAM_APP_NAME "SpaceSync"
!define LEGACY_APP_NAME "OpenVR-SpaceOverride"

!define INSTALL_DIR "$PROGRAMFILES64\${APP_NAME}"
!define LICENSE_FILE "../bin/LICENSE.txt"
!define FILES_DIR "../bin/"
!define DRIVER_DIR "driver"

Name "${APP_NAME}"
OutFile "${APP_NAME}_Installer.exe"
InstallDir "${INSTALL_DIR}"
InstallDirRegKey HKLM "Software\${APP_NAME}\Main" ""
RequestExecutionLevel admin
ShowInstDetails show

VIProductVersion "${APP_VERSION_META}"
VIAddVersionKey /LANG=1033 "ProductName" "${APP_NAME}"
VIAddVersionKey /LANG=1033 "FileDescription" "${APP_NAME} Installer"
VIAddVersionKey /LANG=1033 "LegalCopyright" "Copyright (c) 2026 Nyabsi. SpaceSync modifications Copyright (c) 2026 Shinyflvres. SpaceSwitch modifications Copyright (c) 2026 enitimeago. AGPL-3.0"
VIAddVersionKey /LANG=1033 "Comments" "SpaceSwitch is a modified version of SpaceSync by Shinyflvres, itself a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md."
VIAddVersionKey /LANG=1033 "FileVersion" "${APP_VERSION_META}"
VIAddVersionKey /LANG=1033 "ProductVersion" "${APP_VERSION}"

;--------------------------------
; Variables

Var alreadyInstalled
; SpaceSync's install folder when it is installed, else empty. SpaceSwitch never installs into it.
Var upstreamDir

;--------------------------------
; Interface Settings

!define MUI_ABORTWARNING

;--------------------------------
; Pages

!insertmacro MUI_PAGE_LICENSE "${LICENSE_FILE}"
!define MUI_PAGE_CUSTOMFUNCTION_PRE dirPre
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE dirLeave
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

;--------------------------------
; Language

!insertmacro MUI_LANGUAGE "English"

;--------------------------------
; Functions

Function dirPre
    StrCmp $alreadyInstalled "true" 0 +2
        Abort
FunctionEnd

; Replaces the path on top of the stack with a comparable form: no trailing backslashes, and the short
; (8.3) form when the folder exists, which also resolves case and long/short spellings. Keeps $0 and $1.
; StrCmp is case-insensitive, which matches Windows paths.
Function NormalizePath
    Exch $0
    Push $1
    trim:
        StrCpy $1 $0 1 -1
        StrCmp $1 "\" 0 trimmed
        StrCpy $0 $0 -1
        Goto trim
    trimmed:
    IfFileExists "$0\*.*" 0 done
        ClearErrors
        GetFullPathName /SHORT $1 $0
        IfErrors done
        StrCmp $1 "" done
        StrCpy $0 $1
    done:
    Pop $1
    Exch $0
FunctionEnd

; Sets $0 to "1" when $INSTDIR is SpaceSync's install folder, else "0". Uses $1 and $2.
Function InstDirIsUpstream
    StrCpy $0 "0"
    StrCmp $upstreamDir "" done
    StrCmp $INSTDIR "" done
    Push $INSTDIR
    Call NormalizePath
    Pop $1
    Push $upstreamDir
    Call NormalizePath
    Pop $2
    StrCmp $1 $2 0 done
        StrCpy $0 "1"
    done:
FunctionEnd

Function dirLeave
    Call InstDirIsUpstream
    StrCmp $0 "1" 0 +3
        MessageBox MB_OK|MB_ICONEXCLAMATION "This is SpaceSync's folder ($upstreamDir).$\n$\nChoose a different folder for SpaceSwitch, so the two don't overwrite each other's files."
        Abort
FunctionEnd

Function .onInit
    StrCpy $alreadyInstalled "false"

    StrCpy $upstreamDir ""
    ReadRegStr $R0 HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${UPSTREAM_APP_NAME}" "UninstallString"
    StrCmp $R0 "" noupstream
        ReadRegStr $upstreamDir HKLM "Software\${UPSTREAM_APP_NAME}\Main" ""
        StrCmp $upstreamDir "" 0 noupstream
            StrCpy $upstreamDir "$PROGRAMFILES64\${UPSTREAM_APP_NAME}"
    noupstream:

    ReadRegStr $R0 HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "UninstallString"
    StrCmp $R0 "" done

    MessageBox MB_YESNOCANCEL|MB_ICONQUESTION \
        "${APP_NAME} is already installed.$\n$\nClick YES to Reinstall$\nClick NO to Remove$\nClick CANCEL to abort installation" \
        IDYES repair \
        IDNO remove
    Abort

    repair:
        StrCpy $alreadyInstalled "true"
        Goto done

    remove:
        ExecWait '"$INSTDIR\Uninstall.exe" /S _?=$INSTDIR'
        MessageBox MB_OK "${APP_NAME} has been uninstalled."
        Delete "$INSTDIR\Uninstall.exe"
        RMDir "$INSTDIR"
        Quit

    done:
FunctionEnd


;--------------------------------
; Installer Section

Section "Install" SecInstall

    ; A running SteamVR keeps the driver DLL locked and would not load a newly registered driver.
    steamvrcheck:
    FindWindow $0 "" "SteamVR Status"
    StrCmp $0 0 steamvrclosed
        MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Please close SteamVR before installing ${APP_NAME}.$\n$\nClick Retry once SteamVR is closed." /SD IDCANCEL IDRETRY steamvrcheck
        Abort "SteamVR is still running."
    steamvrclosed:

    ; Close a running SpaceSwitch so its files can be replaced.
    nsExec::Exec 'taskkill /IM ${EXE_NAME} /F'
    Pop $0
    Sleep 500

    ; Upstream SpaceSync (or an earlier build of this fork, which was still called SpaceSync) would load a
    ; second driver rewriting the same poses. SpaceSwitch leaves tracking alone while it is loaded, so
    ; offer to remove it. Its uninstaller keeps its calibration in the registry; SpaceSwitch imports it.
    ; Also covers silent installs given /D=, which skip the directory page.
    Call InstDirIsUpstream
    StrCmp $0 "1" 0 +3
        MessageBox MB_OK|MB_ICONSTOP "SpaceSwitch can't be installed into SpaceSync's folder ($upstreamDir). Run the installer again and choose a different folder." /SD IDOK
        Abort "Install folder is SpaceSync's."

    StrCmp $upstreamDir "" noupstream
        DetailPrint "SpaceSync installation found at $upstreamDir"
        MessageBox MB_YESNO|MB_ICONQUESTION \
            "SpaceSync is installed.$\n$\nSpaceSwitch is a fork of SpaceSync and cannot run next to it: while SpaceSync's driver is loaded, SpaceSwitch leaves all tracking alone.$\n$\nUninstall SpaceSync now? Your SpaceSync calibration is kept, and SpaceSwitch picks it up the first time it runs." \
            /SD IDNO IDNO keepupstream
        ; Run with _?= the uninstaller cannot delete itself, so it is removed here, but only after a
        ; clean exit: a failed uninstall must keep SpaceSync's way to uninstall itself.
        ClearErrors
        ExecWait '"$upstreamDir\Uninstall.exe" /S _?=$upstreamDir' $0
        IfErrors upstreamfailed
        DetailPrint "SpaceSync uninstaller exit code: $0"
        StrCmp $0 "0" 0 upstreamfailed
            Delete "$upstreamDir\Uninstall.exe"
            RMDir "$upstreamDir"
            Goto noupstream
    upstreamfailed:
        DetailPrint "SpaceSync could not be uninstalled (exit code $0); it was left as it is."
        MessageBox MB_OK|MB_ICONEXCLAMATION "SpaceSync could not be uninstalled (code $0) and is still installed.$\n$\nUninstall it from Windows Settings > Apps. Until then, SpaceSwitch leaves all tracking alone while SpaceSync's driver is loaded." /SD IDOK
        Goto noupstream
    keepupstream:
        DetailPrint "SpaceSync kept. SpaceSwitch stands by while SpaceSync's driver is loaded."
    noupstream:

    ; Remove an old OpenVR-SpaceOverride install so there aren't two drivers.
    IfFileExists "$PROGRAMFILES64\${LEGACY_APP_NAME}\Uninstall.exe" 0 nolegacy
        DetailPrint "Removing previous OpenVR-SpaceOverride installation..."
        ExecWait '"$PROGRAMFILES64\${LEGACY_APP_NAME}\Uninstall.exe" /S _?=$PROGRAMFILES64\${LEGACY_APP_NAME}'
        Delete "$PROGRAMFILES64\${LEGACY_APP_NAME}\Uninstall.exe"
        RMDir /r "$PROGRAMFILES64\${LEGACY_APP_NAME}"
        DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${LEGACY_APP_NAME}"
        Delete "$SMPROGRAMS\${LEGACY_APP_NAME}.lnk"
    nolegacy:

    StrCmp $alreadyInstalled "true" 0 noupgrade
        DetailPrint "Cleaning previous installation..."
        ExecWait '"$INSTDIR\Uninstall.exe" /S _?=$INSTDIR'
        Delete "$INSTDIR\Uninstall.exe"
    noupgrade:

    SetOutPath "$INSTDIR"

    File "${FILES_DIR}\LICENSE.txt"
    File "${FILES_DIR}\NOTICE.md"
	File "${FILES_DIR}\LICENSE"
	File "${FILES_DIR}\LICENSES"
	File "${FILES_DIR}\manifest.vrmanifest"
    File "${FILES_DIR}\${EXE_NAME}"
    File "${FILES_DIR}\openvr_api.dll"
    File "${FILES_DIR}\icon.png"
    SetOutPath "$INSTDIR\sound"
    File "${FILES_DIR}\sound\*.wav"
    SetOutPath "$INSTDIR\images"
    File "${FILES_DIR}\images\*.png"

    SetOutPath "$INSTDIR\driver"
    ; Explicit payload: the camera engine is statically linked into this DLL.
    ; Never sweep tools, tests, a standalone driver/dashboard or installer into the package.
    File "${DRIVER_DIR}\driver.vrdrivermanifest"
    SetOutPath "$INSTDIR\driver\bin\win64"
    File "${DRIVER_DIR}\bin\win64\driver_spaceswitch.dll"
    SetOutPath "$INSTDIR\driver\resources"
    File "${DRIVER_DIR}\resources\driver.vrresources"
    SetOutPath "$INSTDIR\driver\resources\settings"
    File "${DRIVER_DIR}\resources\settings\default.vrsettings"

    WriteRegStr HKLM "Software\${APP_NAME}\Main" "" $INSTDIR
    WriteUninstaller "$INSTDIR\Uninstall.exe"

    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "DisplayName" "${APP_NAME}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "UninstallString" "$\"$INSTDIR\Uninstall.exe$\""

    Var /GLOBAL vrRuntimePath
	nsExec::ExecToStack '"$INSTDIR\${EXE_NAME}" -openvrpath'
	Pop $0
	Pop $vrRuntimePath
	StrCmp $0 "0" runtimefound
		StrCpy $vrRuntimePath ""
		ReadRegStr $vrRuntimePath HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Steam App 250820" "InstallLocation"
	runtimefound:
	DetailPrint "VR runtime path: $vrRuntimePath"

	IfFileExists "$vrRuntimePath\bin\win64\vrpathreg.exe" 0 noruntime
		; The standalone installer's standard PC driver directory. Unregister only:
		; stations.json, relations.json, headsets, recordings and all other state survive.
		; Ask only while SteamVR has it registered: files an earlier unregister left behind are harmless.
		; If registration can't be read, fall back to asking whenever its files are present.
		nsExec::ExecToStack '"$INSTDIR\${EXE_NAME}" -standaloneregistered'
		Pop $0
		Pop $1
		DetailPrint "Standalone QuestLHSync registration check: $0"
		StrCmp $0 "1" noquestlhsync
		StrCmp $0 "0" askquestlhsync
		IfFileExists "$LOCALAPPDATA\QuestLHSync\questlhsync\bin\win64\driver_questlhsync.dll" 0 noquestlhsync
	askquestlhsync:
		MessageBox MB_YESNO|MB_ICONQUESTION \
			"Standalone QuestLHSync files were found.$\n$\nUnregister its PC driver so SpaceSwitch's built-in camera engine can run?$\n$\nAll QuestLHSync files and learned state will be kept. The headset module is still needed. If you choose No, the standalone driver takes priority while registered.$\n$\nFor a custom driver location, use vrpathreg removedriver with that location (see the SpaceSwitch README)." /SD IDNO IDNO noquestlhsync
		nsExec::ExecToLog '"$vrRuntimePath\bin\win64\vrpathreg.exe" removedriver "$LOCALAPPDATA\QuestLHSync\questlhsync"'
		Pop $0
		DetailPrint "Standalone QuestLHSync unregister exit code: $0 (all files kept)"
		StrCmp $0 "0" noquestlhsync
		MessageBox MB_OK|MB_ICONEXCLAMATION "QuestLHSync could not be unregistered (code $0). Its files were kept. With SteamVR closed, run vrpathreg removedriver manually as described in the SpaceSwitch README, then restart SteamVR." /SD IDOK
	noquestlhsync:
		nsExec::ExecToLog '"$vrRuntimePath\bin\win64\vrpathreg.exe" adddriver "$INSTDIR\driver"'
		Pop $0
		DetailPrint "Driver registration exit code: $0"
		Goto runtimedone
	noruntime:
		MessageBox MB_OK|MB_ICONEXCLAMATION "SteamVR could not be found, so the SpaceSwitch driver was not registered.$\n$\nInstall SteamVR and start it once, then run this installer again." /SD IDOK
	runtimedone:

	SetOutPath "$INSTDIR"
	CreateShortCut "$SMPROGRAMS\${APP_NAME}.lnk" "$INSTDIR\${EXE_NAME}"
	nsExec::ExecToLog '"$INSTDIR\${EXE_NAME}" -installmanifest'
	Pop $0
	StrCmp $0 "0" +2
		DetailPrint "SteamVR app registration will be completed when SpaceSwitch first runs with SteamVR (code $0)."
	nsExec::ExecToLog '"$INSTDIR\${EXE_NAME}" -activatemultipledrivers'
	Pop $0
	StrCmp $0 "0" +2
		DetailPrint "activateMultipleDrivers will be set when SpaceSwitch first runs with SteamVR (code $0)."

SectionEnd

;--------------------------------
; Uninstaller Section

Section "Uninstall"

	nsExec::Exec 'taskkill /IM ${EXE_NAME} /F'
	Pop $0

	SetOutPath "$INSTDIR"
	nsExec::ExecToLog '"$INSTDIR\${EXE_NAME}" -removemanifest'
	Pop $0

    Var /GLOBAL vrRuntimePath2
	nsExec::ExecToStack '"$INSTDIR\${EXE_NAME}" -openvrpath'
	Pop $0
	Pop $vrRuntimePath2
	StrCmp $0 "0" +3
		StrCpy $vrRuntimePath2 ""
		ReadRegStr $vrRuntimePath2 HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\Steam App 250820" "InstallLocation"
	DetailPrint "VR runtime path: $vrRuntimePath2"
	IfFileExists "$vrRuntimePath2\bin\win64\vrpathreg.exe" 0 +3
		nsExec::ExecToLog '"$vrRuntimePath2\bin\win64\vrpathreg.exe" removedriver "$INSTDIR\driver"'
		Pop $0

	SetOutPath "$TEMP"

    Delete "$INSTDIR\LICENSE.txt"
    Delete "$INSTDIR\NOTICE.md"
	Delete "$INSTDIR\LICENSE"
	Delete "$INSTDIR\LICENSES"
	Delete "$INSTDIR\manifest.vrmanifest"
    Delete "$INSTDIR\${EXE_NAME}"
    Delete "$INSTDIR\openvr_api.dll"
    Delete "$INSTDIR\icon.png"
    Delete "$INSTDIR\sound\*.wav"
    RMDir "$INSTDIR\sound"
    Delete "$INSTDIR\images\*.png"
    RMDir "$INSTDIR\images"
    RMDir /r "$INSTDIR\driver"

    DeleteRegKey HKLM "Software\${APP_NAME}"
    DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}"
    Delete "$SMPROGRAMS\${APP_NAME}.lnk"

    RMDir "$INSTDIR"

SectionEnd
