# Challenge mode fixes, round 3 (bugs3.pptx)

Branch: `starwindz-fixes` | Date: 2026-12-07 | Build: Cygwin x86-64 (SDL) | Reference: SWOS 2020

## Summary

This round fixes the five challenge-mode problems in `bugs3.pptx`. SWOS 2020's scenario mode
(`game.cpp`) is the reference for each fix, and the matching SWOS 2020 code is named below.

It also adds one feature: **CREATE → IMPORT**, which turns the scenarios a player made in SWOS 2020
(its `.SCN` files) into their own SWOS United challenges, ready to play, edit and share.

Every change applies only in challenge mode, through one of these gates:

* `ModMatch_IsChallenge()`;
* the challenges mod's own match setup or drawing;
* the challenge list's label code, which no other screen uses.

Friendlies, careers, practice, online matches and replays are unchanged.

| # | Problem (bugs3.pptx) | SWOS 2020 reference | Status | Verified by |
|---|---|---|---|---|
| 11 | Instant replay still on in challenge mode | `g_autoReplays = 0` for a scenario; the `'R'` key cleared when `g_SelectedScenario != -1` | Fixed | Code (replays can't be watched headlessly) |
| 12 | A shoot-out challenge sometimes starts at the bottom and scrolls up; it should always attack UP | `GameLoop_130`: `D0 = 0` (top) for a shoot-out start | Fixed | Screenshot 6, 3 of 3 runs at the top goal |
| 13 | No cup on the win screen for 1 to 5 star challenges | `getTrophyIndex`: cells 3, 2, 4, 8, 7 of `trophiesMap` | Fixed | Screenshots 4, 5 |
| 12b | The ticks and locks on the challenge buttons sit too close to the names | `"   %s"` label, icon at `x + (width − text)/2 + 5` | Fixed | Screenshots 1–3 |
| 13b | QUICK RETRY and CHANGE TACTICS forget the line-up and tactics changes | `_playmatch_team1/2`, kept after each `runScenario`, start the next try | Fixed | Code (needs a human player) |
| New | IMPORT: SWOS 2020's own scenario files (`.SCN`) become the player's own challenges | `ScenarioGame::customSave`: `<swos>\challenges\custom\<name>.SCN` | Added | Screenshots 7–9, test runs below |

Regression runs after the last change:

* `swos2020-107`: ran to the end.
* Challenge editor self-test: "every field as it was set", "deleted".
* `swos2020-203` (shoot-out) ×3: ran to the end.
* `swos2020-305` (forced-win build): ran to the end.
* IMPORT: the six test runs listed under "New: IMPORT", below.

## Details

### 11. Instant replay off in challenges

`autoReplays` was already 0 in a challenge's setup. Two other paths could still start a replay:

* **The `R` key** (`src/game_loop.c`). It now does nothing in a challenge, as SWOS 2020's scenario
  mode clears the key.
* **A gameplay mod's friendly rules** (`ModFriendlyRules.autoReplays`, `src/game_init.c`). These
  could switch the replays back on for any mod match. They are now ignored in a challenge.

Outside a challenge, both paths behave as before.

### 12. A shoot-out challenge always starts at the top goal

A match's camera starts at a random end (`Rand() & 1`, `src/game_loop.c`). A shoot-out challenge
(`"shootout": true`: 108, 111, 203) therefore opened at the bottom half the time and scrolled up to
the top goal, where the kicks are taken.

The challenge setup now sets `cameraTop` for a shoot-out challenge (`src/mod_challenges.c`). The
practice mode's shoot-out already uses the same flag. The random number is still drawn, so the
rest of the match is not shifted.

![Shoot-out start](images/challenge_fixes_3/06_shootout_start_top.png)

*Screenshot 6: CSSR 1976 v W. GERMANY 1976 (swos2020-203), the first frame of the shoot-out, at the
top goal. Three runs out of three started there.*

### 13. The cup on the win screen

The win screen's trophy came from `bin/mods/challenges/pixmaps.txt`. A mod folder older than the
binary, as a tester's install can be, has no `trophiesMap`, so nothing was drawn. The tester's
screenshot shows exactly that: the band and its stars, but no cup.

SWOS 2020's trophy and cross maps (16×126 and 24×13) are now compiled into
`src/mod_challenges.c` and drawn from there. No data file can lose them now. The lines appended to
`pixmaps.txt` in round 2 were taken out again, so that file is as it was in HEAD.

The cup for each difficulty is SWOS 2020's, and matches the tester's chart:

| Difficulty | 1 star | 2 stars | 3 stars | 4 stars | 5 stars |
|---|---|---|---|---|---|
| `trophiesMap` cell | 3 | 2 | 4 | 8 | 7 |

![Trophies](images/challenge_fixes_3/05_trophies_by_difficulty.png)

*Screenshot 5: the five cups, drawn from the rows compiled into the game.*

![Win screen](images/challenge_fixes_3/04_win_trophy.png)

*Screenshot 4: the win screen with its cup (TURKEY v SWEDEN, swos2020-305). Taken from a
temporary build that forced the win, because a headless CPU-vs-CPU run rarely wins. The drawing
code is the shipped one, and the temporary change was reverted.*

### 12b. Ticks and locks on the challenge buttons

SWOS 2020 puts three spaces (`"   %s"`) before a challenge's name, which is 18 pixels in its font.
It draws the icon 5 pixels in from where the text starts, so the icon has room and stands clear of
the name. Our label kept only 14 pixels, so the tick and the lock touched the name.

The challenge buttons now keep 18 pixels (`icon_label`, `src/united_challenges.c`). The category
buttons are unchanged.

![Before and after](images/challenge_fixes_3/03_list_zoom_before_after.png)

*Screenshot 3: the right-hand column, before (left) and after (right), enlarged 2×.*

![Before](images/challenge_fixes_3/01_list_before.png)

*Screenshot 1: UEFA EURO CUP before the fix.*

![After](images/challenge_fixes_3/02_list_after.png)

*Screenshot 2: UEFA EURO CUP after the fix. The ticks and the lock stand clear of the names, as in
SWOS 2020.*

### 13b. QUICK RETRY and CHANGE TACTICS keep the line-up

SWOS 2020's `ScenarioGame::mainLoop` copies both teams after every try (`_playmatch_team1/2`). Its
`setCardsInjuriesForScenario` starts the next try from that copy: every player's status is
cleared, then the scenario's sent-off and injured players are set again.

The challenges mod now does the same (`src/mod_challenges.c`). After each try it keeps both teams
as the match left them, with their statuses cleared. A QUICK RETRY plays the kept teams again, and
CHANGE TACTICS opens the PLAY MATCH screen on them. So a change such as ASAMOAH for NEUVILLE (bugs3,
GERMANY 2002 v BRAZIL 2002), the formation and the tactics stay until the player leaves the
challenge. The scenario's own red cards and injuries are given again on every try. Choosing the
challenge again from the list starts from its original teams.

### New: IMPORT of SWOS 2020 scenario files

**What the player sees.** CHALLENGES → CUSTOM → CREATE now has three buttons: NEW, LOAD and
**IMPORT**. IMPORT reads every SWOS 2020 scenario file it can find and adds each one to the
player's own challenges. A dialog then reports how many files it found, how many it imported,
how many were already imported, and which folders it looked in.

![IMPORT button](images/challenge_fixes_3/07_import_button.png)

*Screenshot 7: CREATE A CHALLENGE with the new IMPORT button selected.*

![IMPORT result](images/challenge_fixes_3/08_import_dialog.png)

*Screenshot 8: the result. One file was found in SWOS 2020's folder and imported. The second path is
the drop folder (a test profile here).*

![Imported challenges](images/challenge_fixes_3/09_imported_in_list.png)

*Screenshot 9: the CUSTOM list after importing. MY CHALLENGE 1 is the tester's SWOS 2020 scenario
"RETRO KICKERS 1-2 VILLAIN TEAM". The second EDITOR TEST is an ENGLAND v GERMANY scenario exported
as a `.SCN` and imported back from the drop folder.*

**Where it looks.** SWOS 2020 saves the scenarios its player makes in
`<its game folder>\challenges\custom\<name>.SCN`, where the game folder is the `swos` folder
inside the install. IMPORT looks in up to three places, in this order:

1. **`SWOS.ini` → `[challenges] swos2020_dir`**, if the player set it. The value can be the
   install folder (`C:\Games\SWOS 2020`) or its `swos` folder.
2. **`ASSETS.ini` → `[sources] swos2020`**, which SWOS United Setup writes when it takes SWOS 2020's
   pitches. On the test PC this is `C:\Games\SWOS 2020\swos`, so no setting is needed.
3. **The drop folder `Documents\SWOSUnited\save\mods\challenges\import\`**, created on the
   first IMPORT. Any `.SCN` copied here is read: one from another PC, or one a friend sent.

A folder from steps 1 or 2 is used only if it really is SWOS 2020's game folder. The check is the
same as SWOS United Setup's: `swos-port-Release.exe` and `pitch1.dat` must be there. A folder found
by both steps is read once. If neither step finds SWOS 2020, the dialog says so and names the
`SWOS.ini` key to set.

**What an import does** (`UnitedScn_ImportOwn`, `src/united_scn.c`):

* The challenge goes into `custom.json` as the player's own (`custom` = 1), with an id
  `imp-<hash of the scenario name>`. So EDIT (through LOAD), SHARE and DELETE work as they do
  for a challenge made in the editor.
* **Database teams are matched.** Each team is compared with the game's database by name and by
  `TeamDb_Checksum` (positions, skills and values). A team that matches exactly is saved by its
  database id, so the challenge is fully editable. Any other team (SWOS 2020's custom teams,
  edited teams) keeps its own record in `imp-<hash>.EDT`, as a shared challenge's team does.
* **The original files are never changed.** They are only opened for reading; on the test PC the
  `.SCN` file's timestamp was the same afterwards.
* **Nothing is imported twice.** A scenario with the same name that is already in `custom.json` is
  left as it is, even if the player has changed it since. It is counted as "already yours".
* A file that is not a scenario archive is counted as "not read" and skipped.

The editor needed one change for a challenge whose team comes from a `.EDT`. The editor looks
players up in the database, which does not have that team, so a save would have dropped its
sent-off and injured players. For such a team they are now kept from the loaded challenge
(`edit_object`).

**The menu entry.** SWOS 2020's `customChallengesNewOrLoad` menu has two buttons. IMPORT is added
as a seventh entry, `importScn`, so every SWOS 2020 ordinal stays the same. NEW and LOAD move up
to the spacing of the CUSTOM CHALLENGES menu (36, 74, 112), and the description line moves below.
The menu JSON and `include/swos2020_menus.h` are edited by hand, as the header already notes for
two other menus. Re-running `scripts/import_swos2020_menus.py` today would undo those earlier
hand edits as well as this one, so it was not used.

**Tests** (headless, each in a fresh test profile, `SWOS_SCN_IMPORT_TEST=import:`):

| Test | Result |
|---|---|
| Folder from ASSETS.ini, real `RETRO KICKERS 1-2 VILLAIN TEAM BY TESTER1.SCN` | 1 found, 1 imported, listed as the player's own |
| The same run again | 1 found, 0 imported, 1 already yours |
| LOAD into the editor, then SAVE unchanged | Saved; teams, sent-off `[[8],[2,4,6,7]]` and injured players kept |
| Drop folder, an ENGLAND v GERMANY `.SCN` (database teams) | Imported by database id; no `.EDT` written |
| `SWOS.ini` override set to the install folder, no ASSETS.ini | Found `C:\Games\SWOS 2020\swos\challenges\custom`, imported |
| No SWOS 2020 anywhere | 0 found; the dialog names the `SWOS.ini` key |
| Play the imported challenge | RETRO KICKERS v VILLAIN TEAM, the right line-ups, the free kick at minute 55 |
| Challenge editor self-test (`SWOS_EDIT_TEST=save`) | PASS |

## Files changed

* `src/mod_challenges.c`: the trophy and cross rows, `cameraTop`, the kept teams.
* `src/united_challenges.c`: the challenge label's icon room.
* `src/game_loop.c`: the `R` key in a challenge.
* `src/game_init.c`: the friendly rules' replays in a challenge.
* `bin/mods/challenges/pixmaps.txt`: back to HEAD (round 2's appended maps removed).
* IMPORT:
  * `src/united_scn.c`, `include/united_scn.h`: `UnitedScn_ImportOwn` and the database-team
    match; `UnitedScn_Import` (fetched challenges) is unchanged.
  * `src/united_challenges.c`: the IMPORT button, the folder search, the result dialog, the
    editor's `.EDT`-team fix and the `SWOS_SCN_IMPORT_TEST` modes.
  * `bin/data_json/menus/swos2020/customChallengesNewOrLoadMenu.json`,
    `include/swos2020_menus.h`: the `importScn` entry.

## Not verified here

* The Amiga build: no m68k toolchain on this machine. The two shared-file changes
  (`game_loop.c`, `game_init.c`) call `ModMatch_IsChallenge()`, which `mod_match.c` defines on
  both targets.
* Items 11 and 13b with a human player: the headless runs are CPU v CPU and leave after one try.
* IMPORT on macOS and Linux. The code is shared, but SWOS 2020 is Windows-only, so there the drop
  folder and the `SWOS.ini` key are the ways in. IMPORT is SDL-only; the Amiga has no such menu.
