!define APP_NAME "OceanTerm"
!define APP_PUBLISHER "OceanTerm"
!define APP_EXE "OceanTerm.exe"

; Overridable via makensis /D switches, e.g.:
;   makensis /DAPP_ARCH=x64 /DAPP_VERSION=1.0.3 /DSTAGING_DIR=package_staging_x64 package_windows.nsi
!ifndef APP_ARCH
    !define APP_ARCH "arm64"
!endif
!ifndef APP_VERSION
    !define APP_VERSION "1.1.0"
!endif
!ifndef STAGING_DIR
    !define STAGING_DIR "package_staging_${APP_ARCH}"
!endif

!if "${APP_ARCH}" == "x86"
    !define INSTALL_DIR "$PROGRAMFILES\${APP_NAME}"
!else
    !define INSTALL_DIR "$PROGRAMFILES64\${APP_NAME}"
!endif
!define STARTMENU_DIR "$SMPROGRAMS\${APP_NAME}"

; Request admin rights
RequestExecutionLevel admin

; Unicode installer (required to parse the UTF-8 SimpChinese strings below)
Unicode true

; Modern UI
!include "MUI2.nsh"

; General
Name "${APP_NAME}"
OutFile "OceanTerm-win-${APP_ARCH}-v${APP_VERSION}-setup.exe"
InstallDir "${INSTALL_DIR}"
InstallDirRegKey HKLM "Software\${APP_NAME}" "InstallLocation"
ShowInstDetails show
ShowUnInstDetails show

; Interface Settings
!define MUI_ABORTWARNING
!define MUI_ICON "src\OceanTerm.ico"
!define MUI_UNICON "src\OceanTerm.ico"

; Pages
!insertmacro MUI_PAGE_WELCOME
;!insertmacro MUI_PAGE_LICENSE "LICENSE"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_WELCOME
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_UNPAGE_FINISH

; Languages (matching locales/)
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "SimpChinese"
!insertmacro MUI_LANGUAGE "TradChinese"
!insertmacro MUI_LANGUAGE "German"
!insertmacro MUI_LANGUAGE "French"
!insertmacro MUI_LANGUAGE "Italian"
!insertmacro MUI_LANGUAGE "Japanese"
!insertmacro MUI_LANGUAGE "Russian"
!insertmacro MUI_LANGUAGE "Finnish"

; Auto-detect system language
Function .onInit
  !insertmacro MUI_LANGDLL_DISPLAY
FunctionEnd

; Section Names
LangString NAME_SecMain ${LANG_ENGLISH} "Main Application"
LangString NAME_SecMain ${LANG_SIMPCHINESE} "主程序"
LangString NAME_SecMain ${LANG_TRADCHINESE} "主程式"
LangString NAME_SecMain ${LANG_GERMAN} "Hauptanwendung"
LangString NAME_SecMain ${LANG_FRENCH} "Application principale"
LangString NAME_SecMain ${LANG_ITALIAN} "Applicazione principale"
LangString NAME_SecMain ${LANG_JAPANESE} "メインアプリケーション"
LangString NAME_SecMain ${LANG_RUSSIAN} "Основное приложение"
LangString NAME_SecMain ${LANG_FINNISH} "Pääsovellus"

LangString NAME_SecDesktop ${LANG_ENGLISH} "Desktop Shortcut"
LangString NAME_SecDesktop ${LANG_SIMPCHINESE} "桌面快捷方式"
LangString NAME_SecDesktop ${LANG_TRADCHINESE} "桌面捷徑"
LangString NAME_SecDesktop ${LANG_GERMAN} "Desktop-Verknüpfung"
LangString NAME_SecDesktop ${LANG_FRENCH} "Raccourci sur le bureau"
LangString NAME_SecDesktop ${LANG_ITALIAN} "Collegamento sul desktop"
LangString NAME_SecDesktop ${LANG_JAPANESE} "デスクトップショートカット"
LangString NAME_SecDesktop ${LANG_RUSSIAN} "Ярлык на рабочем столе"
LangString NAME_SecDesktop ${LANG_FINNISH} "Työpöydän pikakuvake"

LangString TEXT_UninstallShortcut ${LANG_ENGLISH} "Uninstall ${APP_NAME}"
LangString TEXT_UninstallShortcut ${LANG_SIMPCHINESE} "卸载 ${APP_NAME}"
LangString TEXT_UninstallShortcut ${LANG_TRADCHINESE} "解除安裝 ${APP_NAME}"
LangString TEXT_UninstallShortcut ${LANG_GERMAN} "${APP_NAME} deinstallieren"
LangString TEXT_UninstallShortcut ${LANG_FRENCH} "Désinstaller ${APP_NAME}"
LangString TEXT_UninstallShortcut ${LANG_ITALIAN} "Disinstalla ${APP_NAME}"
LangString TEXT_UninstallShortcut ${LANG_JAPANESE} "${APP_NAME} のアンインストール"
LangString TEXT_UninstallShortcut ${LANG_RUSSIAN} "Удалить ${APP_NAME}"
LangString TEXT_UninstallShortcut ${LANG_FINNISH} "Poista ${APP_NAME}"

; Section Descriptions
LangString DESC_SecMain ${LANG_ENGLISH} "The main application files and required libraries."
LangString DESC_SecMain ${LANG_SIMPCHINESE} "主程序文件及所需运行库。"
LangString DESC_SecMain ${LANG_TRADCHINESE} "主程式檔案及所需執行庫。"
LangString DESC_SecMain ${LANG_GERMAN} "Die Hauptprogrammdateien und erforderlichen Bibliotheken."
LangString DESC_SecMain ${LANG_FRENCH} "Fichiers principaux de l'application et bibliothèques requises."
LangString DESC_SecMain ${LANG_ITALIAN} "I file principali dell'applicazione e le librerie necessarie."
LangString DESC_SecMain ${LANG_JAPANESE} "メインアプリケーションファイルおよび必要なライブラリ。"
LangString DESC_SecMain ${LANG_RUSSIAN} "Основные файлы приложения и необходимые библиотеки."
LangString DESC_SecMain ${LANG_FINNISH} "Sovelluksen pääohjelmatiedostot ja vaadittavat kirjastot."

LangString DESC_SecDesktop ${LANG_ENGLISH} "Create a desktop shortcut."
LangString DESC_SecDesktop ${LANG_SIMPCHINESE} "在桌面创建快捷方式。"
LangString DESC_SecDesktop ${LANG_TRADCHINESE} "在桌面建立捷徑。"
LangString DESC_SecDesktop ${LANG_GERMAN} "Einen Desktop-Kurzbefehl erstellen."
LangString DESC_SecDesktop ${LANG_FRENCH} "Créer un raccourci sur le bureau."
LangString DESC_SecDesktop ${LANG_ITALIAN} "Crea un collegamento sul desktop."
LangString DESC_SecDesktop ${LANG_JAPANESE} "デスクトップショートカットを作成します。"
LangString DESC_SecDesktop ${LANG_RUSSIAN} "Создать ярлык на рабочем столе."
LangString DESC_SecDesktop ${LANG_FINNISH} "Luo työpöydän pikakuvake."

; Installer Sections
Section "$(NAME_SecMain)" SecMain
    SectionIn RO
    
    SetOutPath "$INSTDIR"
    
    ; All payload files (exe + DLLs + locales\) staged per-arch by build_installer.ps1
    File /r "${STAGING_DIR}\*"
    
    ; Create uninstaller
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    
    ; Register in Add/Remove Programs
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "DisplayName" "${APP_NAME}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "DisplayVersion" "${APP_VERSION}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "Publisher" "${APP_PUBLISHER}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "UninstallString" "$INSTDIR\Uninstall.exe"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "InstallLocation" "$INSTDIR"
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "NoModify" 1
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" "NoRepair" 1
    
    ; Create start menu shortcuts
    CreateDirectory "${STARTMENU_DIR}"
    CreateShortCut "${STARTMENU_DIR}\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\OceanTerm.ico" 0
    CreateShortCut "${STARTMENU_DIR}\$(TEXT_UninstallShortcut).lnk" "$INSTDIR\Uninstall.exe"
SectionEnd

Section "$(NAME_SecDesktop)" SecDesktop
    CreateShortCut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\OceanTerm.ico" 0
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
    !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} $(DESC_SecMain)
    !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} $(DESC_SecDesktop)
!insertmacro MUI_FUNCTION_DESCRIPTION_END

; Uninstaller Section
Section "Uninstall"
    ; Remove files
    Delete "$INSTDIR\${APP_EXE}"
    Delete "$INSTDIR\*.dll"
    Delete "$INSTDIR\Uninstall.exe"
    Delete "$INSTDIR\OceanTerm.ico"
    
    ; Remove directories
    RMDir /r "$INSTDIR\locales"
    RMDir /r "$INSTDIR\manual"
    RMDir "$INSTDIR"
    
    ; Remove shortcuts
    Delete "${STARTMENU_DIR}\*.lnk"
    RMDir "${STARTMENU_DIR}"
    Delete "$DESKTOP\${APP_NAME}.lnk"
    
    ; Remove registry keys
    DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}"
    DeleteRegKey HKLM "Software\${APP_NAME}"
SectionEnd
