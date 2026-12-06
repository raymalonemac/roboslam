; Inno Setup script for the Windows installer.
; Built by GitHub Actions:  iscc /DVersion=1.0.N /DSrc=<build artefacts> /DOut=<dist> roboslam.iss

#ifndef Version
  #define Version "1.0.0"
#endif

[Setup]
AppName=RoboSlam
AppVersion={#Version}
AppPublisher=raymalonemac
AppPublisherURL=https://raymalonemac.github.io/roboslam/
DefaultDirName={autopf}\RoboSlam
DisableProgramGroupPage=yes
DisableDirPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir={#Out}
OutputBaseFilename=RoboSlam-Windows-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=RoboSlam

[Components]
Name: "vst3"; Description: "VST3 plug-in"; Types: full compact custom; Flags: fixed
Name: "app"; Description: "Standalone app"; Types: full

[Files]
Source: "{#Src}\VST3\RoboSlam.vst3\*"; DestDir: "{commoncf64}\VST3\RoboSlam.vst3"; Components: vst3; Flags: recursesubdirs createallsubdirs ignoreversion
Source: "{#Src}\Standalone\RoboSlam.exe"; DestDir: "{app}"; Components: app; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\RoboSlam"; Filename: "{app}\RoboSlam.exe"; Components: app
