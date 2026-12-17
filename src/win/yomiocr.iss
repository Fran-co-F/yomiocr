; SPDX-License-Identifier: GPL-3.0-or-later
; Instalador de Windows (Inno Setup 6). Lo arma `make win-instalador` a partir de build/win/yomiocr/.
; Instala por usuario (sin pedir administrador) en %LOCALAPPDATA%\Programs\yomiocr; la config
; (%APPDATA%\yomiocr) y los diccionarios importados (%LOCALAPPDATA%\yomiocr) no se tocan al desinstalar.

#ifndef Version
  #define Version "0.0.0"
#endif

[Setup]
AppId={{6F1D8E2A-7C4B-4E59-9B0A-2D3C5E8F1A47}
AppName=yomiocr
AppVersion={#Version}
AppPublisher=yomiocr
AppPublisherURL=https://github.com/Fran-co-F/yomiocr
AppSupportURL=https://github.com/Fran-co-F/yomiocr/issues
DefaultDirName={autopf}\yomiocr
DefaultGroupName=yomiocr
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
LicenseFile=..\..\LICENSE
SetupIconFile=..\..\build\win\yomiocr.ico
UninstallDisplayIcon={app}\yomiocr.exe
; el mutex de plat_una_instancia(): avisa (y ofrece cerrar) si yomiocr está abierto
AppMutex=yomiocr-yomiocr
CloseApplications=yes
OutputDir=..\..\build\win
OutputBaseFilename=yomiocr-{#Version}-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern

[Languages]
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
es.Inicio=Iniciar yomiocr con Windows
en.Inicio=Start yomiocr with Windows
es.Abrir=Abrir yomiocr
en.Abrir=Launch yomiocr

[Tasks]
Name: "inicio"; Description: "{cm:Inicio}"
Name: "escritorio"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[Files]
Source: "..\..\build\win\yomiocr\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\yomiocr"; Filename: "{app}\yomiocr.exe"
Name: "{autodesktop}\yomiocr"; Filename: "{app}\yomiocr.exe"; Tasks: escritorio

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "yomiocr"; \
  ValueData: """{app}\yomiocr.exe"""; Flags: uninsdeletevalue; Tasks: inicio

[Run]
Filename: "{app}\yomiocr.exe"; Description: "{cm:Abrir}"; Flags: nowait postinstall skipifsilent
; instalado en silencio (el actualizador de yomiocr, que se cerró para esto): volver a abrirlo
Filename: "{app}\yomiocr.exe"; Flags: nowait runasoriginaluser; Check: WizardSilent
