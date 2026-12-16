; Inno Setup script for Zengram. Built by .github/workflows/windows.yml.
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{6B0E2C1F-7A43-4E59-9C0B-2F3D8A1E5C77}
AppName=Zengram
AppVersion={#AppVersion}
AppPublisher=Zengram
DefaultDirName={localappdata}\Programs\Zengram
DefaultGroupName=Zengram
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=Zengram-setup-win64
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\zengram.exe

[Languages]
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "..\dist\Zengram\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{autoprograms}\Zengram"; Filename: "{app}\zengram.exe"
Name: "{autodesktop}\Zengram"; Filename: "{app}\zengram.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\zengram.exe"; Description: "{cm:LaunchProgram,Zengram}"; Flags: nowait postinstall skipifsilent
