# The game's own updates

SWOS United brings itself up to date: at each start it asks the project's server for the newest
version's list of files, offers a newer one on the main menu (UPDATE NOW / LATER), downloads only
the files that differ, and starts again as the new version. `src/united_update.c` has the details;
this page is how a release is put out.

## What a copy needs

- **`update.json` beside the program.** The installer ships it (`scripts/build_installer.sh` calls
  `scripts/make_update.py` on the staged tree). A copy without it — a developer's tree, a zip
  unpacked by hand — never asks and never updates.
- **A folder it can write.** The installer installs per user (`%LocalAppData%\Programs`), without
  elevation. A copy under Program Files is told that a newer version exists and that its setup
  installs it.
- **A build with HTTPS** (the native netplay builds: Windows, Linux x86_64, and since 2026-12-11
  the Raspberry Pis' `SWOS.aarch64` / `SWOS.armhf`, built with `NETPLAY=1`).

Three kinds of copy, each with its own list -- the platform its `update.json` names:

- **windows:** the installed game (the installer's tree).
- **portable:** `SWOS-portable.zip`'s tree -- Windows, Linux PCs and Raspberry Pis in one folder.
  One list for all of it, whichever of its programs runs; every program at its top and every
  library (`lib/<arch>/` too) is replaced before the game starts again. `userdata/`, the
  player's folder there, is never in it.

- **mac:** the signed, notarized `SWOS.app` (below, "The Mac").

## The Mac

A signed app must never change in place: one changed file and Gatekeeper refuses the whole app.
So the Mac's update is a whole new app, made beside the old one and swapped in:

- **The marker.** `scripts/build_macos.sh` writes `Contents/Resources/update.json` into the app
  BEFORE signing it (`make_update.py APP --platform macos --marker --serial N`): the version and
  the serial, no files -- the list cannot name the signature's own files, which signing makes
  after it. Only a signed, notarized build gets one; an ad-hoc app never updates itself.
- **The list.** After stapling, the finished app is listed with the same serial
  (`make_update.py APP --platform macos --serial N --out dist/update-macos --no-pack`): every
  file, the marker and `Contents/_CodeSignature` among them, and the framework's symbolic links
  as `{"path", "link"}`. The paths start at the app (`Contents/...`). `build_macos.sh` brings its
  new files and `macos.json` into `dist/update`, takes `windows.json`'s notes, and makes
  `update.zip` again (every `.gz` packed there, every list's `gz` from them).
- **In the game.** The app hashes its own files against the server's `macos.json` and downloads
  what differs into `<folder>/.<App>.update/files/`, beside the app. Then, on a thread: the old
  app cloned there (APFS: no space but for what changes), the new files, links and modes put in,
  what the list does not name removed, the quarantine mark taken off; the new app checked as
  `codesign --verify --deep --strict` (signed by the running app's own team) and as Gatekeeper
  (`spctl -a -t exec`: notarized); then the two swapped in one rename and the game started again.
  The next start removes `.<App>.update/` with the old app in it. A failure at any step leaves
  the app as it was.
- **Where it cannot.** An app run from its DMG, one Gatekeeper moved away (App Translocation:
  it was opened where it was downloaded, never moved), or one in a folder the user cannot write
  (`/Applications` for a user who is not an administrator) is told that a new version exists and
  to move the app to Applications or install it from the DMG.

## On the server

`PROJECT_UPDATE_URL` (`include/project_identity.h`):

```
https://www.sensiblesoccer.de/swos2020/dlc/swosutd/update/
    windows.json        the newest installed version's list of files
    portable.json       the newest portable version's
    macos.json          the newest Mac app's (paths inside SWOS.app)
    files/<sha256>.gz   every file of both, once, packed, under its content's SHA-256
```

A file's name is its content, so `files/` only ever grows, and a file two versions share is there
once. Nothing a player sees changes until `windows.json` is replaced.

## Putting a release out

1. Build the game and the installer as always (`scripts/build_dist.sh`). What is new, for the
   game's question: `UPDATE_NOTES="A line|another" scripts/build_dist.sh`.
2. `dist/update/` now holds `windows.json` (the installer's), `portable.json` (the portable
   zip's), `files/` (both lists' files, shared, each also packed as `<sha256>.gz`) and
   **`update.zip`**: both lists and the packed files, the one upload.
3. Upload `update.zip` to the server and run the server's install step. It puts the files in
   place first, each checked against its SHA-256, and the lists last: from that moment the game
   offers the version. A list is only replaced by a newer one (a higher `serial`).

(The server keeps every file once, packed. The game orders what it needs in a few downloads of
about 16 MB of packed files each, unpacks and checks every file; what an order cannot get it
fetches one by one, as older versions do -- they get `files/<sha256>` unpacked.
`scripts/make_update.py dist/update --zip-only` makes the zip again from what is there.)

To take a release back, upload the `windows.json` of the one before with a new, higher `serial`
(`scripts/make_update.py STAGE --serial N`): the game only moves to a higher serial.

## The list

```json
{ "format": 1, "platform": "windows", "version": "0.9.1", "serial": 202612081530,
  "notes": "A line|another", "base": "https://.../update/files/",
  "files": [ { "path": "SWOS.exe", "size": 123, "sha256": "...", "first": true, "exec": true },
             { "path": "data_json/x.json", "size": 45, "sha256": "..." } ] }
```

- **serial:** when the list was made (UTC, YYYYMMDDHHMM). A higher one is a newer version; the
  version number is only what the player reads.
- **first:** the program and the libraries beside it. They are replaced before the game starts
  again; everything else is put in place by the new program.
- Everything the installer lays down is in the list: the game, the setup program, the DLC
  Manager, the data, the mods, the classic seasons.

## What an update does and does not touch

- It writes and removes only files the lists name. A file the old list had and the new one has
  not is removed; anything else beside the game stays.
- The player's folder (`Documents\SWOSU`: settings, saves, mods, the game data made by the setup)
  is not part of it.
- Every download is checked against its SHA-256. Nothing of the game changes until all files of
  an update are down; an update that stops is taken up at the next start.

## Testing

- `SWOS_NO_UPDATE=1`: the game does not ask.
- `SWOS_UPDATE_URL=<address of a list>`: that list in place of the server's; it and its `base`
  may be `file:///...`. With `scripts/make_update.py --platform linux --base file:///.../files/`
  the whole update can be run on a copy of the game on Linux.
- `SWOS_UPDATE_AUTO=1` (only with `SWOS_UPDATE_URL`): UPDATE NOW without asking, for a run with
  no one at the screen. On the Mac: two notarized builds, the first's app copied somewhere, the
  second's `macos.json` with its `base` made `file:///.../dist/update/files/`.
