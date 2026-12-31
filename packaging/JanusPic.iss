#ifndef AppVersion
  #error AppVersion must be supplied with /DAppVersion=x.y.z
#endif
#ifndef SourceDir
  #error SourceDir must be supplied with /DSourceDir=path
#endif
#ifndef OutputDir
  #error OutputDir must be supplied with /DOutputDir=path
#endif

#define AppName "JanusPic"
#define AppExe "JanusPic.exe"
#define ProgId "JanusPic.Image"

[Setup]
AppId={{4F6CCB90-BCBB-482A-A2D1-6CF3B5AC56E4}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=JanusPic
AppPublisherURL=https://github.com/mrQzs/JanusPic
AppSupportURL=https://github.com/mrQzs/JanusPic/issues
AppUpdatesURL=https://github.com/mrQzs/JanusPic/releases
DefaultDirName={localappdata}\Programs\JanusPic
DefaultGroupName=JanusPic
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
MinVersion=10.0
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename=JanusPic-{#AppVersion}-windows-x64-setup
SetupIconFile={#SourcePath}\..\app\resources\JanusPic.ico
UninstallDisplayIcon={app}\{#AppExe}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
; B1-05 向导品牌图(scripts/make-installer-art.py 生成,100%…250% 七档):左侧大图用金属版 Logo,
; 右上小图低于 64px 用扁平版。Inno 按当前显示缩放挑最接近的一档。
WizardImageFile={#SourcePath}\wizard\WizardImage-100.bmp,{#SourcePath}\wizard\WizardImage-125.bmp,{#SourcePath}\wizard\WizardImage-150.bmp,{#SourcePath}\wizard\WizardImage-175.bmp,{#SourcePath}\wizard\WizardImage-200.bmp,{#SourcePath}\wizard\WizardImage-225.bmp,{#SourcePath}\wizard\WizardImage-250.bmp
WizardSmallImageFile={#SourcePath}\wizard\WizardSmallImage-100.bmp,{#SourcePath}\wizard\WizardSmallImage-125.bmp,{#SourcePath}\wizard\WizardSmallImage-150.bmp,{#SourcePath}\wizard\WizardSmallImage-175.bmp,{#SourcePath}\wizard\WizardSmallImage-200.bmp,{#SourcePath}\wizard\WizardSmallImage-225.bmp,{#SourcePath}\wizard\WizardSmallImage-250.bmp
SetupLogging=yes
CloseApplications=yes
RestartApplications=no
ChangesAssociations=yes
VersionInfoVersion={#AppVersion}.0
VersionInfoCompany=JanusPic
VersionInfoDescription=JanusPic Setup
VersionInfoProductName=JanusPic
#ifdef SignToolName
SignTool={#SignToolName}
SignedUninstaller=yes
#endif

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "chinesesimp"; MessagesFile: "languages\ChineseSimplified.isl"

[CustomMessages]
english.AutostartTray=Launch JanusPic silently in system tray when Windows starts (instant screenshot hotkey ready)
chinesesimp.AutostartTray=开机自动在系统托盘静默启动（随时响应全局快速截图快捷键）

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "autostart"; Description: "{cm:AutostartTray}"; GroupDescription: "{cm:AdditionalIcons}"; Check: not WizardSilent

[Files]
; Explorer provider is opt-in and has replacement-at-reboot semantics in the
; dedicated Shell fragment, so exclude it from the generic payload rule.
Source: "{#SourceDir}\*"; DestDir: "{app}"; Excludes: "JanusPicThumbnailProvider.dll"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\JanusPic"; Filename: "{app}\{#AppExe}"
Name: "{autodesktop}\JanusPic"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Classes\{#ProgId}"; ValueType: string; ValueName: ""; ValueData: "JanusPic Image"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\{#AppExe},1"
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""%1"""
Root: HKCU; Subkey: "Software\JanusPic\Capabilities"; ValueType: string; ValueName: "ApplicationName"; ValueData: "JanusPic"; Flags: uninsdeletekey
Root: HKCU; Subkey: "Software\JanusPic\Capabilities"; ValueType: string; ValueName: "ApplicationDescription"; ValueData: "Fast, private local image viewer"
Root: HKCU; Subkey: "Software\RegisteredApplications"; ValueType: string; ValueName: "JanusPic"; ValueData: "Software\JanusPic\Capabilities"; Flags: uninsdeletevalue

Root: HKCU; Subkey: "Software\Classes\.jpg\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.jpeg\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.png\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.gif\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.bmp\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.webp\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.heic\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.avif\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.jxl\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.tif\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.tiff\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.svg\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.ico\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.arw\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue
Root: HKCU; Subkey: "Software\Classes\.cr2\OpenWithProgids"; ValueType: string; ValueName: "{#ProgId}"; ValueData: ""; Flags: uninsdeletevalue

Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".jpg"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".jpeg"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".png"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".gif"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".bmp"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".webp"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".heic"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".avif"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".jxl"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".tif"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".tiff"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".svg"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".ico"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".arw"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\JanusPic\Capabilities\FileAssociations"; ValueType: string; ValueName: ".cr2"; ValueData: "{#ProgId}"
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "JanusPic"; ValueData: """{app}\{#AppExe}"" --tray-start"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,JanusPic}"; Flags: nowait postinstall skipifsilent
Filename: "{app}\{#AppExe}"; Flags: nowait skipifnotsilent; Check: ShouldRelaunchAfterSilentUpdate

#include "JanusPic.Shell.iss"
