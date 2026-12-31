; Per-user Windows Explorer integration.  Included by JanusPic.iss after its
; base sections.  Static verbs are deliberately preferred over an in-process
; context-menu extension: opening a file does not require loading JanusPic code
; into Explorer, and every registry entry is owned and removable by AppId.

; In regular sections Inno treats "{" as a constant prefix, hence the doubled
; opening brace.  Pascal Script string literals use the undoubled Code values.
#define ThumbnailProviderClsid "{{F8C77E1C-832F-45E6-ACE7-7EC0C426E19B}"
#define ThumbnailProviderIid "{{E357FCCD-A995-4576-B01F-234630154E96}"
#define ThumbnailProviderClsidCode "{F8C77E1C-832F-45E6-ACE7-7EC0C426E19B}"
#define ThumbnailProviderIidCode "{E357FCCD-A995-4576-B01F-234630154E96}"

[CustomMessages]
english.ExplorerIntegration=Windows Explorer integration
english.ShellContextMenu=Add "Open with JanusPic" and "Browse with JanusPic" to the Explorer context menu
english.ExplorerThumbnails=Generate Explorer thumbnails with JanusPic (keeps format-specific providers)
english.ShellOpenWith=Open with JanusPic
english.ShellBrowseWith=Browse with JanusPic
chinesesimp.ExplorerIntegration=Windows 资源管理器集成
chinesesimp.ShellContextMenu=在资源管理器右键菜单中加入「使用 JanusPic 打开 / 浏览」
chinesesimp.ExplorerThumbnails=使用 JanusPic 生成资源管理器缩略图（保留格式专用处理器）
chinesesimp.ShellOpenWith=使用 JanusPic 打开
chinesesimp.ShellBrowseWith=使用 JanusPic 浏览

[Tasks]
Name: "shellcontext"; Description: "{cm:ShellContextMenu}"; GroupDescription: "{cm:ExplorerIntegration}"
Name: "explorerthumbnails"; Description: "{cm:ExplorerThumbnails}"; GroupDescription: "{cm:ExplorerIntegration}"; Flags: unchecked; Check: IsX64OS

[Files]
; Keep this out of JanusPic.iss's recursive wildcard (see integration notes) so
; the DLL is installed only when the opt-in task is selected.  Explorer may
; still have the old image mapped during an upgrade/uninstall; defer replacement
; or deletion to reboot instead of terminating the shell.
Source: "{#SourceDir}\JanusPicThumbnailProvider.dll"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete; Tasks: explorerthumbnails; Check: IsX64OS

[Registry]
; One static image verb covers Windows-recognized image types.  The ProgID
; mirror also covers formats associated with JanusPic even when Windows has no
; PerceivedType=image metadata.  MultiSelectModel=Player lets Explorer deliver
; a selection without disabling the verb; JanusPic's CLI/single-instance layer
; safely coalesces individual invocations on older shell versions.
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\image\shell\JanusPic.Open"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{cm:ShellOpenWith}"; Flags: uninsdeletekey; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\image\shell\JanusPic.Open"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\{#AppExe},1"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\image\shell\JanusPic.Open"; ValueType: string; ValueName: "MultiSelectModel"; ValueData: "Player"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\image\shell\JanusPic.Open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: shellcontext
; S16「使用 JanusPic 浏览」:进文件浏览窗、定位到所在文件夹并选中这张图(--browse)。单选才出现。
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\image\shell\JanusPic.Browse"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{cm:ShellBrowseWith}"; Flags: uninsdeletekey; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\image\shell\JanusPic.Browse"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\{#AppExe},1"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\image\shell\JanusPic.Browse"; ValueType: string; ValueName: "MultiSelectModel"; ValueData: "Single"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\SystemFileAssociations\image\shell\JanusPic.Browse\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" --browse ""%1"""; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\shell\JanusPic.Open"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{cm:ShellOpenWith}"; Flags: uninsdeletekey; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\shell\JanusPic.Open"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\{#AppExe},1"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\shell\JanusPic.Open"; ValueType: string; ValueName: "MultiSelectModel"; ValueData: "Player"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\shell\JanusPic.Open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\shell\JanusPic.Browse"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{cm:ShellBrowseWith}"; Flags: uninsdeletekey; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\shell\JanusPic.Browse"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\{#AppExe},1"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\shell\JanusPic.Browse"; ValueType: string; ValueName: "MultiSelectModel"; ValueData: "Single"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\{#ProgId}\shell\JanusPic.Browse\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" --browse ""%1"""; Tasks: shellcontext

; Folder and folder-background entry points open the file browser window there (--browse).
Root: HKCU; Subkey: "Software\Classes\Directory\shell\JanusPic.Browse"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{cm:ShellBrowseWith}"; Flags: uninsdeletekey; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\Directory\shell\JanusPic.Browse"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\{#AppExe},1"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\Directory\shell\JanusPic.Browse\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" --browse ""%1"""; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\Directory\Background\shell\JanusPic.Browse"; ValueType: string; ValueName: "MUIVerb"; ValueData: "{cm:ShellBrowseWith}"; Flags: uninsdeletekey; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\Directory\Background\shell\JanusPic.Browse"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\{#AppExe},1"; Tasks: shellcontext
Root: HKCU; Subkey: "Software\Classes\Directory\Background\shell\JanusPic.Browse\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExe}"" --browse ""%V"""; Tasks: shellcontext

; COM server registration is per-user and opt-in.  Apartment threading matches
; the provider's single-stream instance contract.  Do not set
; DisableProcessIsolation: Windows should host this in its thumbnail surrogate.
Root: HKCU64; Subkey: "Software\Classes\CLSID\{#ThumbnailProviderClsid}"; ValueType: string; ValueName: ""; ValueData: "JanusPic Explorer Thumbnail Provider"; Flags: uninsdeletekey; Tasks: explorerthumbnails; Check: IsX64OS
Root: HKCU64; Subkey: "Software\Classes\CLSID\{#ThumbnailProviderClsid}\InprocServer32"; ValueType: string; ValueName: ""; ValueData: "{app}\JanusPicThumbnailProvider.dll"; Tasks: explorerthumbnails; Check: IsX64OS
Root: HKCU64; Subkey: "Software\Classes\CLSID\{#ThumbnailProviderClsid}\InprocServer32"; ValueType: string; ValueName: "ThreadingModel"; ValueData: "Apartment"; Tasks: explorerthumbnails; Check: IsX64OS
Root: HKCU64; Subkey: "Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved"; ValueType: string; ValueName: "{#ThumbnailProviderClsid}"; ValueData: "JanusPic Explorer Thumbnail Provider"; Flags: uninsdeletevalue; Tasks: explorerthumbnails; Check: IsX64OS

; Extension mappings intentionally have no uninsdeletevalue flag.  Uninstall
; code below deletes only values that still point to our CLSID, so a codec or
; thumbnail tool installed later is never removed accidentally.
Root: HKCU64; Subkey: "Software\Classes\.jpg\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.jpg')
Root: HKCU64; Subkey: "Software\Classes\.jpeg\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.jpeg')
Root: HKCU64; Subkey: "Software\Classes\.png\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.png')
Root: HKCU64; Subkey: "Software\Classes\.gif\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.gif')
Root: HKCU64; Subkey: "Software\Classes\.bmp\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.bmp')
Root: HKCU64; Subkey: "Software\Classes\.webp\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.webp')
Root: HKCU64; Subkey: "Software\Classes\.heic\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.heic')
Root: HKCU64; Subkey: "Software\Classes\.avif\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.avif')
Root: HKCU64; Subkey: "Software\Classes\.jxl\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.jxl')
Root: HKCU64; Subkey: "Software\Classes\.tif\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.tif')
Root: HKCU64; Subkey: "Software\Classes\.tiff\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.tiff')
Root: HKCU64; Subkey: "Software\Classes\.ico\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.ico')
Root: HKCU64; Subkey: "Software\Classes\.arw\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.arw')
Root: HKCU64; Subkey: "Software\Classes\.cr2\shellex\{#ThumbnailProviderIid}"; ValueType: string; ValueName: ""; ValueData: "{#ThumbnailProviderClsid}"; Tasks: explorerthumbnails; Check: ShouldRegisterThumbnail('.cr2')

[Code]
const
  ThumbnailProviderClsid = '{#ThumbnailProviderClsidCode}';
  ThumbnailProviderIid = '{#ThumbnailProviderIidCode}';

function ShouldRelaunchAfterSilentUpdate: Boolean;
begin
  Result := ExpandConstant('{param:JANUSRELAUNCH|0}') = '1';
end;

function ThumbnailHandlerSubkey(Extension: String): String;
begin
  Result := Extension + '\shellex\' + ThumbnailProviderIid;
end;

function ShouldRegisterThumbnail(Extension: String): Boolean;
var
  Existing: String;
  ProgIdName: String;
  UserSubkey: String;
begin
  { x64 emulation can run JanusPic on ARM64, but native ARM64 Explorer cannot
    load an x64 in-process COM server.  Keep command-line task forcing safe. }
  if not IsX64OS then
  begin
    Result := False;
    exit;
  end;

  UserSubkey := 'Software\Classes\' + ThumbnailHandlerSubkey(Extension);

  { An in-place upgrade may repair an HKCU value already owned by JanusPic. }
  if RegQueryStringValue(HKEY_CURRENT_USER_64, UserSubkey, '', Existing) then
  begin
    Result := CompareText(Existing, ThumbnailProviderClsid) = 0;
    exit;
  end;

  { Respect handlers explicitly assigned to the extension.  The opt-in task is
    allowed to replace only the generic SystemFileAssociations\image fallback;
    otherwise it would be a no-op on a typical Windows installation. }
  if RegQueryStringValue(HKEY_CLASSES_ROOT_64,
       ThumbnailHandlerSubkey(Extension), '', Existing) or
     RegQueryStringValue(HKEY_CLASSES_ROOT_64,
       'SystemFileAssociations\' + ThumbnailHandlerSubkey(Extension),
       '', Existing) then
  begin
    Result := False;
    exit;
  end;

  { A format ProgID may own its handler instead of the extension key. }
  if RegQueryStringValue(HKEY_CLASSES_ROOT_64, Extension, '', ProgIdName) and
     (ProgIdName <> '') and
     RegQueryStringValue(HKEY_CLASSES_ROOT_64,
       ProgIdName + '\shellex\' + ThumbnailProviderIid, '', Existing) then
  begin
    Result := False;
    exit;
  end;

  Result := True;
end;

procedure RemoveOwnedThumbnailHandler(Extension: String);
var
  Existing: String;
  Subkey: String;
begin
  Subkey := 'Software\Classes\' + ThumbnailHandlerSubkey(Extension);
  if RegQueryStringValue(HKEY_CURRENT_USER_64, Subkey, '', Existing) and
     (CompareText(Existing, ThumbnailProviderClsid) = 0) then
  begin
    RegDeleteValue(HKEY_CURRENT_USER_64, Subkey, '');
    RegDeleteKeyIfEmpty(HKEY_CURRENT_USER_64, Subkey);
    RegDeleteKeyIfEmpty(HKEY_CURRENT_USER_64,
      'Software\Classes\' + Extension + '\shellex');
  end;
end;

procedure RemoveOwnedThumbnailHandlers;
begin
  RemoveOwnedThumbnailHandler('.jpg');
  RemoveOwnedThumbnailHandler('.jpeg');
  RemoveOwnedThumbnailHandler('.png');
  RemoveOwnedThumbnailHandler('.gif');
  RemoveOwnedThumbnailHandler('.bmp');
  RemoveOwnedThumbnailHandler('.webp');
  RemoveOwnedThumbnailHandler('.heic');
  RemoveOwnedThumbnailHandler('.avif');
  RemoveOwnedThumbnailHandler('.jxl');
  RemoveOwnedThumbnailHandler('.tif');
  RemoveOwnedThumbnailHandler('.tiff');
  RemoveOwnedThumbnailHandler('.ico');
  RemoveOwnedThumbnailHandler('.arw');
  RemoveOwnedThumbnailHandler('.cr2');
end;

procedure RemoveThumbnailRegistration;
var
  Existing: String;
begin
  RemoveOwnedThumbnailHandlers;
  if RegQueryStringValue(HKEY_CURRENT_USER_64,
       'Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved',
       ThumbnailProviderClsid, Existing) then
    RegDeleteValue(HKEY_CURRENT_USER_64,
      'Software\Microsoft\Windows\CurrentVersion\Shell Extensions\Approved',
      ThumbnailProviderClsid);
  RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER_64,
    'Software\Classes\CLSID\' + ThumbnailProviderClsid);
end;

procedure RemoveShellVerbs;
begin
  RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER,
    'Software\Classes\SystemFileAssociations\image\shell\JanusPic.Open');
  RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER,
    'Software\Classes\{#ProgId}\shell\JanusPic.Open');
  RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER,
    'Software\Classes\SystemFileAssociations\image\shell\JanusPic.Browse');
  RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER,
    'Software\Classes\{#ProgId}\shell\JanusPic.Browse');
  RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER,
    'Software\Classes\Directory\shell\JanusPic.Browse');
  RegDeleteKeyIncludingSubkeys(HKEY_CURRENT_USER,
    'Software\Classes\Directory\Background\shell\JanusPic.Browse');
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then
  begin
    if not WizardIsTaskSelected('explorerthumbnails') then
      RemoveThumbnailRegistration;
    if not WizardIsTaskSelected('shellcontext') then
      RemoveShellVerbs;
    if (not WizardSilent) and (not WizardIsTaskSelected('autostart')) then
      RegDeleteValue(HKEY_CURRENT_USER,
        'Software\Microsoft\Windows\CurrentVersion\Run', 'JanusPic');
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    RemoveThumbnailRegistration;
    RemoveShellVerbs;
    RegDeleteValue(HKEY_CURRENT_USER,
      'Software\Microsoft\Windows\CurrentVersion\Run', 'JanusPic');
  end;
end;
