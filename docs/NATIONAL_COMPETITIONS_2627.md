# World 2026-27's national competitions (branch NATIONAL-TEAM-COMPS)

National-team careers in **World 2026-27 only** get today's competitions: a 48-team World Cup, the
real 2026 qualifying in every confederation, a 24-team Euro, the UEFA Nations League and the
continental cups with qualifying rounds. Classic careers (96/97) and Europe 1984-85 keep their own
national competitions unchanged: every hook checks `World_Current() == WORLD_2627`.

**The spec** (every format, the calendar, the holders, the decisions): the owner's doc
"World 2026-27 National Competitions — Spec", https://claude.ai/artifact/HGRx6Tno5ZqgATorn4Cxsw.
Target: the release of 2026-12-08.

## Decisions (the owner, 2026-11-26)

- Real calendar by the season's year: 2026/27 Nations League (+ AFCON 2027, Gold Cup 2027);
  2027/28 Euro qualifying + Euro 2028 (+ Asian Cup Dec 2027-Jan 2028, Copa América 2028, OFC
  Nations Cup); 2028/29 Nations League + non-UEFA World Cup qualifying, first half; 2029/30 UEFA
  qualifying + the rest + the inter-confederation play-off (March) + World Cup 2030; then every
  4 seasons. In Europe qualifying and finals share one season. A coach joins wherever the season is.
- No host qualifies automatically anywhere (the game does not model where a tournament is held);
  the holder does not either. Holders are a record only.
- UEFA World Cup qualifying: 12 groups, winners direct; 12 runners-up + the 4 best thirds in
  4 play-off paths. No Nations League play-off places.
- Euro: 10 groups, top 2 (20) + a play-off of the 8 best thirds (4 single ties).
- Nations League: UEFA only, every European team, in the seasons after a tournament; leagues A-D
  by ranking, direct promotion/relegation; replaces the Invitation tournament.
- Continental cups with qualifying rounds, so a low-ranked team can still qualify.
- Russia stays banned (UEFA 54). Confederations from the owner's CSV (Australia AFC, Papua New
  Guinea OFC, Mauritius CAF, whatever their team file).
- FIFA ranking (2026-11-25) moving with every result, saved with the career.
- Old World 2026-27 national saves switch to the new system at their next season.
- **Amiga: gets the 211 too** (the owner, 2026-11-26). It reads no JSON, so the world's national
  data must be baked or written as its binaries: (1) TEAM.080-085 written from the world's
  EUROPE.json ... OCEANIA.json into the world's `data/` (seal.py's club writer, extended to the
  national files); (2) the six national files' sizes baked into `src/world_data.c` (world_import.py;
  docs/WORLD_DATAGEN.md §15 names it); (3) the 211 national records baked, NATIONAL_TEAMS_MAX on the
  Amiga 144 -> 256; (4) the ranking base baked, so the Amiga starts from FIFA's points. Tested on the
  Windows/WSL machine (m68k toolchain, FS-UAE harness, `bin/SWOS2.map`).

Holders at 2026-11-26: World Cup Spain (2026), Euro Spain (2024), Nations League Portugal
(2024-25), Copa América Argentina (2024), AFCON Senegal (2025, restored by CAS 2026-11-24), Asian
Cup Qatar (2023), Gold Cup Mexico (2025), OFC Nations Cup New Zealand (2024).

## Phases

1. **Ranking** -- DONE on this branch (below).
2. Real-year calendar, the 24-team Euro, the five continental cups with their qualifying --
   the calendar and the Euro's finals IN PROGRESS on this branch (below); the cups' formats and
   qualifying to come.
3. The 48-team World Cup (7 stages: custom, like the 36-team league phase).
4. Qualifying, UEFA and CONMEBOL (simulated for everyone, only the coach's stage played -- the
   pattern of `src/uefa_access.c` / `src/uefa_coef.c`); Euro qualifying.
5. Qualifying, CAF / AFC / CONCACAF / OFC and the inter-confederation play-off.
6. Nations League.

## Phase 1: the ranking

- `scripts/worldgen/nat_ranking.py --csv <teams.csv> --ranking <FIFA page.html> [--world DIR]`
  writes `competitions/national_ranking.json` in the world folder (gitignored world data: copy it
  to another machine's world folder, or rerun the script there). The owner's two inputs:
  `mens_soccer_national_teams.csv` and FIFA's men's ranking page saved from the browser.
  A copy of the generated file is in git: `scripts/worldgen/data/national_ranking_2627.json`.
  On another machine, copy it to the world folder's `competitions/national_ranking.json`
  (Windows: `Documents\SWOSUnited\mods\world2627\data_json\worlds\2627\competitions\`, or
  `bin/data_json/worlds/2627/competitions/` for the golden test).
- `src/nat_rank.c` / `include/nat_rank.h`: the base from that file (`DataJson_LoadNationalRanking`,
  `src/save_format_json.c`, called beside `DataJson_LoadNationalTeams` in `frontend.c` and
  `world_switch.c`); without it, the records' skill. A career copies it at first use, moves it after
  every match between two national teams (hooks in `src/diy_competition.c`, league and cup paths)
  by FIFA's formula, weights 10 friendly / 25 qualifier / 35-40 continental finals / 50-60 World
  Cup, shoot-outs 0.75/0.5, no loss for a knockout defeat in a final tournament. W_e from a table
  (no libm on the Amiga). Logged as `[nat-rank]` in SWOS.log.
- Saved as `"national_ranking"` (team words + points in hundredths); reset for a new career.
- Friendlies and invitation tournaments pick opponents within 150 ranking points
  (`NatRank_PickOpponent`, `src/career_season.c`), widening until there are enough; banned never.
- Golden career `ENG2627-NATIONAL` added (needs the world's data in `bin/data_json/worlds/2627`;
  record it with `--update` on the Linux machine). First run (macOS, 3 seasons): 310 national
  matches moved the ranking, no panic; Euro knockout losers +0.00 as meant.

Not yet checked: a save reloaded mid-career continuing the ranking exactly. (The Amiga build and
`ENG-NATIONAL` unchanged: checked 2026-11-28.)

## Phase 2 so far: the calendar and the 24-team Euro (2026-11-28)

- `src/nat_comps.c` / `include/nat_comps.h`: a national coach's season flags (`_someTeamFlags`) come
  from the season's YEAR (`World_SeasonYear`), not the game's 20-season table, in a 4-season cycle
  from 2026/27 (hook in `InitializeNewSeason`, `src/career_init.c`):

  | step | season | Europe | Africa, North America | Asia, South America, Oceania |
  |---|---|---|---|---|
  | 0 | 2026/27 | invitation + friendlies (the Nations League: phase 6) | AFCON / Gold Cup | invitation + friendlies |
  | 1 | 2027/28 | Euro 2028 | invitation + friendlies | Asian Cup / Copa America / OFC Nations Cup |
  | 2 | 2028/29 | World Cup qualifying (the game's groups, until phases 4-5) | the same | the same |
  | 3 | 2029/30 | World Cup (the game's 32, until phase 3) | the same | the same |

  The continental cups are still the game's own records (their formats and qualifying: next). The
  confederation is still the team FILE's (Australia, in the Oceania file, plays Oceania's cup).
  Outside Europe a qualifying season no longer also holds the continental cup (its own season
  now: `setCupPickListCommon`); Europe's step 0 is an invitation tournament
  (`setCupPickList_Europe`). No host anywhere (`_euroChampionshipQualTeam` none).
- The Euro: 24 teams, 6 groups of 4, the winners, runners-up and 4 best thirds into a round of 16,
  QF, SF, final (51 matches). Its teams are the 24 best-ranked UEFA teams (Russia banned) until Euro
  qualifying is built (phase 4) -- `NatComps_FillEuro`, into the career's
  `_europeanChampionships2Copy` with the format, at the Euro season's start; a team outside them gets
  the Euro season's invitation tournament and friendlies, as one that failed to qualify.
- The tournament engine's paths for the ORIGINAL 16-team Euro (its group fixtures, team grid and
  knockout shuffles, by compId 21/22: `diy_competition.c` `isClassicEuro`) are skipped in World
  2026-27: they copy exactly 16 teams, so places 17-24 all became the list's first team (Spain
  played itself). 96/97 and 1984-85 keep them.
- `SWOS_TEST_NATIONAL_JOB` (`src/career_autopilot.c`): at the season's end the autopilot ACCEPTs
  the CONSIDERed national offer's row, not the first row. A club's offer arriving after CONSIDER is
  a new offer, listed above it, and was taken, so `ENG2627-NATIONAL` never became a national coach
  on the Windows/WSL machine. (Blocking the club's offer instead changed `ENG-NATIONAL`'s saves; this
  does not: 96/97's record still passes.) `ENG2627-NATIONAL` recorded on Linux, 2026-11-28.
- Checked (Linux, `ENG2627-NATIONAL` 5 seasons): England's coach from 2027/28 plays Euro 2028, World Cup
  qualifying 2028/29, the World Cup 2029/30, an invitation season 2030/31 and Euro 2032; both Euros
  51 matches, every team 3 group games, the round of 16 two a group + 4 thirds, no team twice.

### Testers' fixes from the first national career played (2026-11-28)

- **The Euro's draw**: four pots by ranking (1-6, 7-12, 13-18, 19-24), one of each a group,
  drawn once in `NatComps_FillEuro` and written group by group; the first stage takes that order
  (`isDrawnEuro`, `diy_competition.c`). Shuffled there instead, each pass over the stage drew the
  groups again: the career screen's rows named Group D's teams for England's Group E matches.
- **STATS of a national competition crashed**: `world_winners.c` read `_competitionsTable[80..85]`
  (a continent's national teams: a table, not a list of leagues) as a country's leagues.
- **Shirt numbers**: in a squad-number world a call-up kept the number left in its slot (two 2s,
  two 1s). A national coach's squad is numbered 1..20 by the call-up screen's rows, the numbers
  belonging to the places as in 96/97 (`NatSquad_Number`, `NatSquad_Numbered`, `teams.c`).
- **Rows 1 and 12 are the keepers'** (every world, 96/97 too): a call-up rotated in from the
  reserves took the first free row of either kind, so outfielders sat in the keepers' rows (the
  96/97 record had four of them in rows 1-4). Now only a keeper's row for a keeper, an outfield
  row for the rest; a save's squad (keepers' rows, numbers) is put right whenever the season's
  screen or the squad screen opens (`NatSquad_KeeperRows`, `NatSquad_Number`: `ContestMenuInit`).
  `ENG-NATIONAL` re-recorded for it.
- **Clean squads** (World 2026-27): the call-up screen shows a club's squad without its cards and
  injuries (given back after: they are the club's), and a called-up player joins clean
  (`NatCall_Status`); only the game's injured-on-international-duty mark stays.
- **The bigger squads**: the call-up screen's row 17 shows a club's players 17.. (its 26/27 squad,
  `squad_extras.c`), the box beside it steps to the next -- the managed club's row-17 control.
- **No club finances for a national coach**: `WorldFinance_On` is off (the fair-play fine memo).
- The team screen's picked row colours the name, not the face's cell (its orange is the menus'
  skin colour: a picked blond looked like face 3).
- `SWOS_GOLDEN_VIEW_STATS=1`: the autopilot opens STATS once on a competition over 16 teams.
- **The national team in its competitions is a copy** (`_selectedTeams[0]`, 96/97 too) holding its
  file's 16 records; the squad is `_careerTeam` with its 20 in `currentMatchPlayers`' order, which
  everything that finds a team by number already used. `CareerTeam_Is` (`teams.c`) makes the two
  pointer tests agree: the team screen's row-17 box (`RotatePlayersLeft`) rotated nothing, and a
  player's value in his place (`UpdatePlayerPositionAndReturnRole`, the team screen's ticks and the
  match's team strength) was the file's player's at that number, not the line-up's. Checked on the
  tester's save: 4-4-2 then FORMA, all ten outfield players ticked (were 4); the box steps 18..20.
- `[keycache] MISMATCH` in SWOS.log: a career-screen row naming other teams than the match played.
- **Friendlies are standalone** (World 2026-27 national careers; `isNatFriendly`, `diy_competition.c`):
  the game's FRIENDLY is a league of the coach's team and five opponents. Its screen now shows the
  fixture alone (no table, no STATS), and only the coach's own friendlies move the ranking. The
  league still runs underneath: passing its other fixtures over broke its rounds (England played
  more than five, once itself). Matched by name, not by `namePtr` (a loaded career's is a copy in
  the save's string pool, so the pointer test never held after a load).
- **No trophy for friendlies or a tour** (`statistics.c`, every world): the "one trophy a competition
  won" count took the friendlies' line coded won (top of its table) as a competition won.
- Test switch `SWOS_TEST_FRIENDLY_SHOT`: a friendly's screen, whether its table is hidden, photographed.
- Test switches: `SWOS_TEST_ROW17` (the team screen's row-17 box pressed once, the order logged),
  with `SWOS_TEST_TICKS` (4-4-2 then USER A, each starter's tick logged); `SWOS_TEST_TEAMPTR`.

