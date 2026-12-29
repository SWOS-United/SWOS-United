# SWOS United — what this fork adds to OpenSWOS

SWOS United is its own project, built on OpenSWOS (github.com/benbaker76/OpenSWOS) with SWOS
2020's online play brought in: its own servers, an account and a log-in for multiplayer. Its
online play is its own -- it does not meet OpenSWOS players.

**Taking OpenSWOS's changes is this team's choice**, not an obligation (`docs/FORKING.md`):
`git fetch upstream && git merge upstream/main` takes everything since the last merge (never
rebase), `git cherry-pick <commit>` one fix, or nothing at all. `upstream` is fetch-only here;
`rerere` is on. While merges are wanted, they stay cheap if:

- this fork's differences stay in files OpenSWOS does not edit where it can:
  `include/project_identity.h` (name, online identifiers, servers, player folder), this file,
  `CONTRIBUTING.md` (on a merge conflict keep ours), and what only SWOS United has;
- `.claude/CLAUDE.md` stays upstream's but for the note at its top; notes for SWOS United go here.

## Nothing waits for one person

SWOS United left OpenSWOS's fork network on 2026-12-14. No step of a change or a release belongs to
one person or one computer. **Never write that somebody "needs to run X on their machine"** -- not in
an answer, a commit, a pull request or release notes: run it here, or say which check was not run
and what it needs, for whoever has that.

- **The setup's data versions**: whoever changes `tools/swosdata`, `third_party/swosgfx` or
  `bin/setup` raises the part in `include/assets_ini.h`, runs
  `scripts/check_data_versions.py --scan <folder with your copies of the game> --update` and commits
  `tools/swosdata/data_versions.txt` with it. It builds swosdata itself. The record is a developers'
  check only: the game and the setup never read it, so a line not recorded yet holds up no release.
- **Tests that need recordings or saves you have not got** are skipped by their scripts: say so.
- Toolchain, SDK and data paths in the docs are examples; the scripts take them from their options
  or the environment.

## What only SWOS United has

- **Accounts** (`PROJECT_ACCOUNTS 1`): `src/online_account_united.c` -- the log-in screen asks
  for a swos.swosunited.com USERNAME / PASSWORD and checks them at LOGIN (`api/auth/key`);
  REGISTER / MY PASSWORD? open the site's pages, DISCORD the Discord.
- **HTTPS** (`src/https_client.c`, `include/https_client.h`): mbedTLS 3.6.2 vendored in
  `third_party/mbedtls` (Apache-2.0 OR GPL-2.0-or-later), built by `fork.mk` (native netplay
  builds; `SWOS_HTTPS`), certificates checked against `bin/cacert.pem` (Mozilla's, from
  curl.se -- refresh it now and then) and the host name. SWOS 2020 ran curl `--insecure`.
  `SWOS_HTTPS_TEST=<url> [SWOS_HTTPS_TEST_FORM=a=1&b=2]` fetches one and exits (run from bin/).
- `src/united_api.c` / `include/united_api.h`: the API's addresses, who is logged in.
- **RANKINGS** (`src/united_rankings.c`): SWOS 2020's rankings / ranking screens, AMIGA
  (`api/rankings/users`, ranking 5), PC DOS (13) and XBLA (8).
- **LEAGUES** (`src/united_leagues.c`): SWOS 2020's ONLINE LEAGUES screens -- the 13
  associations, a tournament's tables (a round, a group: NEXT ROUND / NEXT GROUP, < > its other
  tournaments, APPLY its page), a group's MATCHES and a cup round's ties. The season's
  tournaments come from `api/seasons/current` ("SEASON DATA NOT AVAILABLE FOR NOW" in the game
  until one is set up); a tournament from `api/tournament?id=`.
  `SWOS_UNITED_SEASON_FILE=<json>` stands in for the season, `SWOS_UNITED_TEST_LEAGUE=3:1:0:m`
  (with `--menu=swos2020/leagueInfoViewMenu`) opens a league, round, group and MATCHES. MY
  FRIENDLY / RANKED STATS are hidden: SWOS 2020's own server's, to come with MATCH LOGS.
- **Ranked and league / cup matches** (`src/united_matches.c`, OpenSWOS's lobby hooks in
  `include/online_account.h`). OPEN asks FRIENDLY / RANKED MATCH / LEAGUE / CUP (SWOS 2020's
  openLobbyMenu); LEAGUE / CUP with no open match turns the screen into "not signed", whose
  buttons open ONLINE LEAGUES and the Discord. In the lobby both players' SRN for the game's
  style are bot lines (ranking 5, 13 or 8); a ranked match the ratings do not
  allow (`login_check.php`'s `[SRN_DIFF_LIMIT]`, 750 / 1200, plus SWOS 2020's Amiga rule at
  2100) is turned into a friendly by the host, as is one whose ratings could not be fetched.
  START waits for that check, and for SELECT MATCH in league / cup (the first open leg between
  the two players in a tournament of the game's style). Each player sends their own result with
  their own account. SWOS 2020 sent the joiner's password to the host instead: never do that.
- **swos.swosunited.com**, the only account site (JSON API, SWOS-API issues 1-5;
  `PROJECT_ACCOUNT_API`; sensiblesoccer.de's old XML API was removed 2026-12-16): the log-in
  (`api/auth/key`, its `api_key` kept for the session), RANKINGS (`api/rankings/users`, active
  players), LEAGUES (`api/seasons/current`, `api/tournament`) and RANKED matches.
  A ranked match there: the SRNs from both rankings, `swos-matches/create` by the host after the
  first match and `add-leg` after each later one, each player's own `report` (scores from their
  side: `waiting`, then `applied`), and `close` on leaving the lobby by the player whose report
  applied the last leg -- Elo counts a session only when it is closed, and closing deletes legs
  not yet applied. LEAGUE / CUP there (issue 5): the open legs from `api/open-matches`
  (`league_matches`, each with its `duel_ranking_id` for SELECT MATCH's style check), reported
  with the same `swos-matches/report`; no create or close (the tournament system's). The relay
  test below plays either
  (dry run: create, add-leg, both reports, the close; or SELECT MATCH and both reports -- TESTER1
  and TESTER2 have open legs of "testtourna1" there). A joiner that leaves before the host's
  next leg id arrives closes the session without that leg (it never reported it). `src/united_api.c` reads its JSON (decodes `\/` and
  `\u00XX`, which mjson gives up on).
- **SWOS 2020's challenges** (`bin/mods/swos2020-challenges`, canonical, on by default): its 92
  scenarios in 8 categories, written by OpenSWOS's `scripts/convert_swos2020_challenges.py` from
  SWOS 2020's own `challenges/` (github.com/starwindz/swos-2020: `challenges.ini` and its
  `.EDT` / `.DIY` teams, which become `teams/*.EDT`) -- regenerate it with the script, never edit
  it by hand. OpenSWOS's challenges mod plays it (format v2, docs/MODS.md §18); its LOCKED
  categories stay closed, as in SWOS 2020. Online, the online-records mod reads and writes SWOS
  2020's records (by its scenario name and category): after the CHALLENGES log-in the player's wins
  there are marked done here too (a union -- nothing done here is cleared), and a challenge beaten
  by a logged-in player is sent (`UNITED_WRITE_RECORDS` 1 since 2026-11-27, as SPEEDRUN's runs;
  never an editor's TEST or a test run). This replaces "Nothing from OpenSWOS should go to
  sensiblesoccer.de" (the owner, 2026-11-07) for challenge wins.
- **Challenge posts on Discord** (since 2026-11-27): a win sent to the records is posted as SWOS
  2020 posts it (who beat what, its stars, the category's progress, the players with most wins), and
  so is a newly shared scenario -- the discord2020 mod's `discord` service, channel
  `live_stats_scenario`, with `[mod.discord2020] post` and `webhook` as for a match.
- **SWOS 2020's challenge screens** (`src/united_challenges.c`, mod `challenges2020`, on by
  default): MODES / COMPETE -> CHALLENGES asks for SWOS 2020's SERVER LOGIN first
  (`LOGIN_FOR_CHALLENGES`; a log-in is required, as in SWOS 2020: NOTICE / LOG OUT and ABOUT
  CHALLENGES, no PLAY OFFLINE), then opens SWOS 2020's SELECT CATEGORY (six a page, MORE,
  CUSTOM CHALLENGES), a category's challenges twelve a page with stars, tick / lock and the
  five description lines, a challenge's page (PLAY SCENARIO, VIEW ONLINE STATS) and SCENARIO
  COMPLETION -- its menus imported (`import_swos2020_menus.py`, the "challenge mode" group),
  the challenges read and played through OpenSWOS's `challenges` service. Online lines come from
  online-records (`challenges.wins / winners / ranking`: one download of SWOS 2020's
  completions, a row a win). `SWOS_CHALLENGES2020_TEST=<category>[/<id>]` with
  `--menu=swos2020/<screen>` opens one straight (the check: there is no scripting of menu keys).
  A challenge's page draws the teams' kits as little players running on the spot (`OnlineMenus_DrawRunner`,
  the lobby's). Not drawn yet: the red cards and injuries on it.
  A match left on its PLAY MATCH screen has played no frame (`ModMatchResult.frames` 0): no attempt.
- **SWOS 2020's custom challenges** (in `src/united_challenges.c`; SELECT CATEGORY's CUSTOM
  CHALLENGES): CREATE (SWOS 2020's NEW / LOAD and its design screen -- teams, nickname, score,
  minute, second leg, ET / pens / a shoot-out alone, subs, attack direction, pitch, the starting
  team and event, win condition, difficulty; TEST plays it once, SAVE keeps it as one of the
  player's own through the challenges service's save, DELETE; UNIFORMS and SET CARDS AND INJURIES (SWOS 2020's screens; the sent off, injured and kits are saved with the challenge); no
  pitch set yet; `SWOS_EDIT_TEST=show|save` checks it), SHARE (SWOS 2020's, since 2026-11-27: the player's own scenarios, each ON or OFF the site -- a
  click on SHARED uploads it as a `.SCN` (`UnitedScn_Export`: challenge.ini and the two teams'
  records, a stored 7z) to `challenges/custom/upload_scn.php` with its texts
  (`upload_scenario_info`), or deletes both (`delete_scn_file`, `delete_scenario_info`); a click on
  the row test-plays it. SAVE offers to share (or update), DELETE to take the shared one off. Only
  the logged-in player's own ("... BY <USER>.SCN"; the server checks nothing). A newly shared one is
  posted on Discord), PLAY -- the 274-odd challenges
  SWOS 2020's players shared on sensiblesoccer.de, its SelectSCN list (home, score, away, creator,
  level stars; COMPLETION; five sortings). One picked is downloaded (online-records
  `custom.download`), unpacked (`src/united_scn.c`: a .SCN is a 7z of challenge.ini and two .TEAM;
  the LZMA SDK's decoder, `third_party/lzma`, public domain) and made one of the player's fetched
  challenges -- its teams an `.EDT` and the challenge in `shared.json`, the challenges mod's save
  folder (OpenSWOS cea125ac) -- then opened on its page. Known online as SWOS 2020 knew it:
  category CUSTOM, its full name (`record_name`). `SWOS_SCN_IMPORT_TEST=<file.SCN>` or
  `=online:<server file name>` (with `--menu=swos2020/selectCategoryMenu`, `SWOS_HARNESS_TURBO=1`)
  imports one and prints its fields.
- **SWOS GALORE** (`src/united_galore.c`, mod `galore2020`, on by default; MODES -> SWOS GALORE):
  SWOS 2020's menu and its chart -- ALL TIME and MONTHLY (the last twelve months, round), seven
  a page with the average rating in stars (a highlight with no comment -- the site's "%0" -- by its
  file's name; NEWS ON DISCORD below); a pick downloaded (online-records `galore.download`: the server's
  folders are case-sensitive, the name as it spells it) and shown in the viewer, its scene alone
  (OpenSWOS's `ModApi_ViewHighlights`, copied to the save folder as GALORE.HIL). RATE and SHARE
  HIGHLIGHTS write there as SWOS 2020 did, after its SERVER LOGIN (only while nobody is logged in
  this session -- SWOS 2020 showed it each time), sent on EXIT (a new or changed
  share also posts on Discord, ten highlights a post at most -- the relay refuses more; `SWOS_GALORE_NO_DISCORD=1` keeps a test quiet) -- what could not be sent is
  said after the screen closes. Unsharing removes the row; the site has no request that removes the
  uploaded file. A share with no file on this computer is listed after the files (its name in
  yellow): view it (downloaded) or switch it off -- only SHARE OFF takes a row off the site (SWOS
  2020 deleted such rows at every EXIT). The imported menus link little for the keys and the pad: each screen links its own
  as it draws (SWOS 2020 did). A file the site does not have comes back as a web page: refused.
  `SWOS_GALORE_SCREEN_TEST=rate|share` opens one (it writes for real).
  `SWOS_GALORE_TEST=<rank>` (with `--menu=swos2020/swosGaloreMenu`) fetches, downloads and plays one.
- **SWOS 2020's downloaded teams** (`src/united_onlineteams.c`, mod `onlineteams2020`, static):
  FUN CUP TEAMS and the lobby's CHOOSE YOUR TEAM. Two files SWOS 2020 downloads
  (`PROJECT_FUNCUP_ARCHIVE`, a 7z of `customs-<NAME>.edt` + `.txt`; `PROJECT_ONLINE_CUSTOMS`,
  `CUSTOMS.EDT`) are asked for once the menus are up and after each log-in (not applied under an open
  lobby), kept in the save folder's `mods/onlineteams2020/` and read from there offline. Their teams
  are **memory team packs** (`TeamPacks_SetMemory`, include/team_packs.h).
  - **FUN CUP**: a pack a file, numbers 240.. in the files' name order, so CHOOSE TEAMS' FUN CUP
    TEAMS row (the TEAM PACKS row) shows SWOS 2020's `selectFunCupTeams` screen (four files; "OTHER
    TEAMS" in a free slot when mods or worlds bring more) and the teams list and play like any
    other. **Online** the matchmaking server's list cannot name them (it answers UNKNOWN): for a
    memory pack's team the lobby takes that as unverified, but only when `CustomTeam_Allowed` finds
    the team in this game's own file -- a doctored or older file is refused. Both players need this
    build and the same file; an older build refuses such a team (`NETPLAY_COMPAT` not raised:
    nothing a match plays by changed). A saved competition names these teams by number: a file added
    to the archive ahead of another moves it.
  - **The lobby's CHOOSE YOUR TEAM** (`OnlineMenus_SetTeamChooser`; menu `united/lobbyTeams` in the
    mod): SWOS 2020's layout -- CLUB, NATIONAL and ORIGINAL CUSTOM TEAMS, ONLINE CUSTOM TEAMS (in
    EDITED CUSTOM TEAMS' place) beside FUN CUP TEAMS, and MY CUSTOM TEAM (the three slots; grey
    with none filled), which replaces the slots screen the lobby used to open first.
  - **ONLINE CUSTOM TEAMS**: pack 239, listed nowhere else (`hidden`). Each team there is a database
    team with names, kits and the like changed, so the one picked is made that
    (`CustomTeam_FromTeam` by its players, then `CustomTeam_Resolve`): the server and the other game
    check it as any custom team, and the other player needs no file. A team that is no database
    team's is refused.
- **SWOS 2020's speedrun screens** (`src/united_speedrun.c`, mod `speedrun2020`, on by default):
  MODES / COMPETE -> SPEEDRUNS opens SWOS 2020's SPEEDRUN (eight targets), a target's difficulty
  (SELECT TEAMS or the five preconfigured pairs -- OpenSWOS's, from 96/97's database, one per
  SWOS 2020 band: its were the PC game's TEAM.072 clubs; YELLOW / RED CARD teams only), the
  LEADERBOARD (style, target, difficulty, ten places a page), VIEW MY RECORDS (logged in: the
  player's rows at the style; UPDATE fetches again; RESET hidden, SWOS 2020 deleted the rows) and
  LATEST RUNS (the log-in group's newsMenu, now drawn, with its NEWS ON DISCORD). Runs through OpenSWOS's `speedrun`
  service; the boards through online-records (`speedrun.board / mine / news`: SWOS 2020's
  swosapi_v3; a board is asked again each time it is opened). Boards by SWOS 2020's game style
  (0 PC DOS, 1 AMIGA, 3 AMIGA 60 FPS, 4 XBOX, read for XBLA, whose own runs are not sent yet -- `record_style`; SWOS-API's `UnitedRecords_Style`
  has no 60 FPS); no speedrun in MOON SOCCER, as there. An opponent's own goal counts toward
  1 / 3 / 10 GOALS, as the score did in SWOS 2020. A run sent whose record ranks in its board's
  first fifty is posted on Discord (SWOS 2020's PHPManager post, sent through the relay as type
  "speedrun": discord_proxy.php must know it; `[mod.discord2020] post = off` keeps it quiet,
  `webhook` sends it to a test channel). TACKLE is SWOS 2020's rule since OpenSWOS 35e741dd (a goal with your
  tackle the last thing before it), and a preset run sends its difficulty.
- **Pitch decals** (`src/mod_pitchdecals.c`, static, in `src/fork_mods.inc`; docs/MODS.md §10.5): a
  data mod's `"pitch_decals"` -- a pitch replaced, pictures on the grass, the goals' fronts -- drawn
  on the game's own PC / Amiga pitches, each behind one of that mod's settings. Written to be
  OpenSWOS's too (nothing in it is SWOS United's). The first user is Redhair's DLC Component System.
- **SWOS 2020's live matches in LIVE CAST** (`src/live_cast_fork.inc`, OpenSWOS's `src/live_cast.c`
  includes it at its end through its `LiveCastFork` hooks): the matches live on SWOS 2020's livestream
  server (swos.eu, `PROJECT_LIVE2020_*`) after the recorder's own in LIVE CAST's list, watched in the
  replay viewer as the recorder's are. SWOS-API's `united_live2020.c` lists them (`/api/live`) and
  carries a match's stream (`/watch/<id>`, a WebSocket on the plain port); the .inc turns it into
  the .SRP's META (teams, worn kits, line-ups, pitch, game style, the picture's size) and frames
  (world positions from SWOS 2020's camera and screen positions, the simulation camera scaled back
  from its 480-wide picture, the PC's sprite numbers less 114, 78 a frame at most). Only matches
  being played are listed (not those still in their lobby), with score and minute; the stream
  starts at its live edge, so LIVE CAST waits for 5 frames, not 50, and keeps 1 s behind, not 3.
  No sound comes with it; a match is watched from where it is when joined. Live matches only: the
  archive is swos.eu's in the browser.
- **MATCH INFO** (`src/united_matchinfo.c`): a click on a player's name -- the online list
  (with SWOS 2020's hint), the lobby's PLAYERS column (their GO goes down while they look, and
  comes back) and RANKINGS -- opens SWOS 2020's matchInfoMenu: PLAYER (playerInfoMenu), RANKED
  MATCH (oooInfoMenu), LEAGUE / TOURNAMENT (tournaInfoMenu, `UnitedMatches_BrowseTournaments`:
  the same menu SELECT A MATCH picks from, here to look at). The id from
  `api/rankings/users`, `api/user-details`, each running tournament's matches; open ranked
  matches need the player's own key, so only their own are shown there, and it is slow (over
  14 s: a 660 KB ranking, then a call a tournament). The asking runs on a thread of its own: the
  game never stops for it, the menu says LOADING. `SWOS_UNITED_TEST_INFO=<name>[:p|o|t]` with
  `--menu=swos2020/matchInfoMenu` opens one.
- **IMPORT FROM SWOS 2020** -- the static `teamimport2020` mod (`src/mod_teamimport2020.c`, its
  overlay `bin/mods/teamimport2020/data_json/menus/swos2020/selectMyCustomTeams.json`: the game's
  menu and five entries; its onDraw calls OpenSWOS's `CustomTeam_SlotsDraw`). The fetch and the
  conversion are `src/united_teamimport.c`, behind `Account_TeamImport*` / `ACCOUNT_HAS_TEAM_IMPORT`:
  the logged-in player's `<USER>.TEAM`, `_2`, `_3` from `PROJECT_SWOS2020_TEAMS`, converted like
  any raw record in a slot. Empty slots first; a team already in a slot is left alone; too few
  empty slots asks DO YOU WANT TO OVERWRITE..., and NO still fills the empty ones. Teams are found
  by their players alone; one that cannot be verified is refused: `'NAME' CANNOT BE IMPORTED.
  PLEASE CREATE IT MANUALLY.` `SWOS_UNITED_TEST_IMPORT=<name>[:y|n]` imports another player's and
  answers for you.
- **Custom teams and the worlds**: each is checked against the database it came from -- OpenSWOS's
  rule since c0beebae (docs/CUSTOM_TEAMS.md §4), replacing the first "a custom team is always
  96/97's" (2026-11-04; the owner, 2026-11-07: United plays the worlds too). A 96/97 custom team
  plays with a world on; one made from a world's club plays while that world is.
  `SWOS_WORLD=2627 --custom-team-selftest`: 4,103 teams.
- **Bans** (`src/online_account_united.c`, `United_Banned`): SWOS 2020's list, `PROJECT_BAN_LIST`
  (`NAME, MODE, *`), read at each log-in on either site. ALL LOG IN stops the log-in after the
  password. RANKED MATCHES / FRIENDLY MATCHES: OPEN LOBBY refuses that choice alone, and the HOST's
  game refuses a banned joiner (`Account_JoinAllowed`), since a joiner cannot see what a game is
  for. League / cup is never affected. No list, no bans, as in SWOS 2020.
  `SWOS_UNITED_BANS_TEST="NAME, MODE;..."` adds lines for a test.
- **A cup tie's second leg** -- now OPENSWOS's rule (e6fb5181, its NETPLAY_COMPAT 12; `src/netplay_lobby.c`,
  `leg_carry`; docs/NETPLAY.md): after a
  completed first leg each game reads its injuries and sendings-off off the match into both
  teams' `cardsInjuries` (both played the same match, so nothing is sent), by `playerIndex`, a
  substituted player too. SWOS 2020's rule: in the eleven, a sending-off or an injury past a knock
  (level 2+) refuses GO (`NetplayLobby_SetReady`), START, and hides CONFIRM on the team screen;
  a knock plays. Cleared after the second leg. The team stays for the second leg (ours: another
  would leave the injuries behind). `SWOS_LOBBY_TEST_LEG=<side>:<file index>:<status>,...`
  on BOTH games forces one; file index, not line-up slot.
- **GO stays confirmed** when the other player changes their side (SWOS 2020's): the static
  menus2020 mod's `lobbyKeepsReady` (OpenSWOS's lobby takes GO down without it).
- **display2020** (`src/mod_display2020.c`, a mod: MODS -> SWOS 2020 MATCH DISPLAY, on by default,
  togglable): SWOS 2020's match display in three parts -- the scoreboard at the top left (minute,
  both kits, score, its scores mode 4; the game's own clock left out, the player's name top right),
  the result band smooth instead of the Amiga's checker, and the kits beside the score in the band.
  Drawn over the picture through gfx.h (GPU presenter and SDL renderer alike) from the mod hooks
  spritesBegin / spriteDraw / frameKept / frameDrawn: nothing the match keeps, hashes or records
  changes. Was Playa's discord-hooks `match_scoreboard.c` + `[video] scoreboard` (SDL renderer only).
- **SWOS 2020's online screens** (`src/online_menus_fork.inc`, United's own file): the MATCH MAKING
  table, the lobby (LOCATIONS, stars, GO's tick and cross, TEAM DB), CHOOSE GAMEPLAY's buttons, the
  join / accept sounds, "USING <pad>", the Discord match's start and end. OpenSWOS's
  `src/online_menus.c` includes it at its end and calls it through its `OnlineMenusFork` hooks
  (docs/MODS.md §25) -- United no longer edits that file. Settings: `[mod.menus2020] accept_sound`
  (was `[netplay] ...`).
- **discord2020** (`src/mod_discord2020.c`, `include/live_ticker.h`; a STATIC mod): SWOS 2020's
  LIVE TICKERS and LIVE SCORE BOARDS through sensiblesoccer.de's `discord_proxy.php`
  (`PROJECT_DISCORD_PROXY`). It hears the match only through OpenSWOS's mod hooks for an online
  match as played (`netFrame`, `matchMoment`, `soundEvent`, `netConfirmed`: what a rollback takes
  back is never posted); the lobby calls `LiveTicker_Begin` / `End`. `[mod.discord2020] post`
  (on/off; was `[netplay] discord`), `webhook` (a test channel for every post; was
  `[netplay] discord_webhook`; or `SWOS_DISCORD_WEBHOOK`); `SWOS_DISCORD=0` for a run. Test:
  `HOST_ENV="SWOS_DISCORD_WEBHOOK=http://127.0.0.1:9/hook" scripts/netplay_lobby_test.sh` and read
  the host log's `[ticker]` lines.
- **Tests**: `SWOS_UNITED_LOGIN=TESTER1 SWOS_UNITED_ACCOUNTS=$PWD/.test-accounts` logs in at
  start; `SWOS_UNITED_DRY_RUN=1` sends no result and creates no match (logs what would go,
  without the key); `SWOS_UNITED_TEST_SELECT=1` presses SELECT MATCH. Through
  OpenSWOS's relay test, with game data from an OpenSWOS checkout:

      A="SWOS_UNITED_ACCOUNTS=$PWD/.test-accounts SWOS_UNITED_DRY_RUN=1"
      SWOS_ASSETS=../OpenSWOS/bin HOST_NAME=TESTER1 JOIN_NAME=TESTER2 RELAY=0 RECORD=1 \
        HOST_ENV="$A SWOS_UNITED_LOGIN=TESTER1 SWOS_LOBBY_MODE=ranked" \
        JOIN_ENV="$A SWOS_UNITED_LOGIN=TESTER2" scripts/relay_test.sh

  (`SWOS_LOBBY_MODE=league SWOS_UNITED_TEST_SELECT=1` for league / cup.) A run without the dry
  run changes the testers' real records: ranked matches move their SRN.
- **Test accounts** (TESTER1, TESTER2 on sensiblesoccer.de; the site's ticker leaves them out):
  their passwords are in `.test-accounts` at the checkout's root, `user:password` a line,
  gitignored -- never in git, a log or a commit message.

- `third_party/swos-api` -- submodule, github.com/SWOS-United/SWOS-API (private for now): **the
  home of SWOS United's online API, both sides** -- the website's `/api/*` endpoints and the
  game's client for them (the lead developer, 2026-11-07). New endpoints and client code go
  THERE, never in this repository's `src/`, which only calls the client. The API is documented
  in its issues (log-in `POST /api/auth/key`, `api_key` with every call; users, rankings,
  seasons, tournaments, matches). Started afresh 2026-11-07 (46ae08c): SWOS 2020's old API, its
  `php_manager`, is SWOS 2020's and stays in its own repository. Secrets never in git: ignored
  files with a `.sample` beside each (its README).
- `.gitmodules` lists it beside OpenSWOS's submodules: a merge that brings a new upstream
  submodule keeps both entries.

## The Amigas (from OpenSWOS, 2026-12-27)

- **ECS / OCS**: `make -f Makefile.amiga OCS=1` -> `bin/SWOS2_OCS`, `dist/SWOS-Amiga-ECS.zip` (docs/MODS.md §7).
- **AmigaOS 4** (PowerPC, walkero's port): `scripts/build_os4.sh` -> `dist/SWOS-AmigaOS4.lha`, in a Docker image.
  It includes `fork.mk` as the other SDL builds do (mbedTLS, SWOS-API's client, the 7z decoder); mbedTLS's
  random numbers there are `src/united_os4.c`. Never run by us: it needs somebody with an OS4 machine.
- **68k netplay**: `make -f Makefile.amiga NETPLAY=1` (docs/AMIGA_NETPLAY.md): direct IP only
  (`--menu=p2p/p2pMenu` on the PC), 96/97 and the AMIGA style, a 68060 at least. No log-in, matchmaking, ranked
  matches or LIVE CAST. NETPLAY_COMPAT 32. **A match rule under `#ifdef SWOS_SDL_BUILD` parts the two games**: write
  `|| defined(SWOS_AMIGA_NETPLAY)` (the online kits and KICK-OFF BACK were that), then
  `scripts/amiga/net_test.sh`, which plays a PC against FS-UAE and posts nothing on Discord.

## Its identity (2026-10-31)

`include/project_identity.h`: SWOS United, tag `SWOS_UNITED` / GGPO session `swos_united` (not
`SWOSUNITED`, which OpenSWOS sent before its 2026-10-18 rename -- old tester builds still do),
player folder `SWOSU` (before 2026-12-05 `SWOSUnited`, moved over once) / `~/.swosunited`, matchmaking server **online.swos.eu** (Redhair's
new machine, 2026-10-31; its checkout pulls this repo with a READ-ONLY deploy key,
"online.swos.eu deploy: SWOS-United (read-only)", through an ssh `Host github-swos-united`
alias). us.swos.eu, his older machine, ran OpenSWOS's matchmaker until online.openswos.net
replaced it. OpenSWOS's admin login (SWOS_ADMIN_*) is online.openswos.net's ONLY -- never send
it to any swos.eu host.
Setting the server up from scratch: `docs/SERVER_SETUP.md` (this fork's own; its nginx site is
`packaging/server/nginx/online.swos.eu.conf`).
