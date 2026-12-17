; swos.iss -- Inno Setup script for the Windows installer, dist\SWOS-Setup.exe.
;
; It packages a STAGED directory (dist\windows) rather than bin\ itself.
; bin\ is the shared data directory for every target in this tree: it holds the
; Linux ELFs, the m68k SWOS2, the WASM bundle, 24 MB of test careers in save\,
; the release zips, FS-UAE .uaem sidecars and SWOS.log. Sweeping it with a
; wildcard would ship all of that. scripts\build_installer.sh copies exactly the
; runtime set into dist\windows first -- one reviewable list, in one place --
; and this script sweeps the stage.
;
;     scripts/build_installer.sh                 stage + compile (the normal way)
;     "C:\Program Files\Inno Setup 7\ISCC.exe" packaging\windows\swos.iss
;
; Running ISCC by hand packages WHATEVER WAS LAST STAGED, so a rebuilt SWOS.exe
; that has not been re-staged is silently left out of an installer that looks new.
; Use the script.
;
; Saves are neither installed nor uninstalled: the game keeps them under
; %USERPROFILE%\Documents\SWOS (swos_io.c), so reinstalling never costs a player
; their career and uninstalling leaves it for next time.

; Overridable from the command line with ISCC /DAppVersion=1.0.1 -- that is how
; scripts/build_installer.sh --version works.
#ifndef AppVersion
  #define AppVersion   "1.0.0"
#endif

; The project's identity: scripts/build_installer.sh passes a fork's from include/project_identity.h
; (PROJECT_NAME, PROJECT_URL, PROJECT_SETUP_PROGRAM and, when the header has them, PROJECT_PUBLISHER and
; PROJECT_WIN_APPID: docs/FORKING.md), so a fork's installer is its own without editing this file.
#ifndef AppName
  #define AppName      "OpenSWOS"
#endif
#ifndef AppPublisher
  #define AppPublisher "Baker76"
#endif
#define AppExeName     "SWOS.exe"
; The data setup: OpenSWOS ships none of the original game's data, and this makes
; it from the player's own copy (tools/swosdata). Run when the install finishes.
; Its name is the one the game looks for beside it (src/assets_check.c: PROJECT_SETUP_PROGRAM).
#ifndef SetupExeName
  #define SetupExeName "openswos-setup.exe"
#endif
#define SetupName      AppName + " Setup"
; SWOS United's DLC Manager: SWOS 2020's DLC catalogue, installed as mods in the player's folder.
#define DlcManagerName     "SWOS United DLC Manager"
#define DlcManagerExeName  "swos-dlc-manager.exe"
#ifndef AppURL
  #define AppURL       "https://github.com/benbaker76/OpenSWOS"
#endif
; Never reuse a GUID for another product -- it is what tells Windows an install is an
; upgrade rather than a second copy. OpenSWOS's below; a fork's from its header.
#ifndef AppIdGuid
  #define AppIdGuid    "5E12A462-389E-5F60-9DC6-54B753E848D0"
#endif
; Program Files\<this>: the publisher's folder, then the program's -- unless they are one name.
#if AppPublisher == AppName
  #define InstallSubdir AppName
#else
  #define InstallSubdir AppPublisher + "\" + AppName
#endif

; Relative to THIS file. Inno resolves relative paths against the script's
; directory, not the current one, so these hold wherever ISCC is invoked from.
; dist\windows is the staging tree build_installer.sh fills; dist\ itself is
; where every release artifact lands, so the installer sits beside the zips.
#define StageDir       "..\..\dist\windows"
#define RootDir        "..\.."
#define OutputDir      "..\..\dist"

[Setup]
AppId={{{#AppIdGuid}}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}
AppUpdatesURL={#AppURL}
DefaultDirName={autopf}\{#InstallSubdir}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\{#AppExeName}
UninstallDisplayName={#AppName} {#AppVersion}
; Windows 10 or later: the game's Cygwin (3.5+) dropped 7 and 8, and the setup window's
; Slint is Rust, whose programs need 10. On 7 the setup crashed at start (0xc0000005);
; this makes the installer say so instead.
MinVersion=10.0
OutputDir={#OutputDir}
OutputBaseFilename=SWOS-Setup
SetupIconFile={#RootDir}\SWOS.ico
WizardStyle=modern
; The two wizard graphics, in this directory. Inno wants BMP, not PNG, and
; scales them to the wizard's DPI:
;   WizardImage.bmp        164 x 314 -- the tall banner down the left of the
;                                       welcome and finished pages
;   WizardSmallImage.bmp    55 x  58 -- the badge in the top-right of every
;                                       other page
; Both 24-bit uncompressed, each at 100% and the larger DPI steps, from which Inno
; picks the nearest: the menus' purple picture down the left, SWOS United's logo at
; the top right. scripts/make_wizard_images.py makes all of them.
WizardImageFile=WizardImage.bmp,WizardImage125.bmp,WizardImage150.bmp,WizardImage175.bmp,WizardImage200.bmp,WizardImage250.bmp
WizardSmallImageFile=WizardSmallImage.bmp,WizardSmallImage125.bmp,WizardSmallImage150.bmp,WizardSmallImage175.bmp,WizardSmallImage200.bmp,WizardSmallImage250.bmp
; ~50 MB staged, and most of it is highly compressible: bin\data_json is 20 MB
; of JSON and the grafs tiers are raw indexed pixels. Unlike a project shipping
; PNG/OGG, max pays for itself here -- it is the difference between a download a
; tester waits on and one they do not.
Compression=lzma2/max
SolidCompression=yes
; bin\SWOS.exe is PE32+ x86-64. There is no 32-bit Windows build in this tree.
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Per user, no elevation (2026-12-08; admin and Program Files before): {autopf} is then the
; user's own programs folder (%LocalAppData%\Programs). The game updates itself
; (src/united_update.c, docs/UPDATES.md) and has to be able to write its own folder -- under
; Program Files it cannot. No choice of "for all users": that copy could never update.
; Saves and settings are per-user either way.
PrivilegesRequired=lowest

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; One sweep of the stage. recursesubdirs picks up data\, grafs*\, sound\ and
; data_json\; SWOS.exe and the two Cygwin DLLs beside it come along as ordinary
; files. See scripts/build_installer.sh for what the stage contains and why.
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{group}\{#SetupName}"; Filename: "{app}\{#SetupExeName}"
; SWOS United's DLC Manager (scripts/build_dlc_manager.sh), when the stage has it.
#if FileExists(AddBackslash(SourcePath) + StageDir + "\" + DlcManagerExeName)
Name: "{group}\{#DlcManagerName}"; Filename: "{app}\{#DlcManagerExeName}"
#endif
Name: "{group}\{cm:UninstallProgram,{#AppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Run]
; Not the game: without the player's data it has nothing to show. Two boxes on the last page:
;  - the game set up (--headless, tools/swosdata/app/main.cpp App::Headless). A first
;    installation -- none of the game's data there yet -- opens the setup's window: the player's
;    choices (GAME OPTIONS, each preset), then Install. Otherwise the data is made with no window:
;    nothing when it is up to date; an update from the sources the last install used when a
;    part is out of date (an upgrade); else from the copy of the game found where the window
;    looks at its start (GOG, the installed SWOS programs, the CD, Downloads), else on every
;    drive (a small window with Stop). The setup's window opens by itself only when no copy is
;    found, the search is stopped or making the data fails. Waited for,
;    as the player who started the installer (the data goes to THEIR Documents, not the
;    admin's), and not hidden: that window must be able to show.
;  - the setup's whole window, for a player who wants to choose (unticked).
; The automatic pass also starts the game when there is enough to play (so there is no "Launch
; the game" box of Inno's); with the window ticked too, it passes --no-play (HeadlessParams) and the
; window follows it.
Filename: "{app}\{#SetupExeName}"; Parameters: "{code:HeadlessParams}"; Description: "Set up the game: make its data from your copy of Sensible World of Soccer"; StatusMsg: "Setting up the game from your copy of Sensible World of Soccer..."; Flags: postinstall waituntilterminated runasoriginaluser skipifsilent
Filename: "{app}\{#SetupExeName}"; Description: "Open {#SetupName}"; Flags: postinstall nowait runasoriginaluser skipifsilent unchecked

[Code]
// The automatic entry's arguments: --no-play when "Open ... Setup" (the second of the last page's
// boxes) is ticked too -- the window comes next, and the game is played from there.
function HeadlessParams(Param: String): String;
begin
  Result := '--headless';
  if (WizardForm.RunList.Items.Count > 1) and WizardForm.RunList.Checked[1] then
    Result := Result + ' --no-play';
end;

// The wizard to the front when it opens. Started from Explorer it could open BEHIND Explorer's
// window: the install-mode dialog and the elevated restart that follows it (admin, UAC) are a
// second process, which Windows does not let take the foreground by itself. Once the wizard is
// up (a one-shot timer: the window exists and is shown by then) it is made topmost for a moment
// -- that raises it over every normal window even where SetForegroundWindow is refused -- then
// normal again, so it does not stay above everything, and given the focus.
const
  HWND_TOPMOST = -1;
  HWND_NOTOPMOST = -2;
  SWP_NOSIZE = $0001;
  SWP_NOMOVE = $0002;

function SetWindowPos(Wnd: HWND; InsertAfter: NativeInt; X, Y, CX, CY: Integer; Flags: Cardinal): BOOL;
  external 'SetWindowPos@user32.dll stdcall';
function SetForegroundWindow(Wnd: HWND): BOOL;
  external 'SetForegroundWindow@user32.dll stdcall';
function SetTimer(Wnd: HWND; IdEvent: NativeUInt; Elapse: Cardinal; TimerFunc: NativeUInt): NativeUInt;
  external 'SetTimer@user32.dll stdcall';
function KillTimer(Wnd: HWND; IdEvent: NativeUInt): BOOL;
  external 'KillTimer@user32.dll stdcall';

var
  BringUpTimer: NativeUInt;

procedure BringWizardUp(Wnd: HWND; Msg: Cardinal; IdEvent: NativeUInt; Time: Cardinal);
begin
  KillTimer(0, BringUpTimer);
  BringUpTimer := 0;
  SetWindowPos(WizardForm.Handle, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE or SWP_NOSIZE);
  SetWindowPos(WizardForm.Handle, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE or SWP_NOSIZE);
  BringToFrontAndRestore;
  SetForegroundWindow(WizardForm.Handle);
end;

procedure InitializeWizard;
begin
  BringUpTimer := SetTimer(0, 0, 250, CreateCallback(@BringWizardUp));
end;

[InstallDelete]
; The game's own trees are laid down whole each time, as they are removed (UninstallDelete): a file
; an older version had and this one has not would stay and be read -- a mod's old menu file over the
; game's (0.9b's teamimport2020 MY CUSTOM TEAMS copy). The player's own things are in Documents\SWOSU.
Type: filesandordirs; Name: "{app}\data"
Type: filesandordirs; Name: "{app}\data_json"
Type: filesandordirs; Name: "{app}\grafs"
Type: filesandordirs; Name: "{app}\grafs_aga"
Type: filesandordirs; Name: "{app}\grafs_dos"
Type: filesandordirs; Name: "{app}\grafs_2020"
Type: filesandordirs; Name: "{app}\grafs_arcade"
Type: filesandordirs; Name: "{app}\grafs_jag"
Type: filesandordirs; Name: "{app}\sound"
Type: filesandordirs; Name: "{app}\sound_dos"
Type: filesandordirs; Name: "{app}\mods"
Type: filesandordirs; Name: "{app}\setup"
; The classic seasons are laid down whole each time (an upgrade's package may have fewer).
Type: filesandordirs; Name: "{app}\seasons"
; SWOS's own team databases (originals\<slug>\, dist\SWOS-United-Originals.zip): the same.
Type: filesandordirs; Name: "{app}\originals"

[UninstallDelete]
; The data trees are installed wholesale by one wildcard, so remove them
; wholesale -- Inno only tracks files it laid down individually, and a directory
; it did not create by name is left behind with everything in it.
Type: filesandordirs; Name: "{app}\data"
Type: filesandordirs; Name: "{app}\data_json"
Type: filesandordirs; Name: "{app}\grafs"
Type: filesandordirs; Name: "{app}\grafs_aga"
Type: filesandordirs; Name: "{app}\grafs_dos"
Type: filesandordirs; Name: "{app}\grafs_2020"
Type: filesandordirs; Name: "{app}\grafs_arcade"
Type: filesandordirs; Name: "{app}\sound"
Type: filesandordirs; Name: "{app}\sound_dos"
Type: filesandordirs; Name: "{app}\grafs_jag"
Type: filesandordirs; Name: "{app}\mods"
; The classic seasons (SEASON START): seasons\<slug>\, from dist\SWOS-United-Seasons.zip.
Type: filesandordirs; Name: "{app}\seasons"
Type: filesandordirs; Name: "{app}\originals"
Type: filesandordirs; Name: "{app}\setup"
Type: filesandordirs; Name: "{app}\portmaster"
; The game's own updates (src/united_update.c): its list of files, what an update left half
; done, the program before an update, and libraries an update added.
Type: files; Name: "{app}\update.json"
Type: files; Name: "{app}\update.pending.json"
Type: filesandordirs; Name: "{app}\update.tmp"
Type: files; Name: "{app}\*.old"
Type: files; Name: "{app}\*.dll"
