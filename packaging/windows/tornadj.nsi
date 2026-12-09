; TornaDJ — instalador para Windows (NSIS). Se genera con packaging/windows/build-windows.sh
; SPDX-License-Identifier: AGPL-3.0-or-later
Unicode true
SetCompressor /SOLID lzma
RequestExecutionLevel admin
ManifestDPIAware true

!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!ifndef STAGE
  !define STAGE "stage"
!endif
!ifndef OUTFILE
  !define OUTFILE "TornaDJ-instalador.exe"
!endif

!include "MUI2.nsh"
!include "x64.nsh"

Name "TornaDJ ${VERSION}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\TornaDJ"
InstallDirRegKey HKLM "Software\TornaDJ" "InstallDir"
BrandingText "TornaDJ ${VERSION} — software libre (AGPLv3)"

!define MUI_ICON "${STAGE}\tornadj.ico"
!define MUI_UNICON "${STAGE}\tornadj.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\TornaDJ.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Abrir TornaDJ ahora"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${STAGE}\LICENSE.txt"
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "Spanish"

VIProductVersion "${VERSION_NUM}.0"
VIAddVersionKey /LANG=${LANG_SPANISH} "ProductName" "TornaDJ"
VIAddVersionKey /LANG=${LANG_SPANISH} "FileDescription" "Instalador de TornaDJ"
VIAddVersionKey /LANG=${LANG_SPANISH} "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=${LANG_SPANISH} "LegalCopyright" "AGPL-3.0-or-later"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "TornaDJ necesita Windows de 64 bits."
    Abort
  ${EndIf}
  SetRegView 64
FunctionEnd

Section "TornaDJ (obligatorio)" SecMain
  SectionIn RO
  ; si está abierto, se cierra antes de reemplazarlo
  nsExec::Exec 'taskkill /IM TornaDJ.exe /F'
  SetOutPath "$INSTDIR"
  File "${STAGE}\TornaDJ.exe"
  File "${STAGE}\tornadj.ico"
  File "${STAGE}\LICENSE.txt"
  File "${STAGE}\LEEME.txt"
  File "${STAGE}\Manual-TornaDJ.pdf"
  ; FFmpeg (abre todos los formatos de audio y vídeo, emisión, grabación)
  File "${STAGE}\ffmpeg.exe"
  File "${STAGE}\ffprobe.exe"
  File "${STAGE}\*.dll"
  ; fpcalc (Chromaprint): identificar canciones por su sonido
  File "${STAGE}\fpcalc.exe"
  SetOutPath "$INSTDIR\licencias"
  File "${STAGE}\licencias\*.*"
  SetOutPath "$INSTDIR"

  CreateDirectory "$SMPROGRAMS\TornaDJ"
  CreateShortcut "$SMPROGRAMS\TornaDJ\TornaDJ.lnk" "$INSTDIR\TornaDJ.exe" "" "$INSTDIR\tornadj.ico"
  CreateShortcut "$SMPROGRAMS\TornaDJ\Manual de TornaDJ.lnk" "$INSTDIR\Manual-TornaDJ.pdf"
  CreateShortcut "$SMPROGRAMS\TornaDJ\Desinstalar TornaDJ.lnk" "$INSTDIR\Desinstalar.exe"

  WriteRegStr HKLM "Software\TornaDJ" "InstallDir" "$INSTDIR"
  !define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\TornaDJ"
  WriteRegStr HKLM "${UNINST}" "DisplayName" "TornaDJ"
  WriteRegStr HKLM "${UNINST}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKLM "${UNINST}" "Publisher" "TornaDJ"
  WriteRegStr HKLM "${UNINST}" "DisplayIcon" "$INSTDIR\tornadj.ico"
  WriteRegStr HKLM "${UNINST}" "UninstallString" '"$INSTDIR\Desinstalar.exe"'
  WriteRegStr HKLM "${UNINST}" "InstallLocation" "$INSTDIR"
  WriteRegDWORD HKLM "${UNINST}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINST}" "NoRepair" 1
  WriteUninstaller "$INSTDIR\Desinstalar.exe"
SectionEnd

Section "Acceso directo en el escritorio" SecDesktop
  CreateShortcut "$DESKTOP\TornaDJ.lnk" "$INSTDIR\TornaDJ.exe" "" "$INSTDIR\tornadj.ico"
SectionEnd

Section "Permitir el modo fiesta en la red (cortafuegos)" SecFirewall
  ; el modo fiesta y el control desde el móvil abren un pequeño servidor web en la red de casa
  nsExec::Exec 'netsh advfirewall firewall delete rule name="TornaDJ"'
  nsExec::Exec 'netsh advfirewall firewall add rule name="TornaDJ" dir=in action=allow program="$INSTDIR\TornaDJ.exe" enable=yes profile=private'
SectionEnd

LangString DESC_Main ${LANG_SPANISH} "El programa, FFmpeg y el manual."
LangString DESC_Desktop ${LANG_SPANISH} "Un icono de TornaDJ en el escritorio."
LangString DESC_Firewall ${LANG_SPANISH} "Deja que los móviles de tu red privada usen el modo fiesta (pedir canciones) y el control remoto."
!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} $(DESC_Main)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} $(DESC_Desktop)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecFirewall} $(DESC_Firewall)
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
  SetRegView 64
  nsExec::Exec 'taskkill /IM TornaDJ.exe /F'
  nsExec::Exec 'netsh advfirewall firewall delete rule name="TornaDJ"'
  Delete "$INSTDIR\TornaDJ.exe"
  Delete "$INSTDIR\ffmpeg.exe"
  Delete "$INSTDIR\ffprobe.exe"
  Delete "$INSTDIR\fpcalc.exe"
  Delete "$INSTDIR\*.dll"
  Delete "$INSTDIR\tornadj.ico"
  Delete "$INSTDIR\LICENSE.txt"
  Delete "$INSTDIR\LEEME.txt"
  Delete "$INSTDIR\Manual-TornaDJ.pdf"
  RMDir /r "$INSTDIR\licencias"
  Delete "$INSTDIR\Desinstalar.exe"
  RMDir "$INSTDIR"
  Delete "$DESKTOP\TornaDJ.lnk"
  RMDir /r "$SMPROGRAMS\TornaDJ"
  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\TornaDJ"
  DeleteRegKey HKLM "Software\TornaDJ"
  ; la biblioteca, los ajustes y las grabaciones (en %APPDATA%\TornaDJ y Música) NO se borran
SectionEnd
