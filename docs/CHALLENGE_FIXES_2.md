# Challenge mode fixes, round 2 (bugs2.pptx)

Branch: `starwindz-fixes` | Date: 2026-12-07 | Build: Cygwin x86-64 (SDL)

## Summary

This round fixes the ten challenge-mode problems listed in `bugs2.pptx`. Every behaviour change is
gated on challenge mode: `ModMatch_IsChallenge()`, `ModMatch_ChallengeShootout()`, the challenges
mod's own hooks, or the CUSTOM scenario list. Friendlies, careers, practice, online matches and the
replays take the same code paths as before. There are two exceptions, both checked:

* The flag lookup gained a second, looser pass (letters only). It runs only when the exact name
  is not found. Its result for all 1,711 database teams is unchanged.
* `flags.json` gained seven aliases for historical names.

| # | Problem | Status | Verified by |
|---|---------|--------|-------------|
| 1 | Manual goalkeeper in the shoot-out (as SWOS 2020) | Fixed | Code (needs a human player; the headless test is CPU vs CPU) |
| 2 | SWOS 2020 shoot-out UI (takers list + bottom panel with kits, score, kicks 1..5) | Fixed | Screenshots 1, 6 |
| 3 | A red-carded player must not take a penalty (Zidane, 2006) | Fixed | Shooter log, screenshot 6 |
| 4 | The objective at the top-left ("ITALY MUST WIN") | Fixed | Screenshot 2 |
| 5 | SHARE → selecting a scenario opens the scenario page in TEST MODE | Fixed | Code (menu flow) |
| 6 | PLAY MATCH screen "PLAYER:" shows the logged-in player's name | Fixed | Code |
| 7 | Flags: HOLLAND, W. GERMANY, USSR, CSSR, CZECH REP., KOREA, TURKIYE, BOSNIA, CIS… | Fixed | `[flags]` log lines from live runs, plus a 1,711-team simulation |
| 8 | Beaten/failed screen: trophy and banner on the match screen | Fixed | Screenshots 3, 4 |
| 9 | Kits: the scenario's first kits, clash allowed (Brazil 2002 in yellow) | Fixed | Screenshot 5 |
| 10 | Statistics: completions above the total (289/276), Discord 270/276, missing ticks | Fixed | Code (online data) |

Regression runs after the last change:

* `swos2020-107`: ran to the end (2-0 lost).
* Challenge editor self-test: "every field as it was set", "deleted".
* `swos2020-110`, `-111`, `-203` and `-305`: all ran to the end.

## Details

### 1. Manual goalkeeper in the shoot-out

`src/mod_challenges.c` now sets `setup.keeperDive = 1` for every challenge. Before, only a
`shootoutOnly` one set `manualKeeper`. As in SWOS 2020, the human side's keeper is dived with the
stick on every kick against it, including the shoot-out after extra time.

### 2. Shoot-out UI

The practice mode's SWOS 2020 shoot-out board (`src/mod_practice.c`, `shootout_drawn`) is now also
drawn in a challenge, but only once its shoot-out has actually begun
(`ModMatch_ChallengeShootout()`: `_penaltiesState == -1`). A value of 1 only means "a shoot-out if
it is drawn", so there is no board during normal time. The board shows:

* the takers list on the left;
* the bottom panel: team names, kits, score, and a tick or cross per kick, numbered and sliding
  past 5 in sudden death.

While the board or the result band is up, the game's own result banner is hidden (`MODHUD_RESULT`),
as SWOS 2020 does.

![Shoot-out board](images/challenge_fixes_2/01_shootout_board.png)

*Screenshot 1: ITALY 2006 v FRANCE 2006 (swos2020-111), the shoot-out board and the takers list.*

### 3. Sent-off players take no penalty

* `StartPenalties` (`src/match_setup.c`) keeps `sentAway` in a challenge. It used to clear it for
  everyone.
* `NextPenalty` (`src/goalkeeper.c`) skips a sent-off taker in a challenge.

A temporary log in the 2006 final showed France's order going 10 → 8. Index 9 (Zidane, shirt 10,
`sent_off` in the scenario) was skipped. Italy's went 10 → 9 → 8. Outside challenges both
functions behave as before.

![Shoot-out sequence](images/challenge_fixes_2/06_shootout_takers.png)

*Screenshot 6: the shoot-out through sudden death, with the kicks numbered past 5.*

### 4. Objective at the top-left

`ch_drawn` (`src/mod_challenges.c`) draws the scenario's objective under the scoreboard. It uses the
scenario's `win_message`, or "<TEAM> MUST WIN" / "MUST AT LEAST DRAW". After the final whistle,
"MATCH ENDED" is drawn under it.

![Objective](images/challenge_fixes_2/02_objective_top_left.png)

*Screenshot 2: "ITALY MUST WIN" under the scoreboard (enlarged 2×).*

### 5. SHARE → scenario page in TEST MODE

In SHARE YOUR SCENARIOS ONLINE, selecting a scenario now opens the scenario action page
(`src/united_challenges.c`, `share_select`). A scenario that is only on the site is fetched first.
The page shows:

* `** TEST MODE: GAME RESULT WILL NOT BE UPLOADED TO SERVER. **`
* TEST SCENARIO / VIEW ONLINE STATS / EXIT

TEST SCENARIO plays the scenario as a test, so no result is sent.

### 6. "PLAYER:" on the PLAY MATCH screen

For a challenge, `src/mod_match.c` writes the logged-in player's name (upper case,
`United_UserName()`) as the coach name of each human-controlled side. This is the name the PLAY
MATCH screen shows after "PLAYER:". Other matches are untouched.

### 7. Flags

* `src/mod_flags.c`: after the exact alias lookup, a second pass compares only the letters of the
  alias and of the team name, ignoring years, dots and spaces. So "W. GERMANY 1976", "CZECH REP.
  1996" and the like find their alias.
* `bin/mods/flags/flags.json` gained `W. GERMANY`, `E. GERMANY`, `CSSR`, `CZECH REP.`, `USSR`,
  `KOREA` and `KOREA REPUBLIC`.

Live runs log:

* `W. GERMANY 1966/1972/1976: Germany`
* `USSR 1972: Soviet-Union`
* `CSSR 1976: Czech-Republic`
* `CZECH REP. 1996: Czech-Republic`

A simulation over the 1,711 database teams showed every other team's flag unchanged.

### 8. Beaten / failed screen

When the result is shown (`ST_RESULT_AFTER_THE_GAME`), the challenge draws:

* a shaded band with the difficulty stars;
* `** YOU BEAT THE CHALLENGE. CONGRATS. **` or `YOU FAILED. TRY AGAIN.`;
* the scenario's title (for a custom one, "TEAM s-s TEAM");
* above the band, the trophy of the difficulty (SWOS 2020's cells 3, 2, 4, 8, 7, at twice its
  size) or the cross.

The band is never narrower than its headline: on a wide screen it is 70 % of the width, or wider if
the text needs it. Shoot-out goals count towards the win.

![Failed](images/challenge_fixes_2/03_result_failed.png)

*Screenshot 3: failed (ITALY 2006 v FRANCE 2006).*

![Beaten](images/challenge_fixes_2/04_result_beaten.png)

*Screenshot 4: beaten. Taken from a temporary test build that forced the win, because a headless
CPU-vs-CPU run rarely wins; the drawing code is the shipped one.*

### 9. Kits

A challenge always plays in the teams' first kits, and a clash is allowed:

* `src/game_init.c`: `SetInGameTeamsFirstKits`.
* `src/uniform_menu.c`: the UNIFORM screen follows the same rule.

Brazil 2002 now plays in yellow against Germany's white.

![Kits](images/challenge_fixes_2/05_kits_germany_brazil_2002.png)

*Screenshot 5: GERMANY 2002 (white) v BRAZIL 2002 (yellow), swos2020-110, minute 79 – no shoot-out
board in normal time.*

### 10. Statistics

* **Names compared as SWOS 2020 does.** A CUSTOM scenario's name comes from its file name, so `/`
  became `_` and some characters became `-`. The server keeps the original. A new
  `ScnName_InLines` (`src/mod_online_records.c`) normalises both sides: `_` → `/`, `\<>:"|?*` → `-`,
  case ignored, trailing spaces ignored.
* **Ticks in PLAY ONLINE SCENARIOS** use that compare. If the player's wins are still loading when
  the list is built, the ticks are filled in as soon as they arrive. Before, they stayed empty for
  the session.
* **SCENARIO COMPLETION (CUSTOM)** counts a player's wins only for the scenarios in the current
  list, each scenario once, as SWOS 2020's `rankUsersInCategory` does. Wins of deleted or renamed
  scenarios no longer push a count above the total (289/276). Other categories use the old tally.
* **Discord post** (`CATEGORY PROGRESS: n% (done/total)`) counts with the same compare, so a beaten
  scenario whose name has a `/` is no longer missed (270/276).

## Files changed

`src/mod_challenges.c`, `src/mod_practice.c`, `src/mod_match.c`, `src/match_setup.c`,
`src/goalkeeper.c`, `src/game_init.c`, `src/uniform_menu.c`, `src/united_challenges.c`,
`src/mod_online_records.c`, `src/mod_flags.c`, `bin/mods/flags/flags.json`,
`bin/mods/challenges/pixmaps.txt` (trophy and cross maps).

## Not verified here

* The Amiga build: no m68k toolchain on this machine. The new code is in SDL-only files or inside
  `#ifdef SWOS_SDL_BUILD`, apart from three small gated additions:
  * the `keepSentAway` test in `match_setup.c`;
  * the sent-off skip in `goalkeeper.c`;
  * the first-kits branch in `game_init.c`.

  All three call `ModMatch_IsChallenge()`.
* Items 1, 5, 6 and 10 against a human player and the live server: the headless runs cannot drive
  the menus or log in.
