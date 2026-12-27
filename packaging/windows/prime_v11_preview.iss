; Standalone experimental Prime V11 installer. It does not replace the stable installation.
#ifndef BuildDir
  #error BuildDir is required
#endif
#ifndef SourceRoot
  #error SourceRoot is required
#endif
#ifndef OutputDir
  #error OutputDir is required
#endif
[Setup]
AppId={{469EBF32-FB9D-41E0-82F3-91A888FDC211}
AppName=Decodium Prime V11 Preview
AppVersion=1.0.1058
AppVerName=Decodium Prime V11 Preview - PrimeLens 79 V4 (base 1.0.1058)
AppPublisher=IU8LMC
AppPublisherURL=https://github.com/iu8lmc/Decodium-4.0-Core-Shannon
DefaultDirName={localappdata}\Programs\Decodium Prime V11 Preview
DefaultGroupName=Decodium Prime V11 Preview
OutputDir={#OutputDir}
OutputBaseFilename=Decodium_Prime_V11_PrimeLens79_V4_Setup_x64
SetupIconFile={#SourceRoot}\icons\windows-icons\decodium.ico
UninstallDisplayIcon={app}\decodium.exe
LicenseFile={#SourceRoot}\COPYING
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
PrivilegesRequired=lowest
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "italian"; MessagesFile: "compiler:Languages\Italian.isl"
[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; GroupDescription: "Additional icons:"; Flags: unchecked
[Files]
Source: "{#BuildDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
[Icons]
Name: "{group}\Decodium Prime V11 Preview"; Filename: "{app}\Avvia-Prime-V11.cmd"; WorkingDir: "{app}"; IconFilename: "{app}\decodium.exe"
Name: "{group}\Decodium Prime V11 - PrimeLens 79 V4"; Filename: "{app}\Avvia-Prime-V11-Lens79.cmd"; WorkingDir: "{app}"; IconFilename: "{app}\decodium.exe"
Name: "{autodesktop}\Decodium Prime V11 Preview"; Filename: "{app}\Avvia-Prime-V11.cmd"; WorkingDir: "{app}"; IconFilename: "{app}\decodium.exe"; Tasks: desktopicon
Name: "{autodesktop}\Decodium Prime V11 - PrimeLens 79 V4"; Filename: "{app}\Avvia-Prime-V11-Lens79.cmd"; WorkingDir: "{app}"; IconFilename: "{app}\decodium.exe"; Tasks: desktopicon
Name: "{group}\Readme"; Filename: "{app}\LEGGIMI-PRIME-V11.md"
Name: "{group}\PrimeLens 79 - Statistiche"; Filename: "{app}\PrimeLens79.txt"
Name: "{group}\Uninstall Decodium Prime V11 Preview"; Filename: "{uninstallexe}"
