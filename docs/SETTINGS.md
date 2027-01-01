# Settings, command line and display

Everything you can change: the settings file `SWOS.ini`, the command-line options, and the
display options (render modes, scaling, CRT effects). The keys and buttons are in
[PLAYING.md](PLAYING.md).

## Running

Launch the binary from anywhere — the program automatically `chdir()`s to
its own directory so `data/`, `grafs/`, `sound/`, and `save/` resolve
correctly. `stderr` is auto-redirected to `SWOS.log` next to the binary
(set `SWOS_NO_LOG=1` in the environment to disable).

### Settings file (`SWOS.ini`)

#### Where it lives

`SWOS.ini` is **not** kept next to the binary — it goes in a per-user
game folder, alongside your `save/` directory and `SWOS.log`. Install
directories are frequently read-only (Program Files, `/Applications`,
a Gatekeeper-quarantined bundle), so config and saves live where the
user can always write:

| Platform | Folder |
|----------|--------|
| Windows (incl. Cygwin) | `%USERPROFILE%\Documents\SWOS\` |
| macOS                  | `~/Library/Application Support/SWOS/` |
| Linux / other Unix     | `~/.swos/` |
| WebAssembly            | `/SWOS.ini` in the IndexedDB-backed mount (mirrored to `localStorage`) |

So on Windows the full path is
`C:\Users\<you>\Documents\SWOS\SWOS.ini`, with saves in
`…\Documents\SWOS\save\`. The folder is created at startup. If it
can't be determined or created (no `%USERPROFILE%` / `$HOME`), the game
falls back to the current directory, which is how a dev run from `bin/`
ends up with a local `./SWOS.ini`.

#### How it's applied

Resolution order at launch is: **defaults → SWOS.ini → command-line
flags** — a flag always wins over the file, but a value you only set in
the file (or via runtime keys like `+`/`-`, Alt+Enter, or the arcade F2
service menu) is remembered.

The file is created complete, with comments, if it doesn't exist. On
exit, any keys a newer build added are **appended** — your hand-edited
values and comments are never rewritten or reordered.

#### Full key reference

```ini
[video]
renderer=accel        ; accel (the GPU presenter, else SDL's) | sdl | software
vsync=off             ; on | off — accel renderer only
subpixel_scroll=on    ; on | off — smooth sub-pixel scrolling (see below)
scaling=sharp         ; sharp | smooth | pixel_perfect — how the frame is scaled (see below)
crt_mask=off          ; off | aperture | slot | scanlines — synthetic CRT
                      ; shadow mask over the finished frame (see below)
crt_mask_strength=45  ; 0-100 — how dark the grille's off-phase gets
crt_vignette=0        ; 0-100 — darkens towards the corners, 0 = off
crt_corners=0         ; 0-100 — rounded-glass corner size, 0 = square
render_driver=auto    ; auto | opengl | direct3d11 | direct3d | software-backend
                      ; auto = SDL default (D3D11 on Windows). Use opengl if
                      ; replays/attract run in slow motion on Windows.
fullscreen=off        ; off | desktop | exclusive
scale=auto            ; auto | 1x..8x window scale (windowed only): auto the most whole times the monitor takes
resolution=auto       ; WxH (e.g. 2560x1080) drives the render aspect, or
                      ; auto for the desktop. Need not match the monitor.
screen=0              ; monitor index to open on, 0 = primary. Auto-clamped.

[audio]
mode=mono             ; mono | stereo

[general]
language=en           ; en | de | fr | es | it | nl -- also OPTIONS -> LANGUAGE (from the next start)
currency=pound        ; pound | dollar | euro
world=9697            ; the football world: 9697 (Sensible World of Soccer 96/97) | 2627
                      ; (World 2026-27, if installed); OPTIONS -> WORLD sets it, from the
                      ; next start; a save and an online match are played in the world
                      ; they were made in

[gameplay]
style=amiga           ; amiga | dos | xbla | amiga60 | moon — the Amiga release (50 FPS);
                      ; the PC release (70 FPS physics, timers and formations, and its 320x200
                      ; view); XBLA, the Xbox 360 game as it plays (60 FPS; it took the XBOX
                      ; style's place on 2026-11-30, and xbox is still read as its name);
                      ; or SWOS 2020's AMIGA (60FPS) or MOON SOCCER (section 10). OPTIONS ->
                      ; GAMEPLAY sets it; online, a match plays the host's.
kickoff=forwards      ; forwards | any — offline, a kick-off's first touch: forwards or
                      ; sideways as the originals, or any way, backwards too, as SWOS 2020.
                      ; OPTIONS -> RULES: KICK-OFF. Online the lobby's KICK-OFF decides
                      ; (ANY WAY unless the host turns it, or a league or cup match's
                      ; competition says).

[graphics]
clash_kits=true       ; SWOS 2020's GK/REF CLASH KITS (src/clash_kits.c): when either team
                      ; wears a dark kit (black, blue, burgundy), both keepers wear green
                      ; (grey if a team wears green) and the referee yellow (light blue if a
                      ; team wears yellow). Drawing only: no effect online. On by default, as
                      ; in SWOS 2020 (false: the original's colours); APPEARANCE OPTIONS ->
                      ; GK/REF CLASH KITS. Not with the Jaguar's sprites; SDL only

[dos]                 ; PC-only extras (Amiga is the definitive version)
directory=grafs_dos   ; folder under bin/ to load the DOS assets from
graphics=false        ; true | false — render the DOS-version graphics

[arcade]              ; coin-op mode (PC-only). See docs/ARCADE.md
enabled=false         ; true | false — boot straight to attract mode, no menu
mode=GOLDEN GOAL      ; arcade game mode (F2 service menu)
game_seconds=45       ; 10..600
golden_goal=true      ; true | false
penalties_on_draw=true
goal_replay=true      ; replay each goal (the engine's AUTO REPLAYS)
attract_audio=music+sfx  ; music (HERO only) | sfx (reel crowd only) | music+sfx
gameplay=amiga        ; amiga (50fps feel) | dos (70fps); also picks the
                      ; attract_mode/<mode> reels
key_p1_credit=5       ; cabinet key bindings, SDL key names. MAME layout:
key_p1_start=1        ; 5/6 = coin P1/P2, 1/2 = start, F2 = service
key_p2_credit=6
key_p2_start=2
key_service=F2
```

Everything in `[arcade]` except `enabled` is also editable in-game from
the F2 service menu, which writes changes straight back to `SWOS.ini`.

#### `[chat]` (online matches)

```ini
[chat]
quick1=Good luck, have fun!   ; the keys 1 .. 9, 0 send these in an online match
quick2=Nice goal!             ; (TAB: chat on/off, F3 hides the chat).
...                           ; Empty: that key sends nothing.
quick0=GG
```

#### `[mods]` and `[tweaks]` (docs/MODS.md)

```ini
[mods]
enabled=classics, hall   ; mods to play with, by folder name, first first (a file two have
                         ; comes from the first). DLC: folders in mods/ beside SWOS.ini
disabled=                ; the game's own (canonical) mods to turn off; they are on by default

[tweaks]                 ; changes to the original's behaviour, off by default, off line only
cpu_cards=false          ; the computer's players are booked and sent off too
no_teammate_tackles=false       ; a team-mate leaves your player on the ball alone
tackle_controlled_player=false  ; fire slides the player you control, not a nearer team-mate
```

OPTIONS -> MODS turns each mod on or off (from the next start) and writes `[mods]`.
`--mods=a,b` sets the mods for one run without saving them. A DLC mod that is not cosmetic
keeps MULTIPLAYER off. Every tweak is off online and in the test rigs.

### Command-line options

```
-f, --fullscreen          Shorthand for --fullscreen=desktop. Off by
                          default. Toggle at runtime with Alt+Enter.
--fullscreen=<desktop|exclusive|off>
                          Fullscreen mode at startup. Off by default.
                          'desktop' = borderless letterbox over the
                          current desktop, no resolution change. Fast
                          to toggle; on Windows XP the taskbar can
                          occasionally show through this borderless
                          window.
                          'exclusive' = true fullscreen, in the desktop's
                          own resolution. Always covers the taskbar (the
                          XP fix). Slower toggle, may flicker on
                          multi-monitor rigs.
--scale=<auto|1..8>       Windowed pixel scale at startup. Default: auto.
                          Adjust at runtime with the + and - keys.
--renderer=<accel|sdl|software>
                          Choose the renderer. Default: accel.
                          'accel' is the GPU presenter (docs/RENDERING.md),
                          or SDL's renderer where it cannot start; 'sdl' is
                          SDL's hardware renderer (D3D / OpenGL / Metal),
                          as before the GPU presenter. 'software' is a CPU-only
                          fallback for hosts where the hardware path
                          misbehaves.
--subpixel=<on|off>       Smooth sub-pixel scrolling. Default: on.
                          The game draws at whole-pixel camera positions, so a
                          true scroll of 1.5 px/frame steps 1,2,1,2. This shifts
                          the presented frame by the fractional remainder.
                          Quantised to whole output pixels, so it never blurs;
                          inactive at 1x window scale, where there is no
                          sub-pixel resolution to use. Turn off to compare.
--scaling=<sharp|smooth|pixel_perfect>
                          How the frame is scaled to the window. Default:
                          sharp. A fullscreen scale is rarely a whole number
                          (1080/272 = 3.97), so a plain nearest copy gives one
                          source pixel 4 output pixels and its neighbour 3 —
                          uneven text, clock digits and shirt numbers. 'smooth'
                          pre-multiplies the frame by a whole number first and
                          resamples only the leftover fraction; 'sharp' is the
                          old single nearest copy. Both are identical at a
                          whole-number scale, which is every windowed scale, and
                          'smooth' needs a hardware renderer.
--vsync=<on|off>          Sync frame presents to monitor vblank.
                          Default: off. Only meaningful with
                          --renderer=accel. Turn on if you see screen
                          tearing; the manual 50 Hz game-tick pace
                          runs as a backstop regardless.
--audio=<mono|mixed|stereo> The Amiga sound: one, half wide, hard left/right. Default: mixed.
                          The Amiga's 4 audio channels are hard-panned
                          (1,2 → left, 0,3 → right) by Paula, which
                          sounds lopsided on most modern speakers /
                          single-speaker laptops. 'stereo' restores
                          the original Amiga panning if you'd rather
                          hear it that way (e.g. on headphones).
--dos-graphics=<on|off>   Render the DOS-version graphics (from bin/grafs_dos)
                          instead of the Amiga graphics. Default: off.
                          PC-only extra; the Amiga look is the default.
--gameplay=<amiga|dos|xbla|amiga60|moon>  The gameplay style, as [gameplay] style.
--dos-gameplay=<on|off>   DOS gameplay tuning — 70 FPS physics/timer rates
                          instead of the Amiga's 50. Default: off. (--gameplay=dos)
--dos-dir=<folder>        Folder under bin/ to load the DOS assets from.
                          Default: grafs_dos.
-h, --help                Show usage and exit.
```

There is deliberately **no `--arcade` flag** — arcade mode is enabled only via
`[arcade] enabled=true` in `SWOS.ini`, so a cabinet can't be knocked out of
coin-op by a stray command line. Every other `[arcade]` key is adjustable
in-game from the F2 service menu.

#### Choosing a render mode

SWOS' game logic runs at a fixed 50 Hz (the original PAL VBlank rate).
How smooth that looks on a given monitor depends on whether each frame
present aligns with the display's refresh:

| Monitor refresh | Suggested flags                              | Result                                                                                       |
|-----------------|----------------------------------------------|----------------------------------------------------------------------------------------------|
| 50 Hz           | `--vsync=on`                                 | Perfect 1:1 pacing. Each game frame lands on a vblank.                                       |
| 60 Hz / 75 Hz   | default (`--vsync=off`) or `--vsync=on` if you see tearing | Manual 50 Hz pace gates the game; the 50 → 60 pulldown is inherent.              |
| 144 Hz / 240 Hz | default                                      | Same as above; the manual pace fills the slack between vblanks.                              |
| Buggy hardware backend | `--renderer=software`                  | Drops to the CPU path. No monitor sync, manual pace only.                                    |
| Any refresh that is an exact multiple of 50 (100 / 150 / 200 / 300 Hz) | `--vsync=on` | Every game frame gets a whole number of refreshes — pacing is exact. `SWOS.log` says which case you are in. |

**If motion still is not perfectly fluid, it is probably not pacing.** The game
advances the camera at a fixed 50 Hz and draws at whole-pixel positions, so a
long ball moves the view up to 5 px in one 20 ms step and a fractional velocity
renders as an alternating 1,2,1,2 px cadence. `subpixel_scroll` (above) smooths
the second of those; the first needs the render/logic decoupling designed in
`docs/AMIGA_60.md`. `SWOS.log` reports the detected refresh rate, whether vsync
actually engaged (a driver or control panel can silently drop it), and whether
the refresh is an exact multiple of the game's pace.

### CRT effects

A modern panel draws SWOS's 336x272 as huge, razor-sharp squares. The `crt_*`
settings put back what an arcade tube did to the picture:

| setting | effect |
|---|---|
| `crt_mask=aperture` | vertical RGB phosphor grille (Trinitron-ish) |
| `crt_mask=slot` | aperture plus row-staggered slots — a shadow mask |
| `crt_mask=scanlines` | scanlines only, one to each row of the game's pixels at any window size: its lower half a quarter darker, as swos.eu's replayer; `crt_mask_strength` is not used |
| `crt_vignette` | darkens towards the corners |
| `crt_corners` | rounded glass edge |

All default off. The mask, vignette and corners fold into **one** pre-built
texture that is multiplied over the finished frame, so the cost is a single
full-screen draw no matter how many are enabled — the approach CannonBall-SE
uses to hold 60 fps on a Pi2 without a shader. Because it is a multiply, black
stays black and the grille shows in the mid-tones, which is what reads as "CRT"
rather than merely "dark". The texture is built at output resolution so the
grille lands on whole screen pixels.

This is presentation only: it runs on the finished frame and cannot affect the
simulation, so it is safe to leave on for replays and recordings.

**Uneven pixels are a different problem from uneven pacing.** The game renders
272 rows, and a monitor is almost never a whole multiple of that — 1080/272 =
3.97 — so scaling the frame with a plain nearest copy hands one source pixel 4
output pixels and its neighbour 3. Nothing moves, but text, clock digits and
shirt numbers look subtly wrong. `scaling=smooth` fixes it without
black bars or cropped rows: the frame is first blown up by a *whole* number with
nearest — exact NxN blocks, no error — and only the leftover fraction (3.97/4 =
0.99) is resampled. Both passes run on the GPU off the same single upload, so
the cost is one extra blit; measured at 3440x1440 it is 0.33 ms of a 20 ms
frame, and it drops the edge-placement error from 0.42 to 0.10 output pixels.
`SWOS.log` reports the factor it chose. `scaling=sharp`, the default since 2026-12-08, is the
single nearest copy: hard pixels, exact in a window that is a whole number of times the game's
picture. The setup writes `sharp` with a window, and with a full screen that a whole multiple fills (include/picture_fit.h, the main screen's size; Windows only), else `smooth`.

### The launcher's options (launcher options, agent A)

The SWOS United Launcher (a SWOS 2020-style front end) set these with SWOS 2020's command-line
flags; each is now a `SWOS.ini` key and a row on a settings page (OPTIONS -> SETTINGS), or a
canonical mod's setting, so the launcher is not needed. SWOS 2020's flags still work, as it
passed them (`--help`).

WINDOW SCALE (`[video] scale`) is AUTO by default: the most whole times the picture, title bar and
borders included, fits the usable area of the monitor the window is on -- 3X for 484 x 272 on a
1920 x 1080 screen with a taskbar -- worked out again when the window moves to another monitor or
the picture changes size. VIDEO OPTIONS' row goes AUTO, 1X .. that most; a number bigger than the
monitor takes is never shown or used. Written `auto` or `2x`: a bare number is an older file's
(the game wrote the window's scale at every save), taken as AUTO once (2026-11-25).

On the OPTIONS pages, as in the original game, only fire changes a value: a press one step on,
held it runs on (after 0.4 s, then every 0.15 s; not on the rows that open a screen or move the
window). The stick only moves between rows -- left and right do nothing there, so a shaky stick
cannot change a value (2026-11-25). Each change is logged with its value before and after.

MONITOR (VIDEO) shows the monitor the game is on, its number and size ("2: 1920X1080"), and moves
the window there at once -- centred, fullscreen staying fullscreen, AUTO's scale that monitor's --
and the game opens there from then on (`[video] screen`, 0 the first). A window dragged to another
monitor is remembered the same way. With one monitor there is nothing to pick. The start's log
lists the monitors (`[video] monitor N: "name" WxH at x,y`).

SCALING SHARP PIXELS shows the picture only ever a whole number of times its size (the biggest the window
or screen takes), so every pixel is square and as big as the next; what it does not fill is
border, the menus' backdrop behind it. SOFT PIXELS fills the window, resampled evenly (2026-11-25).

Full screen, SHARP PIXELS takes the next whole number when the widened picture misses it by no more than 4
columns and 2 rows, and cuts those off evenly all round (2026-12-27): 484x272 shows 480x270 of itself,
4x on 1920x1080 and 8x on 3840x2160, without a border. Only what is shown: the frame, its screenshots
and the match are whole. A window is never cut.

PIXEL PERFECT is a third value, offered where it does something: full screen, WIDE FILL MORE PITCH,
and a screen SHARP PIXELS leaves a border on that takes 240 lines or more a whole number of times. A match
is then drawn in just those lines (from the next kick-off, online too: the match is computed in its
style's view whatever is shown), and of the menus their middle is shown as large. The three that reach
further -- the main menu, PLAY MATCH, the stadium screen -- have a layout for it, the original Xbox's
(docs/MENUS.md, `menus/240`):

| Screen | A match | |
|---|---|---|
| 1280x720 | 426x240 | 3x |
| 2560x1440 | 426x240 | 6x |
| 1366x768 | 454x256 | 3x |
| 1920x1200 | 384x240 | 5x |
| 3440x1440 | 572x240 | 6x |

Saved and used on a screen where it is not offered, it is SHARP PIXELS there and stays saved. The line under
the page says what the value comes to on this screen, and the log does (`[video] scaling=`).
`SWOS_TEST_FULLSCREEN=WxH` takes a window of that size for a full screen, to test one without having it
(with `[video] resolution` for its shape).

Taken at once: SMOOTH SCROLLING, SCALING and OUTPUT (each read at every frame or audio tick).
Only at a start: VSYNC (the pacing is set up by it), WIDESCREEN (the picture's width), RENDERER,
GAME GRAPHICS (the artwork). AUTO SAVE REPLAYS is taken at once too. PC TITLE MUSIC is
about the start itself: the next start's, no restart asked for. (SKIP INTRO had a row on GENERAL
until 2026-12-07; the intro is too short for a setting, so it always plays. `[general] skip_intro` is read past; `--no-intro` skips it for one run.) A change "from the next start"
(the note says FROM THE NEXT START) -- here, OPTIONS' LANGUAGE and WORLD, a mod in MODS -- is
remembered: leaving that screen by its EXIT then asks RESTART NOW / LATER, the same question
everywhere, and RESTART NOW starts the game again at once
(`Main_Relaunch`) where it can; where it cannot (the browser, phones),
nothing is asked.

| launcher option | `SWOS.ini` | in the game | |
|---|---|---|---|
| Resolution | `[video] resolution = auto \| WxH` | VIDEO: PICTURE SHAPE (ORIGINAL = widescreen false; AUTO, 4:3, 16:10, 16:9, 21:9, 32:9) | the render's SHAPE, not its size; from one shape to another taken at once (WIDE FILL STRETCH: the window's shape) |
| Game resolution | `[video] game_resolution = auto \| amiga \| pc \| xbla \| ogxbox` (`--game-resolution=`) | VIDEO: GAME RESOLUTION (AUTO, 336X272, 320X200, 320X256, 320X240) -- the WIDE FILL row while PICTURE SHAPE is ORIGINAL, the SCALING row while WIDE FILL is STRETCH (a stretched picture is always scaled smooth) | the PICTURE a match is drawn in when it is not widened: the style's own, 336x272, 320x200 or 320x256. The picture only -- the match is computed in its gameplay style's view; a smaller picture shows that view's middle, a larger one is mapped as MORE PITCH maps a wider one. From the next match; online too, each player their own (a picture taller than the view asks for an agreed draw width of 338, which animates its extra rows on both machines). ORIGINAL, MORE PITCH and STRETCH change at once (the window takes the shape) |
| Auto centering | `[video] auto_centering` | VIDEO: AUTO CENTERING | a window resized, maximized or moved goes back to the middle of the display it is on (SWOS 2020's controls.cpp); windowed only |
| Show FPS | `[video] show_fps` | VIDEO: SHOW FPS | the frames presented a second, top right, drawn over the picture (`src/fps_overlay.c`), never into the game's frame |
| News ticker | `[mod.ticker] speed = off \| slow \| normal \| fast` | GENERAL: NEWS AND TIPS TICKER (ON = slow, the default; OFF) | SWOS United's news line on the main menu; off hides it (EXTRAS' news lists stay); normal and fast in the ini only |
| Mouse cursor | `[input] mouse_cursor = system \| workbench2 \| workbench1` | GENERAL: MOUSE POINTER | SWOS 2020's `cursor1.bmp` / `cursor2.bmp` as the launcher numbered them, as pixel maps in `src/mouse_cursors.c` |
| Menu logo | `[mod.menus2020] logo = pixel \| hd` | APPEARANCE: MENU LOGO | the main menu's logo as its pixels, or drawn smooth at the window's resolution from `logo_hd.png` (`menu_extras.c`, `ModApi_SetMenuImageHD`) |
| Menu button icons | `[mod.menus2020] icons = on \| off` | APPEARANCE: MENU BUTTON ICONS | the buttons' icons (the main menu's, the online gameplay style buttons'), each in an icon well at the button's left (`menu_extras.c`), or none: the text centred in the whole button |
| Graphics | `[graphics] style = amiga \| dos \| 2020` | APPEARANCE: MATCH GRAPHICS | from the next start (the artwork is loaded at start-up) |
| Menu style | `[mod.dosmenus] look = amiga \| pc` | APPEARANCE: MENU BUTTON LOOK, and the PC menu shading mod's page | the look each start shows; F5 still flips it for the run. Unset: `PROJECT_MENU_LOOK_AMIGA` |
| Background image | `[mod.backgrounds] image = auto \| random \| off \| <file>` | the Menu backgrounds mod's page | `auto` the mod's own first picture, `random` one of every picture it lists, once a start. The launcher's "PC DOS" and "Amiga" were SWOS 2020's bg-images, not shipped: put them in `backgrounds/` |
| Stronger goalkeeper AI | `[tweaks] stronger_goalkeeper_ai` | GAMEPLAY: STRONGER KEEPERS | off line only; built with `PROJECT_TWEAK_STRONGER_GK` (project_identity.h) even when `PROJECT_TWEAKS` is 0 |
| Improved CPU tactics | `[gameplay] cpu_tactics = normal \| expert` | GAMEPLAY: CPU TACTICS | off line only (below) |
| No pause while loading | `[general] no_load_pause` | GENERAL: PRE-MATCH PAUSE | the stadium screen's 3 seconds before a match left out; off line only |
| Game style, VSync, window mode, monitor, menu cursor | as before | VIDEO / GAMEPLAY / APPEARANCE (menu cursor) | (they were there already) |
| PC DOS screen / Amiga screen | none of its own | GAMEPLAY: GAME STYLE | the 320 x 200 view is part of the PC DOS style (below) |

**CPU TACTICS = EXPERT** is SWOS 2020's `--improved-cpu-tactics` (options.cpp
`setTacticsVariables`): its "mozq v3" set of the twelve built-in formations, 4-4-2 to DEFEND, for
every team that plays one -- the computer's and the player's, named as SWOS 2020 names them (4132,
5131, ...). `src/tactics_expert.c` points `_teamTacticsTable[0..11]` at that set instead of copying
over the game's, and keeps the players' order by formation (`InitializeTacticsPositions`) with it,
so NORMAL gives back every byte as it was. The game's own code that writes through the table
(`InitUserTactics`, a style's `TacticsData_SelectRelease`) works on the game's own formations as it
always did: USER A-F stay copies of the game's 4-4-2. A match played online or by a test rig plays
the game's own whatever the setting (`TacticsExpert_MatchBegin`). `SWOS_CPU_TACTICS_TEST=1` checks
the swaps.

**PC DOS SCREEN.** SWOS 2020's `--screen-mode` 0 (the PC's 320 x 200) and 1 (the Amiga's 336 x 272).
Here the view belongs to the GAMEPLAY style: PC DOS plays in the 320 x 200 view, the others in the
Amiga's (`MatchViewEnter`; `[gameplay] style`). It is not a separate choice on purpose: the view
size is the SIMULATION's too (the camera, and so who is on screen and which player is picked), so a
view that differs from the style plays a different match -- the reason `[gameplay] view` was
removed (2026-09-29) and the handshake compares it (`P2P_RULE_DOS_VIEW`). `--view` still pins it
for replaying a recording made that way.

A mod setting with `"choices_from"` can name choices of its own in `"choices_first"` (mod.json):
offered after "off", before the folder's files (`src/mods_menu.c`) -- the backgrounds mod's `auto`
and `random`.

**Self-tests:** `SWOS_LAUNCHER_SETTINGS_TEST=1` (every value of these keys read and written back),
`SWOS_CPU_TACTICS_TEST=1`, `SWOS_FPS_TEST=1` (with `show_fps` on: the counter counted),
`SWOS_MOD_PAGE_TEST=<slug>` (a mod page's choices), and `--settings-menus-selftest` (every row
shows a value).

### APPEARANCE OPTIONS (DISPLAY until 2026-11-25): the SWOS United Launcher's look options (launcher options, agent B)

The launcher set these with SWOS 2020's command-line flags; they are now in the game:
OPTIONS -> SETTINGS -> **MATCH APPEARANCE** and **MENU APPEARANCE** (two pages since 2026-12-08;
`src/settings_menus.c`, `k_displayRows` and `k_menuLookRows`), each saved to
`SWOS.ini` at once and in force at once (`Platform_SetDisplayOptions`). All of them are drawing
only: no match state, no recording, no replay changes (`scripts/check_netplay_compat.sh`
unchanged), and an online match plays the same whatever either player has set. KIT COLOURS,
below, is the exception -- it decides which kits clash, and online both players' count -- so it is on
the RULES page as well (the same setting); GAME GRAPHICS, MENU BUTTON LOOK and MENU CURSOR moved here on
2026-11-24, PIXEL FILTER to VIDEO (beside SCALING; FILTER since 2026-12-12).

| row | SWOS.ini | SWOS 2020 / the launcher | what |
|---|---|---|---|
| MENU OPACITY | `[video] menu_opacity = 0-100` (100) | `--alpha-blending-menu=N` | in the menus, the buttons and boxes blended over the backdrop -- the backgrounds mod's picture, else the game's own backdrop -- at that opacity; their text and frames (SWOS 2020's colours 1, 2, 7, 9 and white) stay solid. Never a match. With a picture the GPU presenter blends (the palette's alpha, `src/shaders/present.glsl`); without one, or on SDL's renderer, the frame is blended on the CPU against the mask buffer the menus are drawn from |
| FILTER | `[video] pixel_filter = none \| xbrz \| super-xbr \| scalefx \| lq2x \| lq3x \| hq2x \| hq3x`, `[video] crt_shader = off \| easymode \| lottes \| lottes-flat`, `[video] crt_mask` (none, off, off) | SWOS 2020's `--filter` (LQ2X and LQ3X are its own; HQ2X and HQ3X follow the same rules, but compare colours as the original hq2x does, not in SWOS 2020's shorter way) | one look at a time: the pixels' steps rounded (XBRZ, SUPER-XBR, SCALEFX, LQ2X, LQ3X, HQ2X, HQ3X) or a CRT -- a shader (EASYMODE, LOTTES, LOTTES FLAT: crt-lottes without the curved glass) or a mask over the picture (SCANLINES, APERTURE; a `crt_mask = slot` shows as SLOT). The shaders are slang shaders the game brings, `bin/data/shaders`: libretro's, and LQ and HQ in `lqhq/` (the `README.md` in each: authors and licences; the game's own, with or without the Retro TV mod), drawn by the GPU presenter's slang chain (`src/pixel_filter.c`, `GpuPresent_SetOptionPreset`). A pixel filter leaves out what is finer than the game's pixels (the menus' backdrop, the HD logo, an upscaled cutscene); a CRT takes the whole picture. A mod's shader (Retro TV, or `SWOS_SHADER`) wins: while one draws the picture, FILTER offers only NONE and the masks, and a shader chosen before shows as RETRO TV, kept for when the mod is off; GPU renderer only, and a value whose preset is missing is not offered. Each pass is compiled once, on a thread of its own (the game goes on meanwhile), and kept in the player's folder, `shadercache/` (docs/RENDERING.md); a few seconds after the start the thread compiles FILTER's shaders ahead into it, so that the first choice of one is at once too. While one still loads, the row is greyed, shows LOADING... and the note line asks to wait. The masks work on SDL's renderer too. Until 2026-12-12 PIXEL FILTER: our own Simple2x / Scale2x / Scale3x on the CPU, gone (those names in SWOS.ini read as xbrz) |
| KIT COLOURS | `[graphics] kit_colours = extended \| original` (extended) | — | which kits are too alike, so that one team changes: extended judges by how alike the colours look (CIEDE2000, worked out by `scripts/gen_kit_variants.py`), original by the original's two tables. A net game plays extended only when both players have it on (the lobby; the match setup); a recording from before is played by the original's. From the next match |
| GK/REF CLASH KITS | `[graphics] clash_kits = true \| false` (true) | SWOS 2020's GK/REF CLASH KITS | with KIT COLOURS extended: the keepers in dark green, and when a team's shirt is too alike (CIEDE2000, as the kits) in the colour that differs most from both teams -- emerald or lime, else silver, else any colour; the referee in black, and when a team's shirt is too alike in the referee colour that differs most from both teams and the keepers (also when the keepers had to change to a colour too like black) (neon yellow, cyan, lilac, light orange; failing those, any colour): `scripts/kit_variants/kit_variants.json` "officials". With original: the keepers in green (grey if a team wears green) and the referee in yellow (light blue if a team wears yellow) when either team wears a dark kit (black, blue, burgundy), as SWOS 2020. `src/clash_kits.c`, as SWOS 2020: only the shirt (colour 8) changes, never the drop shadow. The original referee, black all over, is drawn as SWOS 2020's DLC referee-clashkit (his shirt in colour 8) while it is on; a DLC referee with such a shirt keeps his own. Drawing only, no effect online. From the next match |
| PITCH PALETTE | `[video] improved_pitch_palette = true \| false` (false) | `--improved-pitch-palette` | the wet and soft pitches' grass has two stripes of one colour in the original; SWOS 2020 lightens the second (its `pitchWetColorTable[7]` 72 -> 79, `pitchSoftColorTable[7]` 56 -> 62): here palette entry 9's green, DOS 36 -> 39 and 28 -> 31 (six bits), Amiga 9 -> 10 and 7 -> 8 (four). A pitch drawn from a map (the pitchmaps mod) keeps the map's colours. From the next match |
| REPLAY LENGTH | `[replays] match_length = original \| long` (original) | -- | how far back a replay in a match goes (`R`, and after a goal): the original's 19000 bytes (some 5 seconds; fewer players in the picture, longer), or SWOS 2020's 500 frames (10 seconds in the Amiga's style, 7 in the PC's). TEAM TRAINING's are always the long ones. The saved highlights are long either way; online there are none |
| KITS ON THE RESULT | `[mod.display2020] kits = on \| off` (on) | `--new-show-result` | the `display2020` mod, SWOS 2020 HUD display (canonical; OPTIONS -> MODS turns it on or off): each side's kit, 10 x 15, above its name on the result, at the end of the name that is by the score. Online the players' names are small under their teams', whatever this says |
| HUD BACKGROUND | `[mod.display2020] band = smooth \| game \| off` (smooth) | `--remove-darken-banner` | the scoreboard's box, the result's band and the match statistics' rows together: SHADED (smooth) darkened evenly, DITHERED (game) the game's own grid (the scoreboard in its checker), or OFF none (SWOS 2020's flag turns its darkening off) |
| STYLE ON THE RESULT | `[mod.display2020] style = on \| off` (on) | -- | the game style (AMIGA, PC DOS, XBLA, AMIGA 60, MOON) small under the result's score: every style runs at 60, so which one is played is no longer seen in how it moves |
| SCORE CLOCK | `[mod.display2020] clock = original \| compact \| full` (compact), and beside it the corner, `scoreboard = top-left \| top-right \| bottom-left \| bottom-right` (top-left) | `--new-scoreboard=1..4` | the score and the clock: the game's own (ORIGINAL: the corner is greyed), a small box, or -- FULL -- a row a side with its name, its kit and its goals, the minute under them and a second leg's aggregate after it. Whole-match replays and LIVE CAST show the same one (always in a top corner: the replay's own box is at the bottom); goal replays and highlights keep the game's. `scoreboard = off`, until 2026-12-29 SCOREBOARD's, becomes ORIGINAL |
| NAMES ONLINE | `[mod.display2020] names = players \| teams` (players) | -- | who is named on the FULL score clock in an online match, its replay and LIVE CAST; greyed with another clock. Offline the teams |

A row for a mod's setting shows MOD OFF while that mod is off. `--settings-menus-selftest`
checks the page's rows, the filters' answers (`PixelFilter_SelfTest`), purple's menu colour and
the pitch palette's green; `SWOS_MODS_ENABLED=display2020 SWOS_MOD_MATCH_TEST=1
SWOS_DISPLAY2020_TEST=1` plays a match and checks the band and kits were drawn as the settings say.

## Saves

**Where saves go differs by target**, because the two have different
constraints:

- **SDL** writes saves to the per-user folder described under
  [the settings file](#settings-file-swosini) — e.g.
  `%USERPROFILE%\Documents\SWOS\save\` — so an installed copy in a
  read-only directory still works.
- **Amiga** writes to `save/` in its drawer (`bin/save/` in a development
  tree, since FS-UAE mounts `bin/` as DH1: and the game's paths are relative
  to it).

Both are created automatically. The JSON save format is designed to move
between the two — it serialises *named fields* and semantic identities rather
than raw memory and pointers, so a save survives 32↔64-bit and LE↔BE. Copying
a `.CAR`/`.SEA`/`.PRE`/`.DIY`/`.HIL` across has been verified for league
careers; cup and tournament careers aren't fully cross-target tested yet.
See `docs/SAVE_FORMAT_JSON.md`.
