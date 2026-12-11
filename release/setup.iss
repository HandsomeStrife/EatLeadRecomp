; EatLeadSetup.exe: per-user installer for the Eat Lead PC port (Inno Setup 6.7).
; Built by release/release.ps1, which passes /DAppVersion=... /DStageDir=... /DOutputDir=...
;
; Next, Next, done: no admin rights (installs under %LOCALAPPDATA%\Programs), a desktop shortcut
; ticked by default, and "Start Eat Lead" at the end, which opens the game's own install wizard.
; The VC++ runtime DLLs are already in the staged folder (app-local), so nothing else is installed.

#ifndef AppVersion
  #error Pass /DAppVersion=x.y.z (release.ps1 does)
#endif
#ifndef StageDir
  #error Pass /DStageDir=<staged program folder>
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif

[Setup]
; Never change AppId: installing a newer EatLeadSetup.exe over an older one upgrades in place.
AppId={{B6C1F0E2-6E4B-4E0D-9C3A-5E7A1D2C8F41}
AppName=Eat Lead PC port
AppVersion={#AppVersion}
AppVerName=Eat Lead PC port {#AppVersion}
AppPublisher=EatLeadRecomp contributors
AppPublisherURL=https://github.com/HandsomeStrife/EatLeadRecomp
AppSupportURL=https://github.com/HandsomeStrife/EatLeadRecomp/blob/main/PLAYTEST.md
AppUpdatesURL=https://github.com/HandsomeStrife/EatLeadRecomp/releases
VersionInfoVersion={#Copy(AppVersion, 1, Pos("-", AppVersion + "-") - 1)}
DefaultDirName={localappdata}\Programs\EatLeadRecomp
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=yes
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 1909 or newer (the preflight check explains why if it isn't).
MinVersion=10.0.18363
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename=EatLeadSetup
UninstallDisplayName=Eat Lead PC port
UninstallDisplayIcon={app}\eatlead.exe
; The app icon (release/icon) is in eatlead.exe, so the shortcuts and the uninstall entry show it,
; and an update that replaces the exe keeps them right.
SetupIconFile=icon\eatlead.ico
CloseApplications=yes
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
WelcomeLabel2=This will install the Eat Lead PC port on your computer.%n%nYou'll also need a copy of your own Xbox 360 disc of Eat Lead as an .iso file. The game asks for it when it first starts.

[Tasks]
Name: "desktopicon"; Description: "Put a shortcut on my desktop"

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion; Excludes: "portable.txt"

[Icons]
Name: "{autoprograms}\Eat Lead"; Filename: "{app}\eatlead.exe"; WorkingDir: "{app}"
Name: "{autodesktop}\Eat Lead"; Filename: "{app}\eatlead.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\eatlead.exe"; WorkingDir: "{app}"; Description: "Start Eat Lead and set up the game"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; The updater's downloads and the previous version kept for rollback.
Type: filesandordirs; Name: "{app}\.update"
; Program files an update added after this setup ran (they aren't in the uninstall log).
Type: files; Name: "{app}\*.dll"
Type: files; Name: "{app}\eatlead.exe"

[Code]
// After uninstalling, offer to remove the game files the install wizard copied and, separately,
// the player's saves and settings (default: keep them). Every save slot is under {userappdata}:
// user\ and user-slots\ (port/launcher/core/save_slots.h), so No keeps them all.

function ReadInstallValue(const Key: String): String;
var
  Lines: TArrayOfString;
  I, P: Integer;
  Line: String;
begin
  Result := '';
  if not LoadStringsFromFile(ExpandConstant('{userappdata}\EatLeadRecomp\install.toml'), Lines) then Exit;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    Line := Trim(Lines[I]);
    if Pos(Key + ' = ', Line) = 1 then begin
      Result := Copy(Line, Length(Key) + 4, MaxInt);
      // TOML single-quoted string.
      P := Length(Result);
      if (P >= 2) and (Result[1] = '''') and (Result[P] = '''') then
        Result := Copy(Result, 2, P - 2);
      Exit;
    end;
  end;
end;

// What to tell the player when "eatlead.exe --delete-game-files" didn't delete everything. They
// said yes to deleting the game files, so this is never silent. Exit codes: port/launcher/core/uninstall.h.
function GameFilesNotDeletedMessage(Started: Boolean; Code: Integer; const GamePath: String): String;
begin
  if not Started then
    Result := 'The game files couldn''t be deleted, because the game couldn''t be started to do it (' +
              SysErrorMessage(Code) + ').'
  else
    case Code of
      10: Result := 'The game files weren''t deleted: the game no longer has a record of where it installed them.';
      11: Result := 'The game files weren''t deleted: they are your own folder or disc image, not a copy the game made, ' +
                    'so they are yours to keep.';
      12: Result := 'Nothing was deleted: that folder doesn''t look like one the game installed, and it may hold other things.';
      13: Result := 'Some of the game files couldn''t be deleted, probably because another program is using them.';
    else
      Result := 'The game files may not all have been deleted (error ' + IntToStr(Code) + ').';
    end;
  Result := Result + #13#10#13#10 + 'They are still in:' + #13#10 + GamePath;
  // Not for the player's own copy (11): nothing suggests deleting what they made themselves.
  if (not Started) or (Code <> 11) then
    Result := Result + #13#10#13#10 +
              'You can delete them yourself. Only delete the Eat Lead files if that folder also holds other things.';
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  GamePath: String;
  ResultCode: Integer;
  Started: Boolean;
begin
  if CurUninstallStep = usUninstall then begin
    // Before the program files go: the game itself deletes only the files its install wizard
    // copied (it knows the list), never the folder they're in or anything else there. The folder
    // may be one like D:\Games that also holds other things.
    GamePath := ReadInstallValue('game_path');
    if (not UninstallSilent) and (ReadInstallValue('kind') = 'copy') and (GamePath <> '') and
       FileExists(ExpandConstant('{app}\eatlead.exe')) then begin
      if MsgBox('Also delete the Eat Lead game files (about 6 GB) in this folder?' + #13#10#13#10 +
                GamePath + #13#10#13#10 +
                'Only the files the game installed there are removed. Anything else in that folder is kept.',
                mbConfirmation, MB_YESNO) = IDYES then begin
        Started := Exec(ExpandConstant('{app}\eatlead.exe'), '--delete-game-files', ExpandConstant('{app}'),
                        SW_HIDE, ewWaitUntilTerminated, ResultCode);
        if (not Started) or (ResultCode <> 0) then
          MsgBox(GameFilesNotDeletedMessage(Started, ResultCode, GamePath), mbInformation, MB_OK);
      end;
    end;
  end;
  if CurUninstallStep <> usPostUninstall then Exit;
  // The shader cache is disposable (the next install prepares it again), so it always goes.
  DelTree(ExpandConstant('{localappdata}\EatLeadRecomp\cache'), True, True, True);
  // The game's icon, made from the player's disc for the shortcuts this uninstall just removed
  // (notes/app-icon.md), goes whatever they answer below.
  DeleteFile(ExpandConstant('{localappdata}\EatLeadRecomp\title.ico'));
  DeleteFile(ExpandConstant('{localappdata}\EatLeadRecomp\title.ico.tmp'));
  if not UninstallSilent then begin
    if MsgBox('Also delete your saves (every save slot) and settings?' + #13#10#13#10 +
              'Choose No to keep them for next time.', mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then begin
      DelTree(ExpandConstant('{userappdata}\EatLeadRecomp'), True, True, True);
      DelTree(ExpandConstant('{localappdata}\EatLeadRecomp'), True, True, True);
    end;
  end;
  // The program folder goes only if it's empty (the game files may have been kept inside it).
  RemoveDir(ExpandConstant('{app}'));
end;
