; Copyright (c) 2026 MidiShip
; SPDX-License-Identifier: AGPL-3.0-or-later
; MidiShip Link Host — Windows installer (Inno Setup 6).
; Built by .github/workflows/build.yml:  iscc /DAppVersion=1.1.0 /DStage=<staging dir> installer\LinkHost.iss
; <Stage> contains: "MidiShip Link Host.vst3\" (bundle), docs\*, licenses\*, cubase\MidiShip_LinkHost.midiremote

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef Stage
  #define Stage "..\stage"
#endif

[Setup]
AppId={{7B1E5B2A-4D53-4848-9A6E-4C696E6B486F}
AppName=MidiShip Link Host
AppVersion={#AppVersion}
AppPublisher=MidiShip
AppPublisherURL=https://github.com/MidiShip/midiship-link-host
DefaultDirName={autopf}\MidiShip\Link Host
DisableDirPage=yes
DisableProgramGroupPage=yes
LicenseFile={#Stage}\LICENSE.txt
OutputDir=..\release
OutputBaseFilename=MidiShip-Link-Host-{#AppVersion}-Windows-Setup
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=MidiShip Link Host

[Files]
; VST3 plug-in (bundle folder) into the standard VST3 location
Source: "{#Stage}\MidiShip Link Host.vst3\*"; DestDir: "{commoncf64}\VST3\MidiShip Link Host.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs
; documentation, licences, Cubase script
Source: "{#Stage}\docs\*";     DestDir: "{app}";          Flags: ignoreversion
Source: "{#Stage}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion
Source: "{#Stage}\LICENSE.txt"; DestDir: "{app}";         Flags: ignoreversion
Source: "{#Stage}\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Stage}\cubase\MidiShip_LinkHost.midiremote"; DestDir: "{app}\Cubase"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\MidiShip\Link Host User Guide"; Filename: "{app}\USER_GUIDE.pdf"
Name: "{autoprograms}\MidiShip\Link Host Guide (Russian)"; Filename: "{app}\USER_GUIDE.ru.pdf"
Name: "{autoprograms}\MidiShip\Uninstall Link Host"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}"; Description: "Open the folder with the user guide and the Cubase script"; Flags: postinstall shellexec skipifsilent nowait unchecked
