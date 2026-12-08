; EVO TV Playout Setup (Inno Setup 6). Built by tools/package.mjs, which passes the defines below.
;   /DAppVersion=0.2.0                version from buildspec.json
;   /DDllPath=...                     the built evotv-playout.dll
;   /DDataDir=...                     the plugin data folder
;   /DGuidePath=...                   the finished Install guide.html
;   /DVcRedist=...                    vc_redist.x64.exe (Microsoft, checked by package.mjs)
;   /DVcRedistVersion=14.52.37029     version of that redist, for the screen text
;   /DLicensePath=...                 LICENSE (GPL-2.0)
;   /DOutDir=...                      where the Setup is written
; Test switches (ignored in normal use), given to the Setup on its command line:
;   /DRYRUN=1       log what the VC++ step would run, run nothing
;   /FAKEVC=14.40.1 pretend this VC++ runtime version is installed
;   /FAKENOMF=1     pretend Windows Media Foundation is missing
;   /FAKENOOBS=1    pretend no OBS Studio is installed on this PC
; Also for IT: /OBSDIR="D:\OBS" installs into another OBS folder (silent installs too).
#ifndef AppVersion
  #define AppVersion "0.2.0"
#endif
#ifndef VcRedistVersion
  #define VcRedistVersion "14.52.37029"
#endif
#define AppName "EVO TV Playout"
; The plugin is built with MSVC 14.50 (Visual Studio 2026 toolset). It needs a runtime at least this new.
#define VcMajor 14
#define VcMinor 50
#define VcBuild 35719

[Setup]
AppId={{6D3F9B52-8C1E-4A7B-B0D4-EC7A51F2A9C3}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Game Evo (EVO TV)
AppPublisherURL=https://evotv.co
AppSupportURL=https://evotv.co
DefaultDirName={commonappdata}\obs-studio\plugins\evotv-playout
UsePreviousAppDir=no
DisableDirPage=yes
DisableProgramGroupPage=yes
DefaultGroupName=EVO TV Playout
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
LicenseFile={#LicensePath}
InfoBeforeFile=what-this-installs.txt
OutputDir={#OutDir}
OutputBaseFilename=EVO TV Playout Setup {#AppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=no
CloseApplications=no
RestartIfNeededByRun=no
UninstallDisplayName={#AppName} {#AppVersion}
VersionInfoVersion={#AppVersion}.0
VersionInfoCompany=Game Evo (EVO TV)
VersionInfoDescription={#AppName} Setup
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersion}
DisableWelcomePage=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
WelcomeLabel1=Welcome to EVO TV Playout Setup
WelcomeLabel2=This installs the EVO TV Playout plugin for OBS Studio, version {#AppVersion}.%n%nSetup checks this PC first and installs what the plugin needs. If you already have an older copy, it is updated in place and your schedule and settings are kept.%n%nClose OBS Studio, then click Next.
FinishedHeadingLabel=EVO TV Playout is installed
ClickFinish=Click Finish to close Setup.

[Files]
Source: "{#DllPath}"; DestDir: "{code:BinDir}"; Flags: ignoreversion
Source: "{#DataDir}\*"; DestDir: "{code:DataDir}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#GuidePath}"; DestDir: "{app}"; DestName: "Install guide.html"; Flags: ignoreversion
Source: "{#VcRedist}"; DestDir: "{tmp}"; Flags: dontcopy

[Icons]
Name: "{group}\EVO TV Playout install guide"; Filename: "{app}\Install guide.html"
Name: "{group}\Uninstall EVO TV Playout"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\Install guide.html"; Description: "Open the install guide"; Flags: postinstall shellexec skipifsilent

[Code]
const
  VcMajorNeeded = {#VcMajor};
  VcMinorNeeded = {#VcMinor};
  VcBuildNeeded = {#VcBuild};
  VcKey = 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64';
  ObsDownloadUrl = 'https://obsproject.com/download';
  MsMediaPackUrl = 'https://support.microsoft.com/windows/media-feature-pack-for-windows';

var
  ObsPage, CheckPage: TWizardPage;
  RadioStd, RadioCustom: TNewRadioButton;
  StdInfo, CustomInfo: TNewStaticText;
  CustomEdit: TNewEdit;
  BrowseBtn, DownloadBtn, RecheckBtn: TNewButton;
  CheckMemo: TNewMemo;
  StdObsDir, StdObsVer: String;
  VcNeedsInstall, MfMissing, VcRestart: Boolean;
  VcInstalledDesc: String;

// ---------- small helpers ----------

function VersionMajor(V: String): Integer;
var P: Integer;
begin
  P := Pos('.', V);
  if P > 0 then V := Copy(V, 1, P - 1);
  Result := StrToIntDef(V, 0);
end;

function ShortVersion(V: String): String;
var P, N: Integer; R: String;
begin
  // 33.0.3.0 -> 33.0.3
  R := '';
  N := 0;
  while (V <> '') and (N < 3) do
  begin
    P := Pos('.', V);
    if P = 0 then begin R := R + V; V := ''; end
    else begin R := R + Copy(V, 1, P); V := Copy(V, P + 1, Length(V)); end;
    N := N + 1;
  end;
  if (Length(R) > 0) and (R[Length(R)] = '.') then R := Copy(R, 1, Length(R) - 1);
  Result := R;
end;

function ObsExeOf(Root: String): String;
begin
  Result := RemoveBackslash(Root) + '\bin\64bit\obs64.exe';
end;

function ObsVersionOf(Root: String): String;
var V: String;
begin
  Result := '';
  if GetVersionNumbersString(ObsExeOf(Root), V) then Result := ShortVersion(V);
end;

function CustomMode: Boolean;
begin
  Result := RadioCustom.Checked;
end;

function ObsRoot: String;
begin
  if CustomMode then Result := RemoveBackslash(Trim(CustomEdit.Text))
  else Result := StdObsDir;
end;

function BinDir(Param: String): String;
begin
  if CustomMode then Result := ObsRoot + '\obs-plugins\64bit'
  else Result := ExpandConstant('{commonappdata}\obs-studio\plugins\evotv-playout\bin\64bit');
end;

function DataDir(Param: String): String;
begin
  if CustomMode then Result := ObsRoot + '\data\obs-plugins\evotv-playout'
  else Result := ExpandConstant('{commonappdata}\obs-studio\plugins\evotv-playout\data');
end;

function AppFolder: String;
begin
  // Where the uninstaller and the guide live.
  if CustomMode then Result := ObsRoot + '\obs-plugins\evotv-playout'
  else Result := ExpandConstant('{commonappdata}\obs-studio\plugins\evotv-playout');
end;

// ---------- finding OBS ----------

function TryRoot(Root: String): Boolean;
begin
  Result := (Root <> '') and FileExists(ObsExeOf(Root));
  if Result then StdObsDir := RemoveBackslash(Root);
end;

procedure FindStdObs;
var S: String;
begin
  StdObsDir := '';
  StdObsVer := '';
  if ExpandConstant('{param:FAKENOOBS|0}') = '1' then Exit;
  if RegQueryStringValue(HKLM64, 'SOFTWARE\OBS Studio', '', S) and TryRoot(S) then
  else if RegQueryStringValue(HKLM32, 'SOFTWARE\OBS Studio', '', S) and TryRoot(S) then
  else if RegQueryStringValue(HKLM64, 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\OBS Studio', 'InstallLocation', S) and TryRoot(S) then
  else if RegQueryStringValue(HKLM64, 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\OBS Studio', 'UninstallString', S) and TryRoot(ExtractFileDir(S)) then
  else if TryRoot(ExpandConstant('{commonpf64}\obs-studio')) then
  else if TryRoot(ExpandConstant('{commonpf32}\obs-studio')) then
  else if TryRoot(ExpandConstant('{localappdata}\Programs\obs-studio')) then;
  if StdObsDir <> '' then StdObsVer := ObsVersionOf(StdObsDir);
  Log('OBS standard install: [' + StdObsDir + '] version [' + StdObsVer + ']');
end;

function ObsRunning: Boolean;
var Loc, Svc, Res: Variant;
begin
  Result := False;
  try
    Loc := CreateOleObject('WbemScripting.SWbemLocator');
    Svc := Loc.ConnectServer('.', 'root\CIMV2');
    Res := Svc.ExecQuery('SELECT ProcessId FROM Win32_Process WHERE Name = ''obs64.exe''');
    Result := (not VarIsNull(Res)) and (Res.Count > 0);
  except
    Log('Could not ask Windows whether OBS is running: ' + GetExceptionMessage);
  end;
end;

// ---------- the other prerequisites ----------

function VcAtLeastNeeded(Maj, Min, Bld: Integer): Boolean;
begin
  Result := (Maj > VcMajorNeeded) or ((Maj = VcMajorNeeded) and
    ((Min > VcMinorNeeded) or ((Min = VcMinorNeeded) and (Bld >= VcBuildNeeded))));
end;

function ReadVc(var Desc: String): Boolean;
var Inst, Maj, Min, Bld: Cardinal; Ver, Fake: String; P: Integer;
begin
  Result := False;
  Desc := 'not installed';
  Fake := ExpandConstant('{param:FAKEVC|}');
  if Fake <> '' then
  begin
    // e.g. 14.40.33810 (test switch)
    Desc := Fake;
    Maj := StrToIntDef(Copy(Fake, 1, Pos('.', Fake) - 1), 0);
    Delete(Fake, 1, Pos('.', Fake));
    P := Pos('.', Fake);
    if P = 0 then begin Min := StrToIntDef(Fake, 0); Bld := 0; end
    else begin Min := StrToIntDef(Copy(Fake, 1, P - 1), 0); Bld := StrToIntDef(Copy(Fake, P + 1, 20), 0); end;
    Result := VcAtLeastNeeded(Maj, Min, Bld);
    Exit;
  end;
  if RegQueryDWordValue(HKLM64, VcKey, 'Installed', Inst) and (Inst = 1) and
     RegQueryDWordValue(HKLM64, VcKey, 'Major', Maj) and
     RegQueryDWordValue(HKLM64, VcKey, 'Minor', Min) and
     RegQueryDWordValue(HKLM64, VcKey, 'Bld', Bld) then
  begin
    if not RegQueryStringValue(HKLM64, VcKey, 'Version', Ver) then Ver := IntToStr(Maj) + '.' + IntToStr(Min) + '.' + IntToStr(Bld);
    if (Length(Ver) > 0) and (Ver[1] = 'v') then Delete(Ver, 1, 1);
    Desc := Ver;
    Result := VcAtLeastNeeded(Maj, Min, Bld);
  end;
end;

function MediaFoundationMissing: Boolean;
begin
  if ExpandConstant('{param:FAKENOMF|0}') = '1' then begin Result := True; Exit; end;
  Result := not (FileExists(ExpandConstant('{sys}\mfplat.dll')) and FileExists(ExpandConstant('{sys}\mfreadwrite.dll')));
end;

function OsLine: String;
var V: TWindowsVersion;
begin
  GetWindowsVersionEx(V);
  if V.Major >= 10 then
  begin
    if V.Build >= 22000 then Result := 'Windows 11' else Result := 'Windows 10';
    Result := Result + ' 64-bit, build ' + IntToStr(V.Build);
  end else Result := 'Windows ' + IntToStr(V.Major) + '.' + IntToStr(V.Minor);
end;

function RunChecks: String;
var
  NL, Ver, Warn: String;
  Ok: Boolean;
begin
  NL := #13#10;
  Result := '';

  Result := Result + 'Windows' + NL + '   OK. ' + OsLine + '.' + NL + NL;

  Result := Result + 'OBS Studio' + NL;
  Ver := ObsVersionOf(ObsRoot);
  if ObsRoot = '' then
    Result := Result + '   NEEDS ACTION. OBS Studio was not found on this PC. Install it from obsproject.com/download (Setup does not download it), or go back and choose another OBS folder. You can also finish Setup first and install OBS afterwards.' + NL + NL
  else if Ver = '' then
    Result := Result + '   NEEDS ACTION. There is no OBS Studio in "' + ObsRoot + '". Go back and choose the folder that holds bin\64bit\obs64.exe.' + NL + NL
  else if VersionMajor(Ver) < 30 then
    Result := Result + '   WARNING. OBS ' + Ver + ' at ' + ObsRoot + ' is older than 30. Update OBS from obsproject.com before using the plugin.' + NL + NL
  else
    Result := Result + '   OK. OBS ' + Ver + ' at ' + ObsRoot + '.' + NL + NL;

  Result := Result + 'OBS is closed' + NL;
  if ObsRunning then
    Result := Result + '   NEEDS ACTION. OBS is running. Close OBS (also from the tray, near the clock), then press Check again.' + NL + NL
  else
    Result := Result + '   OK. OBS is not running.' + NL + NL;

  Result := Result + 'Microsoft Visual C++ runtime (x64)' + NL;
  Ok := ReadVc(VcInstalledDesc);
  VcNeedsInstall := not Ok;
  if Ok then
    Result := Result + '   OK. Installed ' + VcInstalledDesc + ', the plugin needs {#VcMajor}.{#VcMinor}.{#VcBuild} or newer.' + NL + NL
  else
    Result := Result + '   Will be installed. This PC has: ' + VcInstalledDesc + '. The plugin needs {#VcMajor}.{#VcMinor}.{#VcBuild} or newer. Setup will install Microsoft''s {#VcRedistVersion} runtime quietly (about a minute). Windows may ask for a restart afterwards.' + NL + NL;

  Result := Result + 'Windows Media Foundation (reads the length of video files)' + NL;
  MfMissing := MediaFoundationMissing;
  if MfMissing then
    Result := Result + '   NEEDS ACTION. mfplat.dll or mfreadwrite.dll is missing. This is a Windows N or KN edition. The plugin will not load until you add the Media Feature Pack: Windows Settings > Apps > Optional features > View features > search "Media Feature Pack" > Install, then restart Windows. You can finish Setup first and do this afterwards.' + NL
  else
    Result := Result + '   OK. Media Foundation is present.' + NL;
end;

procedure RefreshChecks;
begin
  CheckMemo.Text := RunChecks;
  Log('System check:' + #13#10 + CheckMemo.Text);
end;

// ---------- wizard pages ----------

procedure OpenObsDownload(Sender: TObject);
var Code: Integer;
begin
  ShellExec('open', ObsDownloadUrl, '', '', SW_SHOWNORMAL, ewNoWait, Code);
end;

procedure UpdateObsPage;
var Ver, T: String;
begin
  // standard
  if StdObsDir = '' then
    StdInfo.Caption := 'OBS Studio was not found on this PC. Install OBS Studio first (the button below opens the official download page), or choose another OBS folder.'
  else
  begin
    T := 'Found OBS Studio ' + StdObsVer + ' in ' + StdObsDir + '.' + #13#10 +
         'The plugin goes to C:\ProgramData\obs-studio\plugins\evotv-playout, which OBS 32 and 33 both read.';
    if VersionMajor(StdObsVer) < 30 then T := T + #13#10 + 'This OBS is older than 30. Update OBS first.';
    StdInfo.Caption := T;
  end;
  // custom
  CustomEdit.Enabled := CustomMode;
  BrowseBtn.Enabled := CustomMode;
  if not CustomMode then CustomInfo.Caption := ''
  else begin
    Ver := ObsVersionOf(CustomEdit.Text);
    if Trim(CustomEdit.Text) = '' then CustomInfo.Caption := 'Choose the folder that holds bin\64bit\obs64.exe.'
    else if Ver = '' then CustomInfo.Caption := 'There is no OBS here (bin\64bit\obs64.exe was not found).'
    else CustomInfo.Caption := 'Found OBS Studio ' + Ver + '. The plugin goes to its obs-plugins and data folders.';
  end;
  DownloadBtn.Visible := (StdObsDir = '') or (VersionMajor(StdObsVer) < 30);
end;

procedure ObsRadioClick(Sender: TObject);
begin
  UpdateObsPage;
end;

procedure ObsEditChange(Sender: TObject);
begin
  UpdateObsPage;
end;

procedure BrowseObs(Sender: TObject);
var D: String;
begin
  D := CustomEdit.Text;
  if BrowseForFolder('Choose the OBS Studio folder (the one that holds bin\64bit\obs64.exe).', D, False) then
    CustomEdit.Text := D;
end;

procedure RecheckClick(Sender: TObject);
begin
  RefreshChecks;
end;

procedure InitializeWizard;
begin
  FindStdObs;

  ObsPage := CreateCustomPage(wpInfoBefore, 'Where is OBS Studio?', 'Choose the OBS Studio that will load the plugin.');

  RadioStd := TNewRadioButton.Create(ObsPage);
  RadioStd.Parent := ObsPage.Surface;
  RadioStd.Left := 0;
  RadioStd.Top := ScaleY(0);
  RadioStd.Width := ObsPage.SurfaceWidth;
  RadioStd.Height := ScaleY(20);
  RadioStd.Caption := 'The OBS Studio installed on this PC (recommended)';
  RadioStd.OnClick := @ObsRadioClick;

  StdInfo := TNewStaticText.Create(ObsPage);
  StdInfo.Parent := ObsPage.Surface;
  StdInfo.Left := ScaleX(18);
  StdInfo.Top := RadioStd.Top + RadioStd.Height + ScaleY(2);
  StdInfo.Width := ObsPage.SurfaceWidth - ScaleX(18);
  StdInfo.AutoSize := False;
  StdInfo.WordWrap := True;
  StdInfo.Height := ScaleY(48);

  DownloadBtn := TNewButton.Create(ObsPage);
  DownloadBtn.Parent := ObsPage.Surface;
  DownloadBtn.Left := ScaleX(18);
  DownloadBtn.Top := StdInfo.Top + StdInfo.Height + ScaleY(2);
  DownloadBtn.Width := ScaleX(190);
  DownloadBtn.Height := ScaleY(23);
  DownloadBtn.Caption := 'Open the OBS download page';
  DownloadBtn.OnClick := @OpenObsDownload;

  RadioCustom := TNewRadioButton.Create(ObsPage);
  RadioCustom.Parent := ObsPage.Surface;
  RadioCustom.Left := 0;
  RadioCustom.Top := DownloadBtn.Top + DownloadBtn.Height + ScaleY(16);
  RadioCustom.Width := ObsPage.SurfaceWidth;
  RadioCustom.Height := ScaleY(20);
  RadioCustom.Caption := 'Another OBS folder (for example a portable copy)';
  RadioCustom.OnClick := @ObsRadioClick;

  CustomEdit := TNewEdit.Create(ObsPage);
  CustomEdit.Parent := ObsPage.Surface;
  CustomEdit.Left := ScaleX(18);
  CustomEdit.Top := RadioCustom.Top + RadioCustom.Height + ScaleY(4);
  CustomEdit.Width := ObsPage.SurfaceWidth - ScaleX(18) - ScaleX(86);
  CustomEdit.OnChange := @ObsEditChange;

  BrowseBtn := TNewButton.Create(ObsPage);
  BrowseBtn.Parent := ObsPage.Surface;
  BrowseBtn.Left := CustomEdit.Left + CustomEdit.Width + ScaleX(6);
  BrowseBtn.Top := CustomEdit.Top - ScaleY(1);
  BrowseBtn.Width := ScaleX(80);
  BrowseBtn.Height := ScaleY(23);
  BrowseBtn.Caption := 'Browse...';
  BrowseBtn.OnClick := @BrowseObs;

  CustomInfo := TNewStaticText.Create(ObsPage);
  CustomInfo.Parent := ObsPage.Surface;
  CustomInfo.Left := ScaleX(18);
  CustomInfo.Top := CustomEdit.Top + CustomEdit.Height + ScaleY(6);
  CustomInfo.Width := ObsPage.SurfaceWidth - ScaleX(18);
  CustomInfo.AutoSize := False;
  CustomInfo.WordWrap := True;
  CustomInfo.Height := ScaleY(32);

  // Standard when OBS was found, otherwise let the operator pick the folder or go on anyway.
  RadioStd.Checked := True;
  UpdateObsPage;

  CheckPage := CreateCustomPage(ObsPage.ID, 'Checking this PC', 'Setup looks at what the plugin needs. Nothing is changed yet.');
  CheckMemo := TNewMemo.Create(CheckPage);
  CheckMemo.Parent := CheckPage.Surface;
  CheckMemo.Left := 0;
  CheckMemo.Top := 0;
  CheckMemo.Width := CheckPage.SurfaceWidth;
  CheckMemo.Height := CheckPage.SurfaceHeight - ScaleY(32);
  CheckMemo.ReadOnly := True;
  CheckMemo.ScrollBars := ssVertical;
  CheckMemo.WordWrap := True;

  RecheckBtn := TNewButton.Create(CheckPage);
  RecheckBtn.Parent := CheckPage.Surface;
  RecheckBtn.Left := 0;
  RecheckBtn.Top := CheckMemo.Top + CheckMemo.Height + ScaleY(6);
  RecheckBtn.Width := ScaleX(110);
  RecheckBtn.Height := ScaleY(23);
  RecheckBtn.Caption := 'Check again';
  RecheckBtn.OnClick := @RecheckClick;

  // Command line (also for a silent install): /OBSDIR="D:\OBS" picks another OBS folder.
  if ExpandConstant('{param:OBSDIR|}') <> '' then
  begin
    CustomEdit.Text := ExpandConstant('{param:OBSDIR|}');
    RadioCustom.Checked := True;
    UpdateObsPage;
  end;
  CheckMemo.Text := RunChecks; // also sets VcNeedsInstall and MfMissing for a silent install
  WizardForm.DirEdit.Text := AppFolder;
end;

procedure CurPageChanged(CurPageID: Integer);
var FinText: String;
begin
  if CurPageID = CheckPage.ID then RefreshChecks;

  if CurPageID = wpFinished then
  begin
    FinText :=
      'The plugin is in place and your schedule and settings were left alone.' + #13#10 + #13#10 +
      'What to do now:' + #13#10 +
      '1. Open OBS Studio. In the menu choose Docks > EVO TV Playout. The dock stays after that.' + #13#10 +
      '2. In the dock press Settings. Choose the Filler video, then under Send to websites press Add, type the website address, paste the playout key (created in the EVO TV admin under Streams > Playout keys) and press Test connection.' + #13#10 +
      '3. In OBS, Scene Transitions: set the transition to Cut. Leave Studio Mode off unless you need it.' + #13#10 +
      '4. In Windows, Settings > Time & language > Date & time: turn on Set time automatically and pick the Lagos time zone, which Windows calls (UTC+01:00) West Central Africa.' + #13#10 +
      '5. Optional: in the dock Settings tick Open OBS when Windows starts.' + #13#10;
    if VcRestart then
      FinText := FinText + #13#10 + 'Restart Windows once before opening OBS: the Microsoft runtime asked for it.' + #13#10;
    if MfMissing then
      FinText := FinText + #13#10 + 'Before the plugin can load, add the Windows Media Feature Pack (Settings > Apps > Optional features), then restart Windows.' + #13#10;
    // The next steps need the whole page: hide the picture and use the full width.
    WizardForm.WizardBitmapImage.Visible := False;
    WizardForm.WizardBitmapImage2.Visible := False;
    WizardForm.FinishedHeadingLabel.Left := ScaleX(20);
    WizardForm.FinishedHeadingLabel.Width := WizardForm.FinishedPage.ClientWidth - ScaleX(40);
    WizardForm.FinishedLabel.AutoSize := False;
    WizardForm.FinishedLabel.WordWrap := True;
    WizardForm.FinishedLabel.Left := ScaleX(20);
    WizardForm.FinishedLabel.Width := WizardForm.FinishedPage.ClientWidth - ScaleX(40);
    WizardForm.FinishedLabel.Height := WizardForm.FinishedPage.ClientHeight - WizardForm.FinishedLabel.Top - ScaleY(46);
    WizardForm.FinishedLabel.Caption := FinText;
    WizardForm.RunList.Left := ScaleX(20);
    WizardForm.RunList.Width := WizardForm.FinishedPage.ClientWidth - ScaleX(40);
    WizardForm.RunList.Top := WizardForm.FinishedLabel.Top + WizardForm.FinishedLabel.Height + ScaleY(4);
    WizardForm.RunList.Height := ScaleY(30);
  end;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var Ver: String; R: Integer;
begin
  Result := True;
  if WizardSilent then Exit; // a silent install has nobody to answer: PrepareToInstall refuses when OBS runs

  if CurPageID = ObsPage.ID then
  begin
    if CustomMode then
    begin
      Ver := ObsVersionOf(ObsRoot);
      if Ver = '' then
      begin
        MsgBox('There is no OBS Studio in "' + ObsRoot + '". Choose the folder that holds bin\64bit\obs64.exe, or go back and pick the OBS installed on this PC.', mbError, MB_OK);
        Result := False;
        Exit;
      end;
    end
    else
    begin
      Ver := StdObsVer;
      if StdObsDir = '' then
      begin
        R := MsgBox('OBS Studio was not found on this PC.' + #13#10 + #13#10 +
          'Install OBS Studio first (Setup does not download it for you; the button on this page opens the official page), or choose another OBS folder.' + #13#10 + #13#10 +
          'Install the plugin anyway? Say Yes only if you will install OBS Studio afterwards.', mbConfirmation, MB_YESNO or MB_DEFBUTTON2);
        Result := (R = IDYES);
        Exit;
      end;
    end;
    if VersionMajor(Ver) < 30 then
    begin
      R := MsgBox('This is OBS Studio ' + Ver + '. The plugin is made for OBS 32 and 33 and needs at least OBS 30.' + #13#10 + #13#10 +
        'Update OBS from obsproject.com first. Install the plugin anyway?', mbConfirmation, MB_YESNO or MB_DEFBUTTON2);
      Result := (R = IDYES);
      Exit;
    end;
    // {app} follows the choice (the uninstaller and the guide live there)
    WizardForm.DirEdit.Text := AppFolder;
  end;

  if CurPageID = CheckPage.ID then
  begin
    RefreshChecks;
    while ObsRunning do
    begin
      if MsgBox('OBS Studio is running, and a running OBS keeps the plugin file locked.' + #13#10 + #13#10 +
                'Close OBS (also the small icon near the clock), then press Retry.', mbError, MB_RETRYCANCEL) = IDCANCEL then
      begin
        RefreshChecks;
        Result := False;
        Exit;
      end;
    end;
    RefreshChecks;
    if MfMissing then
    begin
      R := MsgBox('Windows Media Foundation is missing (a Windows N or KN edition).' + #13#10 + #13#10 +
        'The plugin will not load until you add the Media Feature Pack: Windows Settings > Apps > Optional features > View features > Media Feature Pack, then restart Windows.' + #13#10 + #13#10 +
        'Continue the installation now and add the pack afterwards?', mbConfirmation, MB_YESNO or MB_DEFBUTTON2);
      Result := (R = IDYES);
    end;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  WizardForm.DirEdit.Text := AppFolder; // {app}: where the uninstaller and the guide go
  if ObsRunning then
    Result := 'OBS Studio is running. Close OBS (also the small icon near the clock), then run Setup again.';
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
var S, Ver: String;
begin
  Ver := ObsVersionOf(ObsRoot);
  if ObsRoot = '' then
    S := 'OBS Studio:' + NewLine + Space + 'not found. Install it before you open the plugin (obsproject.com/download).' + NewLine + NewLine
  else
    S := 'OBS Studio:' + NewLine + Space + ObsRoot + ' (version ' + Ver + ')' + NewLine + NewLine;
  S := S + 'The plugin goes to:' + NewLine + Space + BinDir('') + '\evotv-playout.dll' + NewLine + Space + DataDir('') + NewLine + NewLine;
  S := S + 'Microsoft Visual C++ runtime:' + NewLine;
  if VcNeedsInstall then
    S := S + Space + 'will be installed (' + VcInstalledDesc + ' is older than {#VcMajor}.{#VcMinor}.{#VcBuild})' + NewLine + NewLine
  else
    S := S + Space + 'already installed (' + VcInstalledDesc + '), nothing to add' + NewLine + NewLine;
  S := S + 'Your schedule and settings:' + NewLine + Space + 'not touched. An update keeps them.' + NewLine + NewLine;
  S := S + 'Install guide and uninstaller:' + NewLine + Space + AppFolder + NewLine + Space + 'and in the Start menu, EVO TV Playout.';
  Result := S;
end;

// ---------- installing ----------

procedure CurStepChanged(CurStep: TSetupStep);
var Rc: Integer; Exe, Ok: String; Dry: Boolean; Desc: String;
begin
  if (CurStep = ssInstall) and VcNeedsInstall then
  begin
    Dry := ExpandConstant('{param:DRYRUN|0}') = '1';
    WizardForm.StatusLabel.Caption := 'Installing the Microsoft Visual C++ runtime (about a minute)...';
    if Dry then
    begin
      Log('DRY RUN: would run "' + ExpandConstant('{tmp}\vc_redist.x64.exe') + '" /install /quiet /norestart');
    end
    else
    begin
      ExtractTemporaryFile('vc_redist.x64.exe');
      Exe := ExpandConstant('{tmp}\vc_redist.x64.exe');
      if Exec(Exe, '/install /quiet /norestart', '', SW_HIDE, ewWaitUntilTerminated, Rc) then
      begin
        Log('vc_redist exit code ' + IntToStr(Rc));
        // 0 done, 3010 and 1641 done but restart wanted, 1638 a newer one is already there
        if (Rc = 3010) or (Rc = 1641) then VcRestart := True
        else if (Rc <> 0) and (Rc <> 1638) then
          SuppressibleMsgBox('The Microsoft Visual C++ runtime did not install (code ' + IntToStr(Rc) + ').' + #13#10 + #13#10 +
                 'The plugin is still copied. Before opening OBS, run vc_redist.x64.exe from the Manual install\Prerequisites folder of the download, then restart Windows.', mbError, MB_OK, IDOK);
      end
      else
        SuppressibleMsgBox('Setup could not start the Microsoft Visual C++ installer. Run vc_redist.x64.exe from the Manual install\Prerequisites folder of the download, then restart Windows.', mbError, MB_OK, IDOK);
    end;
  end;
end;

// ---------- uninstalling ----------

function InitializeUninstall: Boolean;
begin
  Result := True;
  while ObsRunning do
  begin
    if SuppressibleMsgBox('OBS Studio is running and holds the plugin file.' + #13#10 + #13#10 + 'Close OBS (also the small icon near the clock), then press Retry.', mbError, MB_RETRYCANCEL, IDCANCEL) = IDCANCEL then
    begin
      Result := False;
      Exit;
    end;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  App, Root, Cfg1, Cfg2, Where: String;
  Has1, Has2: Boolean;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    App := RemoveBackslash(ExpandConstant('{app}'));
    Cfg1 := ExpandConstant('{userappdata}\obs-studio\plugin_config\evotv-playout');
    Cfg2 := '';
    if CompareText(Copy(App, Length(App) - 25, 26), '\obs-plugins\evotv-playout') = 0 then
    begin
      Root := ExtractFileDir(ExtractFileDir(App));
      Cfg2 := Root + '\config\obs-studio\plugin_config\evotv-playout';
    end;
    Has1 := DirExists(Cfg1);
    Has2 := (Cfg2 <> '') and DirExists(Cfg2);
    if Has1 or Has2 then
    begin
      // Yes (keep) is the default button.
      Where := '';
      if Has1 then Where := Where + Cfg1 + #13#10;
      if Has2 then Where := Where + Cfg2 + #13#10;
      if SuppressibleMsgBox('The plugin files are removed.' + #13#10 + #13#10 +
                'Keep your EVO TV schedule and settings? They are in:' + #13#10 + Where + #13#10 +
                'Yes keeps them, so a later install picks up where you left off. No deletes them for good.', mbConfirmation, MB_YESNO, IDYES) = IDNO then
      begin
        if Has1 then DelTree(Cfg1, True, True, True);
        if Has2 then DelTree(Cfg2, True, True, True);
      end;
    end;
  end;
end;
