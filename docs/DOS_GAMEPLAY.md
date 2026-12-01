# DOS gameplay (70 FPS) support

> **Status (2026-11-30): XBLA, the Xbox 360 game itself, has replaced XBOX (section 11).**
> It plays every recording of that game frame for frame and has XBOX's value 2; section 9
> (XBOX, SWOS 2020's style 4, 2026-11-02 to 2026-11-30) is kept as the record.
> **(2026-11-02): a third style, XBOX (section 9).**
> **(2026-09-30): DOS implemented.** Written as the research + porting plan;
> the plan has landed. `src/dos_gameplay.c` (`ApplyGameStyle`,
> `DosGameplay_TargetFps`) switches the §3 constants, the formations
> (`TacticsData_SelectRelease`, 71e174a) and the §8.3 movement scale
> (`_gMoveDeltaScaleNum/Den` = 41/64); `platform_sdl.c` paces at
> `Platform_ActivePacingFps()` (70 Hz in DOS mode). It is selected by
> `[gameplay] style = amiga | dos` in SWOS.ini (or `--dos-gameplay=on|off`), and
> since 27c56b2 the style sets the **view** too (the DOS 320x200 view with DOS
> gameplay; `[gameplay] view` is gone, `--view=amiga|dos` still pins one). Online,
> a match plays the HOST's style (`GameplayStyle_Borrow`). The "plan" wording
> below is kept as the record of how.

The Amiga SWOS runs its match simulation at **50 FPS** (PAL VBlank); the DOS
version runs at **70 FPS**. SWOS is **frame-locked** — exactly one logic step per
rendered frame, no `deltaTime` multiplier — so to make the two versions *feel* the
same despite different frame rates, a set of physics/timer constants are
**pre-scaled per frame rate**. This doc captures which constants change and how,
so the SDL port can offer a DOS-gameplay mode (the `_gDosGameplay` flag /
`[gameplay] style = dos`; originally the reserved `[dos] gameplay=true`, which the
settings reader no longer knows).

Source of truth: **swos-2020** (`/mnt/c/Projects/GitHub/swos-2020`), the most
up-to-date reference, which patches every FPS-dependent constant at startup in
`src/options.cpp::setGameStyleVariables()`. (An older spreadsheet exists at
`D:\Projects\SWOS\DOS\2_code comparison table of 70-50-60FPS
version-r1.6.xlsx`, superseded by the source.)

## 1. Game-style / frame-rate selection

swos-2020 selects everything from one integer `m_gameStyle` (`options.cpp:89`,
default 0), set via `--game-style=N` / ini `gameStyle`:

| style | name | FPS | notes |
|---|---|---|---|
| 0 | **DOS** | **70** | native DOS tuning |
| 1 | **Amiga** | **50** | native Amiga tuning |
| 2 | Moon Soccer | 50 | Amiga physics, low gravity novelty |
| 3 | Amiga | 60 | experimental |
| 4 | XBOX | 60 | XBLA tuning (DOS keeper dist + strong keeper AI) |

**0 (DOS/70)** and **1 (Amiga/50)** are the two releases; **4 (XBOX/60)** was
OpenSWOS's third style from 2026-11-02 (section 9) until XBLA, the Xbox 360 game's own
rules, took its place on 2026-11-30 (section 11). 2 and 3 are reference points. The style→FPS map (`render.cpp::getTargerFPS()` 4620-4640,
`game.cpp:8927`) is `0→70, 1→50, 2→50, 3→60, 4→60`.

**For our port:** `_gDosGameplay` (`include/dos_mode.h`) selects DOS(70) vs
Amiga(50). It is **independent of `gDosGraphics`** (`[graphics] style`) — you
can run DOS gameplay with Amiga graphics or vice-versa — but NOT of the view:
since 27c56b2 the gameplay style also picks the DOS/Amiga view. Recommend a single
internal "game style" enum so 60 FPS modes can be added later.

## 2. Frame pacing (the game loop)

- DOS native tick was a PIT countdown of **17045** = "approximately 70 times a
  second" (`swos.asm:11705, 15522`). Amiga = 50 Hz VBlank.
- swos-2020 paces with a high-res busy-wait/`SDL_Delay`: delay =
  `perfFreq * factor / kTargetFps`, `kTargetFps` from the style
  (`render.cpp::frameDelay()` 4719-4806); menus fall back to 30 FPS.
- **Our port** drives the tick from `tick_timer_cb` / `_RunInt3HandlerThrottled`
  in `platform_sdl.c`, originally hard-coded to ~50 Hz (20 ms; throttle `< 18`).
  **Done:** the timer now runs at `1000 / Platform_ActivePacingFps()` — 70 Hz
  (~14 ms; throttle ~12 ms) when the DOS style is active. The multiplayer frame budget per mode (from
  swos-2020 `issue-list.txt`): `1000/50 = 20 ms` (Amiga), `1000/70 ≈ 14.29 ms`
  (DOS), `1000/60 ≈ 16.67 ms` (XBLA, as XBOX before it).

## 3. The per-FPS constant table (load-bearing)

All set in `src/options.cpp::setGameStyleVariables()` (lines ~1563-1843). Apply
these to the matching SWOS globals in our tree (they exist as data from
`SWOS2.s`/`Data.c`) in an equivalent `ApplyGameStyle()` called at match init.
Columns: **DOS 70 / Amiga 50** (60-FPS shown where relevant).

### Ball physics
| Constant | DOS 70 | Amiga 50 | 60 FPS | Meaning / consumer site |
|---|---|---|---|---|
| `ballGroundConstant` | **13** | **16** | 16 | Per-frame speed lost to ground friction; `UpdateBall: speed -= ballGroundConstant` (`swos.asm:110451`). Higher at 50 FPS to lose the same speed over fewer frames. |
| `ballAirConstant` | **4** | **10** | 10 | Per-frame speed lost while airborne (z>0) (`swos.asm:110467`). |
| `gravityConstant` (int32) | **3291** | **4608** | 3840 | Per-frame downward Z-velocity decrement; `UpdateBall: D3 -= gravityConstant` (`swos.asm:110579`). (Moon=2560.) |
| `pitchBallSpeedInfluence[7]` | **-3, 4, 1**, 0,0,-1,-1 | **-2, 2, 3**, 0,0,-1,-1 | (=Amiga) | Per-pitch-type ball-friction modifier added to `ballGroundConstant` (`swos.asm:110463`). Only the first 3 entries differ. |

### Goalkeeper
| Constant | DOS 70 | Amiga 50 | Meaning |
|---|---|---|---|
| `keeperSaveDistance` | **16** | **24** | Dive/save distance threshold (`ShouldGoalkeeperDive`, `swos.asm:106705`). |
| `dseg_11061B[8]` | `0x28000…0x60000` | `0x30000…0x68000` (or `0x28000…0x60000` "stronger AI") | Keeper reach/dive distance table, difficulty-interpolated (`game.cpp::KeeperAI` 484-519; consumer `swos.asm:106773`). DOS reacts at shorter range. |

### Timers / match-clock thresholds (all int16 `word` compares)
| Constant | DOS 70 | Amiga 50 | 60 FPS | Gates (asm site) |
|---|---|---|---|---|
| `GS_54_49` | **70**¹ | **49** | 59 | **Frames per in-game second** — clock accumulator reload (`swos.asm:97826`). The central clock-rate constant (see §4). |
| `GS_55_50` | 55 | 50 | 60 | `endGameCounter` reload, last-minute switch (`swos.asm:98021`). |
| `GS_27_22` | 27 | 22 | 27 | Ball defensive-Z threshold for goalie catch (`swos.asm:114226`). |
| `GS_110_100` / `GS_PT_110_100` | 110 | 100 | 120 | Penalty timer → `NextPenalty` (`swos.asm:101431`). |
| `GS_385_350` | 385 | 350 | 420 | Halftime-result stoppage timer (`swos.asm:118468`). |
| `GS_550_500` | 550 | 500 | 600 | `ballOutOfGameTimer` (`swos.asm:101968`). |
| `GS_660_600` | 660 | 600 | 720 | Auto-advance final/halftime result (`swos.asm:118450`). |
| `GS_825_750` | 825 | 750 | 900 | Kickoff stoppage → `PrepareForInitialKick` (`swos.asm:101465`). |
| `GS_GK_55_50` | 55 | 50 | 60 | `stoppageEventTimer` reload, ball still (`swos.asm:101710`). |
| `GS_275_250` | 275 | 250 | — | Half/full-time result-banner display length — `ShowResult`'s `30000` marker (`game_state.c`). Found by the replay rig; swos-2020 hard-codes 275 (`game.cpp:13024`). |
| `GS_165_150` | 165 | 150 | — | Stoppage result-banner display length — `ShowResult`'s `31000` marker. Found by the replay rig: a DOS recording sets `resultTimer` to 165 at a stoppage where we set 150. |
| `GS_PT_55_50` | 50² | 50 | 60 | Penalty keeper-still-down compare (`swos.asm:113363`). |
| `GS_SF_128__128` / `GS_SF_8000h__8000h` | 128 / 0x8000 | -128 / -0x8000 | — | Sign-fix constants (negative for styles 1-3). |

¹ **MEASURED, 2026-09-03: the DOS value is 70, not 54.** This row previously read
54, taken from swos-2020's `GS_54_49 = 69; // original = 54` (`options.cpp:1581`).
The recorded-game replay rig settles it against a real DOS recording
(docs/TESTS.md §5): `zkz-12065730` reaches game-minute 1 at frame 702 and minute 2
at frame 842 — **140 frames per game-minute**. The accumulator subtracts
`gameLenSecondsTable[0] = 30` per frame and reloads by `N`, so seconds advance at
`30/N` per frame and 60 of them take `2N` frames: **N = 70**. 54 would give 108
frames/minute, 69 would give 138. swos-port's independent decompile agrees
(`gameTime.cpp: kPcTicksPerGameSeconds = 70`) and its replay of this same corpus
passes. `dos_gameplay.c` now uses 70. The Amiga value is the clean **49** and is
unchanged.
² `GS_PT_55_50` DOS value happens to equal the Amiga value (50).

### Why a DOS-vs-Amiga difference needs proof

The DOS executable is a **static recompilation of the Amiga one** — same release
(SWOS 96/97), fifteen dwords standing in for the 68000's registers, non-portable
routines rewritten and the rest converted (SWOS-RE README, "DOS Version"). The
two therefore agree by construction, and the replay corpus measures that
agreement at thousands of frames. So every entry in the tables above is a
deliberate hand edit by whoever did the conversion, and anything NEW claimed as
a difference should be read twice and then measured: the recorded-game rig has
already dissolved two apparent differences that were really one constant
expressed at a different view height, and one table entry reached by adjacency
on one side and spelled out on the other.

### NOT differentiated (important)
- **Kick / pass / shot power** are the **same** for DOS and Amiga in shipping
  swos-2020 (`setDeltaZVariables`, `options.cpp:1490-1524`): `ballKickingSpeed=2208,
  highKickBallSpeed=2688, normalKickBallSpeed=2560`, banded `passingSpeed*`
  1536→2218. Only styles ≥3 (60 FPS) apply a ×1.2 boost. Do **not** rescale
  kick/pass power between 50 and 70.

### Differentiated — the formations (switched by `ApplyGameStyle` since 71e174a)
The DOS release re-tuned three of the twelve built-in formations, and
`GetPlayerPrice` walks the tactics table for every player, so this is a
gameplay difference that reaches player values and in-game skill nibbles as
well as where men stand. When this section was written `ApplyGameStyle` swapped
only the physics and timer constants; since 71e174a ("tactics: --dos-gameplay
switches the formations too") it also calls `TacticsData_SelectRelease(dos)`
(`src/tactics_data.c`), because the replay corpus showed the DOS formations are
part of what DOS gameplay means. The build flag below still pins a set.

Available as a **build flag** since 2026-09-03: `make clean && make
SWOS_DOS_TACTICS=1` bakes the DOS coverage
(`bin/data_json/tactics/<id>_dos.json`, extracted from the DOS disassembly).
It was at first not wired to `--dos-gameplay=on` — a deliberate hold, because
the recorded-game corpus disagrees with the DOS data's two forward slots
(docs/TACTICS_POSITION_VALUE.md §9.6; sizes and the caveat are there). It is
wired now (71e174a, above); a `-DSWOS_DOS_TACTICS` build keeps its set either way.

## 4. Match clock

Frame-driven accumulator, **same algorithm** both modes, differing only by
`GS_54_49`:

- Per in-progress frame: `secondsSwitchAccumulator -= timeDelta`; on underflow →
  `secondsSwitchAccumulator += GS_54_49; gameSeconds++` (`swos.asm:97793-97830`).
  So `GS_54_49` ≈ frames-per-game-second: 49 @ 50 FPS, **70 @ 70 FPS** —
  measured against a DOS recording, see §3 note ¹.
- `timeDelta` comes from `gameLenSecondsTable dw 30,18,12,9` indexed by the chosen
  match length (`swos.asm:96458`) — **FPS-independent**; the FPS dependence is
  entirely in the `GS_54_49` reload.
- On-screen / record time reconstructs real seconds as `frames / fps`
  (`getFrameTimerString`, `game.cpp:2146`; `fps_rate = 1/{70,50,60}`,
  `game.cpp:8927`), so elapsed time is correct per mode.

Net: match length in minutes is identical; the 70 FPS mode just spends
proportionally more real frames per game-minute.

## 5. Scaling helpers

- **No `SCALE_FOR_FPS()` macro.** The only FPS-aware scaler is
  `setFixedPoint()` (`util/util.cpp:485-495`): identity for DOS/Amiga, ×(50/60)
  for the 60-FPS styles. It feeds ball-Z deltas — but that path
  (`setDeltaZVariables`) is **disabled** (`return;` at `options.cpp:1469`), so
  those deltas stay at asm defaults. Treat as "intended but inert."
- The 60-FPS `GS_*` values are hand-computed (×1.2), not macro-derived.
- `KeeperAI::set()` (`game.cpp:503-519`) linearly interpolates `dseg_11061B[]`
  between DOS and Amiga base arrays by difficulty — the clearest DOS-vs-Amiga
  table in the tree.

## 6. NOT FPS-scaled in the *shipping* asm — but see §8 (the missing piece)

> ⚠️ **CORRECTION (2026-07-08).** This section was written from
> `setGameStyleVariables()` only, and concluded player/animation/camera speed is
> "faster at 70 FPS by design." That is true of the **raw shipping DOS/Amiga
> binaries**, but it MISSED the **`speed_factor`** (a per-frame `deltaX/deltaY`
> scale = `50/fps`) that the test-team preset system applies to hold
> distance-per-second constant across frame rates. Our port implements neither,
> which is why DOS-70 players cover ~1.4× the ground per second. Read **§8**
> before acting on this section.

The following are unscaled in the raw shipping asm (they run one step per frame,
so they are effectively faster in wall-clock terms at 70 FPS in the *original*
binaries — but the preset system in §8 scales them):

- **Player movement speed & acceleration** — `playerSpeedsGameInProgress`,
  `kPlayerSpeed=14`, `playerGroundConstant` (debug-tunable only). Not touched by
  `setGameStyleVariables`.
- **Animation step rates** — `Sprite.frameDelay` counts down once per frame; no
  `GS_*` modifies it, so anims cycle faster at higher FPS.
- **Camera speed/acceleration** — no FPS-scaled camera-speed constant exists in
  swos-2020. (Our `move_camera.c` `MAX_CAMERA_MOVEMENT`/velocity caps are
  per-frame; if DOS-70 camera feels too fast, this is unreferenced territory —
  decide empirically.)
- **Injury/foul timers** — no distinct FPS-scaled constants; they ride the
  `GS_PT_*` / stoppage `GS_*` timers above.

## 7. Porting plan (for this SDL tree)

1. **Game-style state**: drive off `gDosGameplay` (→ DOS 70 vs Amiga 50). Keep an
   internal enum so 60 FPS can be added.
2. **Pacing**: make the `platform_sdl.c` tick rate (currently 50 Hz / 20 ms /
   throttle 18) a function of the active style — 70 Hz / ~14.29 ms / throttle ~12
   for DOS.
3. **`ApplyGameStyle()`**: at match init, write the §3 constants into the
   corresponding SWOS globals in our tree (locate `ballGroundConstant`,
   `ballAirConstant`, `gravityConstant`, `pitchBallSpeedInfluence`,
   `keeperSaveDistance`, the `dseg_11061B`/keeper table, and the `GS_*` timer
   globals — they come from `Data.c`/`SWOS2.s`). Our data defaults are the
   **Amiga** values (the original SWOS2.s the tree was reversed from); apply the
   DOS column when DOS gameplay is selected, restore Amiga otherwise.
4. **Clock**: confirm our match-clock accumulator uses the `GS_54_49` reload (it
   should — same code path); just make sure the constant is set per style.
5. **Leave** player speed, animation, camera, and kick/pass power **unscaled** —
   match swos-2020.
6. **Attract/replay note**: `.HIL`/`.RPL` reels are frame-rate-specific — a 70 FPS
   reel plays back wrong at 50 FPS and vice-versa (see `docs/ARCADE.md`). Tag/keep
   them by mode.

## 8. `speed_factor` and high-FPS gameplay authenticity (2026-07-08 — the missing piece)

Prompted by a tester report ("DOS-70 players move too fast; game speed should be
×0.714") + the EINTR. FRANKFURT test-team preset table. This section supersedes
§6's "faster by design" conclusion for the **preset system**.

### 8.1 The `speed_factor` (what §1–7 missed)

Beyond the `setGameStyleVariables` constants, the preset system carries a
**`speed_factor = 50 / fps`** that is applied **per frame to the player movement
deltas** (`deltaX`, `deltaY`) — NOT to the speed *table*. It holds
**distance-per-second constant** across frame rates:

| fps | speed_factor | effect |
|---|---|---|
| 50 (Amiga) | 1.000 | baseline |
| 60 | 0.833 (=50/60) | each frame's `deltaX/deltaY` × 0.833 |
| 70 (DOS) | 0.714 (=50/70) | each frame's `deltaX/deltaY` × 0.714 |

Test-team physics-preset table (Amiga family; the `g`/`maxFrames`/`maxDistance`/
`maxHeight` columns are the *ball kick trajectory* tuned per preset, with `_ratio`
columns = vs the 50 fps baseline):

| preset | 1 = 50fps_amiga | 3 = 60fps_amiga | 5 = 60fps_amiga(2) | 7 = 60fps_amiga(3) |
|---|---|---|---|---|
| fps | 50 | 60 | 60 | 60 |
| speed_factor | 1.000 | 0.833 | 0.833 | 1.000 |
| g (gravity) | 4608 | 3840 | 4608 | 4608 |
| maxFrames | 22 | 18 | 16 | 16 |
| maxDistance | 184 | 172 | 153 | 184 |
| maxDistance_ratio | 1.000 | 0.935 | 0.833 | 1.000 |
| maxHeight | 22 | 25 | 22 | 22 |
| maxHeight_ratio | 1.000 | 1.136 | 1.000 | 1.000 |

Presets 3/5/7 are **experiments** trading speed_factor vs gravity vs ball-trajectory
to find the best 60 fps feel; the test team hadn't converged.

### 8.2 CRITICAL authenticity distinction — `speed_factor` is NORMALIZATION, not real DOS

Verified from the retail DOS disassembly (`swos-2020/swos/swos.asm`):
- Player speed table (`playerSpeedsGameInProgress dw 928,974,…,1250` @247873) is
  **byte-identical to the Amiga** — and to our `_kPlayerSpeedsGameInProgress`.
- `MovePlayer` (@103063) does `x += deltaX` / `y += deltaY` with **no scaling**.
- DOS tick = 70 Hz (PIT 17045).

⟹ The **real DOS binary used speed_factor = 1.000** — players genuinely moved
**1.4× faster** than the Amiga (same per-frame deltas, 70 vs 50 frames/sec). That
is authentic DOS; it is *the* reason DOS SWOS feels more frantic than the Amiga.
So `speed_factor = 0.714` is a **modern normalization** ("make DOS play at Amiga
wall-clock pace"), NOT a reproduction of the real DOS.

**Decision axis for our port:**
- *Authentic real DOS* → speed_factor 1.000 (current behaviour; players fast).
- *Consistent/normalized speed* (test-team goal) → speed_factor 0.714.
Recommend: keep authentic-fast as the DOS default; expose 0.714 as an optional
"consistent speed" preset if wanted. (Mirrors the `GS_54_49 54-vs-69` decision.)

> ⚠️ **CORRECTION (2026-09-03) — the real DOS binary DOES scale, by 41/64, and
> it does it inside `CalculateDeltaXAndY`, not in `MovePlayer`.** The reasoning
> above is sound about `MovePlayer` (`x += deltaX`, unscaled) and about the
> speed table, but the scale is applied one level earlier, where the deltas are
> produced. Three independent lines of evidence, all from the replay work
> (docs/TESTS.md):
>
> 1. swos-port's decompile of the routine applies
>    `x - (x>>2) - (x>>4) - (x>>5) - (x>>6)` (= ×41/64) whenever Amiga mode is
>    off, with the comment *"using this method gets exactly the same result as
>    SWOS"*.
> 2. Its `CalculateDeltaXAndY` reference vectors carry the scaled values — e.g.
>    92160 → 59040, exactly ×41/64. `bin/SWOS --replay-selftest` runs them.
> 3. Replaying a DOS recording with the scale ON reaches frame 972 before
>    diverging; with it OFF, frame 339.
>
> So `_gMoveDeltaScaleNum/Den = 41/64` in DOS mode is not a normalization
> deviation — it is what the DOS binary did, and it is required to reproduce
> DOS recordings. §8.1's "our port implements neither" is likewise superseded.
>
> **It must be done as the shift chain, not `* 41 / 64`.** Arithmetic shifts
> floor; C division truncates toward zero, so the two disagree by one on
> negative deltas and the trajectory forks within a few frames. `math68k.c`
> special-cases 41/64 for this reason; the vector test went 4/10 → 10/10 on the
> change.

### 8.3 WHERE swos-2020 implements it — the LIVE `CalculateDeltaXAndY_125` hook

> ⚠️ **CORRECTION (2026-07-08, 2nd pass).** A first read concluded "dead
> scaffolding / never solved" after finding `g_SpeedFactor` / `AdjustBallSpeed_2`
> / `AdjustDestFactor_2` commented out. **Those are a decoy** (an abandoned
> earlier attempt). The REAL, LIVE speed_factor is an asm-injection hook — found
> only after searching `render.cpp` + `symbols.txt`, not the movement files.

- `swos/symbols.txt` is the hook table: a line `<AsmFunc>, <offset>[, <hookName>]`
  injects a call to `<AsmFunc>_<offset>()` at that instruction offset; a leading
  `#` disables the line.
- Line 2083 — `CalculateDeltaXAndY, 125` (**ACTIVE**) → injects
  `SWOS::CalculateDeltaXAndY_125()` at offset 125 of `CalculateDeltaXAndY` (right
  after the deltas are computed). Line 2082 `#CalculateDeltaXAndY, 153` and 2084
  `#UpdateBall, 155` are `#`-disabled.
- `SWOS::CalculateDeltaXAndY_125()` (`src/video/render.cpp:4682`, live / not
  `#if(0)`) scales the movement deltas `D1`/`D2` by game style:

  | style | fps | delta scale |
  |---|---|---|
  | 0 DOS/PC | 70 | **× 41/64 ≈ 0.641** |
  | 1 Amiga | 50 | ×1 |
  | 3/4 Amiga | 60 | **× 50/60 = 0.833** (when `g_BallMoved==0`) |

So the speed_factor scales **player** movement (every consumer of
`CalculateDeltaXAndY`'s deltas). The **ball is NOT delta-scaled** — its hooks
(`#UpdateBall, 155`; the `CalculateNextBallPosition_*` / `AdjustDeltaZ_2` bodies in
`controls.cpp` are all `#if(0)`) are disabled; the ball rides the §3 physics
constants (gravity 3291, etc.) instead.

⚠️ The DOS factor is **41/64 ≈ 0.641**, *below* the naive `50/70 = 0.714` — port
swos-2020's **exact 41/64**, not the frame-ratio guess.

**Authenticity note:** swos-2020 *injects* this scale; the raw retail DOS
`MovePlayer` (§8.2) has none (players 1.4× faster). So 41/64 is swos-2020's
deliberate normalization, not baked into the original DOS binary — but it IS what
the reference does, and it is exactly the "missing movement scale" the test team
reported.

### 8.3-port — what OUR port must add (small + clean)

Our `CalculateDeltaXAndY` is one C function (`src/math68k.c`). swos-2020's hook
injects at its END (offset 125), so the faithful port is: at the end of
`CalculateDeltaXAndY`, multiply `outDeltaX`/`outDeltaY` by the active game-style
factor (41/64 DOS-70 / 50/60 Amiga-60 / 1 otherwise). That reproduces the hook
exactly — every mover using those deltas is scaled, just like swos-2020. Ball
stays on the §3 constants (already applied by `ApplyGameStyle()`).

### 8.4 Amiga 60 Hz — `speed_factor` is NOT good enough; decouple instead

For an **authentic** Amiga 60 Hz mode, `speed_factor 0.833` is insufficient:
scaling `deltaX/deltaY` by 0.833 keeps the *average* distance/second but each
frame's delta is **fixed-point-truncated**, so discrete positions drift from the
true 50 Hz path — it can never be bit-exact (this is exactly the tester's "needs
decoupling"). The correct approach is **temporal decoupling**:

1. Run the game **logic at a fixed 50 Hz timestep** (accumulate real time; step
   the sim once per 20 ms) — byte-identical to the Amiga.
2. **Render at 60 Hz**, drawing each sprite / the ball / the camera at an
   **interpolated** position `prev + (curr - prev) × alpha`, where `alpha` is the
   fraction of the way to the next logic step. (Store prev+curr per entity.)

Result: exact 50 Hz gameplay + smooth 60 Hz visuals. This is **our own approach**
(the reference didn't do it) and is the only way to keep Amiga gameplay authentic
at a higher refresh. Cost: an interpolated render layer (all match-render position
reads consult prev/curr + alpha). Bigger than the DOS speed_factor, but the only
faithful path. NOTE: `.HIL`/`.RPL` replays and the arcade attract reels are
frame-rate-tagged (§7.6) — a decoupled loop must record/replay at the logic rate.

## 9. XBOX (60 FPS) — SWOS 2020's style 4 (2026-11-02 to 2026-11-30)

> **History.** XBLA (section 11) took this style's place, value and menu entry on
> 2026-11-30; `style = xbox` now reads as XBLA. What follows is what XBOX was, kept because
> AMIGA60 (section 10) still uses its 60 fps column and old recordings (META flag 32 alone)
> were made with it.

`[gameplay] style = xbox` (`--gameplay=xbox`, OPTIONS -> GAMEPLAY's third value, the
online OPEN prompt's third button). `_gGameplayStyle` (`include/dos_mode.h`) is the
style; `_gDosGameplay` stays (style == DOS) for the DOS release's code paths, and
`_gDosKeepers` (DOS or XBOX) is the DOS goalkeeper's code. `Gameplay_SetStyle`
(`src/dos_gameplay.c`) sets all three. SDL only: the Amiga build has no 60 Hz tick.

What it is, from swos-2020 (`options.cpp` setGameStyleVariables style 4, `render.cpp`
CalculateDeltaXAndY_125) -- "60 FPS, Amiga physics, DOS goalkeepers":

| | XBOX | |
|---|---|---|
| frame rate | 60 | `DosGameplay_TargetFps` |
| ball | ground 16, air 10, the Amiga pitch table; gravity **3840** | the Amiga's ball at 60 (x50/60) |
| player movement | deltas **x50/60**, C truncation (`math68k.c`'s general path) | swos-2020's `g_BallMoved` is never set, so always |
| keeper | save distance **16**, `GS_27_22` **27**, reach table **0x40000..0x78000** | "XBOX GK Values"; DOS's is 0x28000.., Amiga's 0x30000.. |
| keeper code | the DOS dive index and the DOS diving-catch ball placement | `_gDosKeepers`: goalkeeper.c, ball_physics.c |
| keeper's loose ball | the deltaZ window **[+0x8000, 0x8000]** | below |
| timers | clock **59**; the rest the Amiga's x1.2 (60, 120, 420, 600, 720, 900; the rig's later reloads the same x1.2: 300/180, 60, 120/300/840/1800) | swos-2020 has GS_* for the first set only |
| formations, view, everything else | the Amiga's | |
| online input delay | the Amiga table x50/60: 1 to 42 ms, 2 to 83, 3 to 146, then 4 | no table of Playa's for 60 |

**The keeper's loose ball** (`update_players.c`, `_gsKeeperLooseBallMinDeltaZ`): a slow
ball near the keeper, low, with its vertical speed in [-0x8000, 0x8000], and he goes for
it -- both releases. swos-2020 replaced the DOS compare's -0x8000 with `GS_SF_8000h__8000h`,
**+0x8000** in its DOS and XBOX styles ("sign fix", swos.asm 113924), so its keepers
leave almost every such ball. Its other five `GS_SF` sites add +/-128 to a direction and
mask it to a byte straight after, which makes the sign irrelevant. Our DOS style keeps the
real DOS -0x8000 (the recorded-game rig matches it); XBOX takes swos-2020's.

**What is not ported:** swos-2020's `setDeltaZVariables` (x1.2 kick and pass speeds) and
`setGameStyleVariablesAdditional` both `return` on their first line; its ball-trajectory
hooks are `#if (0)`. `KeeperAI::set` is the challenge mode's CPU keeper levels only.

**Online:** a match plays the host's style. The handshake's setup carries it (byte 19,
`setup_style`: 0 from an older build reads the rules byte's DOS bit), recordings carry it
(SIMV byte 3, META flag 32, the recorder stream's byte 9 -- `--srp-resim` replays an XBOX
match as one), NETPLAY_COMPAT 9. `P2PLink_SetPlayer` tells a punched link which side it is:
without it both sides of the direct-IP lobby's rematch, and of the test harnesses, borrowed
each other's style. `HOST_STYLE=xbox scripts/netplay_lobby_test.sh` plays it.

## 10. AMIGA60 and MOON -- SWOS 2020's styles 3 and 2; the stronger keepers (2026-11-09)

`[gameplay] style = amiga60 | moon` (`--gameplay=amiga60|moon`; OPTIONS -> GAMEPLAY's
fourth and fifth values, "AMIGA 60" and "MOON"). `GAMEPLAY_AMIGA60 = 3`, `GAMEPLAY_MOON = 4`
(`include/dos_mode.h`): the numbers travel online and in recordings, never renumber. From
swos-2020's `setGameStyleVariables` styles 3 and 2 (`options.cpp` 1707-1820):

| | AMIGA60 (SWOS 2020's "AMIGA (60FPS)") | MOON (SWOS 2020's "MOON SOCCER") |
|---|---|---|
| frame rate | 60 | 50 |
| ball | the Amiga's (16, 10, its pitch table), gravity **3840** | the Amiga's, gravity **2560** |
| player movement | x50/60, as XBOX did | the Amiga's |
| keeper | save distance **24**, `GS_27_22` **22**, reach **0x38000..0x70000**, the Amiga keeper's code | save distance **16**, the rest the Amiga's |
| keeper's loose ball | -0x8000 (swos-2020's `GS_SF` is -0x8000 in its styles 1-3) | -0x8000 |
| timers | XBOX's (clock 59, the Amiga's x1.2; section 9) | the Amiga's |
| formations, view, the rest | the Amiga's | the Amiga's |
| Amiga build | no (no 60 Hz tick: plays AMIGA) | yes: OPTIONS steps AMIGA -> DOS -> MOON |

swos-2020's own menu cannot select MOON (`changeGameStyle` returns at once) and its online
OPEN prompt offers PC, AMIGA and XBOX only; ours is the same online (the OPEN prompt is
unchanged), but the direct-IP lobby plays the host's style whatever it is. The handshake's
style byte carries 3 and 4, recordings SIMV byte 3 and META flags 64 / 128 (32 + 256 is XBLA's,
32 alone the old XBOX's).
NETPLAY_COMPAT 13. swos-2020 refuses its SPEEDRUN challenge in MOON (`challengeGame0Extras`);
the speedrun mod keeps its times by style, so it is not refused here.

**The stronger goalkeeper AI** (`--stronger-goalkeeper-ai`, swos-2020's `getStrongerGoalkeeperAI`):
the `[tweaks] stronger_goalkeeper_ai` key (`TWEAK_STRONGER_GOALKEEPER_AI`, docs/MODS.md §4; a
mod may switch it with `ModApi_SetTweak`). In the styles with the Amiga's keepers -- AMIGA,
AMIGA60, MOON -- the reach table one step lower (AMIGA and MOON 0x28000.., AMIGA60 0x30000..),
exactly swos-2020's; DOS and XBLA keep theirs (swos-2020 has no such switch for DOS and XBOX). Written by
`ApplyGameStyle` at kick-off, so it is off online and in the rigs (`Tweaks_On`), as swos-2020
switches it off for a multiplayer match (game.cpp 21382). The log says
`[gameplay] stronger goalkeeper AI: ...` when it is in force.

## 11. XBLA (60 FPS) -- the Xbox 360 game itself (2026-11-29; in XBOX's place since 2026-11-30)

`[gameplay] style = xbla` (`--gameplay=xbla`, OPTIONS -> GAMEPLAY's third value, HOST MATCH's
third button "XBLA (60FPS)"; `xbox` is still read as its name). `GAMEPLAY_XBLA = 2`
(`include/dos_mode.h`), the value XBOX had. It began as a style of its own beside XBOX
(value 5) and was brought to the game frame by frame; once every recording agreed it took
XBOX's place ("In XBOX's place" below). Where it stands now:

- **Proven** against eight recordings of the Xbox 360 game (m4, m5, h2-h7: friendlies, a DIY
  cup with extra time and penalties, a career's league match, one and two people, cards, a
  sending-off, a penalty, the bench): every frame agrees in every compared field, the camera
  and Rand included. The one thing that is not the game's to the last sprite is `on_screen`,
  which in the original hangs on the machine's frame timing ("The camera").
- **On line** with NETPLAY_COMPAT 24 ("On line"); hosted, it is a friendly for now: ranked
  and tournament matches know the Amiga (ranking 5) and PC (13) only, and the 60 fps ranking
  8 is not wired in `united_matches.c`.
- **Its speedruns are not sent yet** (`mod_online_records.c` `record_style`: XBLA gives -1;
  SWOS 2020's board for it is style 4, XBOX).
- **The picture** is drawn through an Amiga-style camera of its own, the recordings keep the
  game's 320x256 camera ("The picture and the recordings").

The rest of this section is the record of how it was done, in order.

What it is: Sensible World of Soccer on the Xbox 360 (Xbox Live Arcade, 2007), read from
its binary (`SWOS2007.exe`: a static recompilation and Ghidra) and measured in a running
match. That game is the **DOS** release's code and data at a 60 Hz logic rate, with a
global tempo factor of 50/60 that brings each frame's physics to the Amiga's pace: the
Amiga's values, x0.8333 a frame. XBOX (section 9) is SWOS 2020's style 4, which agrees with
the Xbox 360 game on the clock, the timers, the keeper's code, player movement and
gravity. XBLA is XBOX but for these:

| | XBLA | XBOX | |
|---|---|---|---|
| ball friction | ground **13**, air **8** | 16, 10 | the Amiga's x50/60, whole; the binary holds 16.0 and 10.0 as floats, scaled a frame |
| pitch table | **-1, 1, 2, 0, 0, 0, 0** | -2, 2, 3, 0, 0, -1, -1 | the Amiga's x50/60, whole |
| a slide's, a header's or dive's speed loss | **80**, **60** a frame | 96, 72 | `_kPlayerGroundConstant`, `_kPlayerAirConstant` x50/60; the binary computes `int(factor * 96.0)` a frame |
| keeper reach table | **0x28000..0x60000** | 0x40000..0x78000 | the DOS table, read back in a match; SWOS 2020's "XBOX GK Values" are not in the binary |
| formations | the **DOS** set (4-4-2, 4-3-3, Sweep) | the Amiga's | byte for byte the DOS rows in the binary |

The plan as it stood on 2026-11-29 (all of it settled by the comparison below: what was the
game's was found there, what was not did not matter to any recording):

- the DOS release's other code paths (`_gDosGameplay`, style == DOS only today): the Xbox
  360 game is the DOS code, so XBLA should run them, each checked for its frame rate
- the movement delta: the game multiplies by a float 0.8333333 and truncates (`fctiwz`),
  one less than our `x50/60` at some multiples of 6 (92160 gives 76799, not 76800)
- ball friction as the float it is (13.33, 8.33) rather than whole
- the random numbers: the 256-byte table is the same; where it is seeded is not found yet
- the proof: a recording of the Xbox 360 game (inputs and state a frame) replayed here, as
  the DOS style is proven against swos-port's recordings (docs/TESTS.md)

### The comparison with the game (2026-11-29)

The Xbox 360 game runs as a native recompilation with a recorder in it (not part of this
tree): at the top of every frame of its match loop it writes the pad state and the memory
that holds every sprite, both `TeamGeneralInfo` and `TeamGame`, the camera, the clock and
Rand's state. That game's structs are ours field for field (it is the DOS code, recompiled
big-endian; a `Sprite` is our 110 bytes in a 112 byte slot), so `scripts/xgd_convert.py`
turns such a recording into the same `.swr` the replay rig reads for the DOS corpus:

```bash
python3 scripts/xgd_convert.py <folder with first.bin and frames.bin> out.swr
bin/SWOS --replay-test=out.swr --replay-level=sprites --replay-max-errors=40
```

The `.swr`'s setup says `"gameplay": "xbla"` and carries Rand's state as the match begins,
so the rig plays the XBLA style with the game's own random numbers instead of a pinned one.
First run (a computer v computer friendly, 4379 frames): the setup installs, the 32 player
values match, and in the opening frames every position, the ball and both team blocks agree;
what differed first was the players' animation counters before the kick-off: the Xbox 360
game animates every player, on screen or not (`setNextPlayerFrame`, XBLA only now). With
that, the first 112 frames agree in all 2410 compared fields but the goals' `save_sprite`.
What the comparison has found since, in the order the rig reported it (recordings m3, m4):

- **`on_screen`.** The game sets it in its sprite pass (`sub_82197A68`) by asking the
  renderer (`sub_821561B8`): a sprite is on screen when it falls inside the picture of the
  game's own camera -- 455.1 x 256 of the pitch at zoom 1 (a 1024 x 512 screen at scale
  2.25 x 2), placed by a camera that moves on its own (floats, not the classic camera at
  0x82539C50). The recorder writes that view per frame (`view.bin`). United does not
  rebuild that camera yet: on such a recording the rig takes `on_screen` from the recording
  (`ReplayTest_RecordedOnScreen`), so that what hangs on it can be compared. **Open:** the
  rule the XBLA style itself uses -- it has to be the same on both sides of an online match
  and in a replay, so it cannot be the display's camera.
- **The classic camera** moves differently too (`camera_x`, `camera_y`: muted in the runs,
  it is not match state once `on_screen` is taken care of).
- **The tick.** The frame that takes record j to j + 1 runs on tick j + 1 (the computer's
  wait at a restart is `(tick & 63) + 100`, the same code as ours); the setup carries it.
- **Rand.** The same generator, but drawn from differently: the crowd's shuffle takes
  nothing (ours took sixteen numbers a frame with the camera at an end), and the
  advertising boards run in a loop of their own (`sub_8217B750`: 264 frames a cycle
  whatever is on the pitch, board = Rand & 3). Both are in the XBLA style now. The game's
  callers of Rand in a match, logged (`rand.txt`): the computer's `_aiRand` once a frame
  (0x821ED834), the boards (0x8217B80C, 0x8217B834), and 0x8216548C, 0x821CA08C, 0x821CA578.
- The timing constants the game uses are the Amiga's x 1.2 where the code shows them (720
  and 420 in the computer's result screens; a game minute is 118 frames at length 0), which
  is what the 60 fps column of `ApplyGameStyle` has.

- **Who is picked.** Neither `UpdateControlledPlayer` (0x8218C578) nor
  `UpdatePlayerBeingPassedTo` (0x8218C7F8) asks whether a man is in the picture: the nearest
  one is taken, and the pass target has one path in play and out of it (ours when the game
  is stopped). So the two picks do not hang on the camera in this style. `on_screen` is
  still read by the referee, the camera and the game timers.
- **The pitch.** The recording knows the pitch type the match is played on (0x825433C0;
  the bounce factors latched at 0x82539CB8 / 0x82539CBC are that row), not the option that
  drew it: the setup's `pitch_pin` makes `SetPitchTypeAndNumber` draw as before and take it.
- **The dribbled ball's extra speed** (`CalculateIfPlayerWinsBall`, 0x821CA3F0) goes by
  bit 1 of the game tick, not of the timer tick.
- **More Rand.** The chants take nothing from the match's generator (ours took up to four
  numbers when one started). The commentary does, as in the PC game: one number a line
  (0x82165428: goal, own goal, near miss, keeper saved, keeper claimed, penalty, foul,
  dangerous play), one more for the woodwork's post or bar; the good tackle and good pass
  lines never draw (they ask 0x8244EB40 whether a line is playing, and it answers -1). The
  match draws them in `Audio_DosEvent`, heard or not. Not ported: the end-of-game line
  (0x82164EA8, one draw) and the four tests 0x82165428 makes before it draws (0x8266CDE4,
  0x824A51C0, 0x824F11F4, 0x824F11E0 -- commentary options, most likely).
- **Big-endian again.** Where the PC game differs from the Amiga's only because a 32-bit
  move straddles two fields on x86, the Xbox 360 game is the Amiga's: the ball on the
  diving keeper takes his x with its fraction and keeps its own y fraction.
- **The computer.** With both sides the computer's, the random rotate has no corridor test
  (as in the PC game), and on the random arm of a kick's after-touch the strength is not
  set to 2 but left as it was (0x821ED730).
- **The clock's digits** are stored units first: 0x824F1E64 units, 0x824F1E65 tens,
  0x824F1E66 hundreds.

- **The waiting lines** (its PlayEnqueuedSamples, 0x8216AF48): the PC game's timers in
  the PC game's order, at most one a frame. Only the throw-in, the substitution and the
  tactics lines draw (0x82168538, 0x82168268, 0x82167F98; the throw-in's 70 frames after
  the ball went out, measured); the cards' and the corner's timers run out on nothing.
  The timers and the chants' generator are match state (`_xblaSoundState`, sim_state.c).
- **Whose turn.** The teams take turns on the PC game's own counter (0x824F2180), not the
  frame counter, and its InitTeamsData (0x8218C028) sets it to 0: each half starts with the
  top team. The frame counter (0x82539C0C) goes up by one more on the frame after the
  game's replay of a goal -- the recording does not carry the replay -- and the boards'
  lines move on it. The style does this itself since 2026-11-30: the frame on which the
  restart takes a goal's replay (game_timers.c, break mode 1 with the goal's camera on)
  marks it, and the next frame begins with the counter one further, the goal's camera
  mode over and the picture at the kick-off (game_loop.c) -- whether we show the goal
  again or not. The converter's `frame_count_extra` is no longer applied; the compared
  frame counter says whether the style did it, and it does on every goal of the eight
  recordings.
- **The pass target in play** is the game's own path (0x8218D4E8, which calls 0x8218C7F8
  when the game is stopped): the man who was the target is stopped, as in ours.
- **The walk off** at half time and at the end goes to points of the game's own, further
  out for its wider picture: its tables' entries 23..26 are eleven times (600, 320) and
  eleven times (-100, 320) (0x824C48E4, 0x824C48B8) instead of (550, 277) and (-50, 377).
- **At the whistle** only players in the normal state are stopped, as in the PC game.

With these, two computer v computer friendlies agree for the whole recording, every
compared field of every frame, Rand included: m4 (4319 frames, a goalless stretch) and m5
(20339 frames: a whole match, 2-1, with throw-ins, corners, half time and the final
whistle). Still muted: the goals' `save_sprite`, `game_time[0]`, the classic camera.
`on_screen` is still taken from the recording; what still reads it in the game: the
referee (0x821CB970), the camera's look at the goals (0x821982D0) and 0x82198CD8. Not
covered by a recording yet: a penalty in play, a sending off, a league's or career's
match. (The computer does not use its bench in practice.)

### A person at the pad (2026-11-29)

h2: 21239 frames, a whole friendly of a person against the computer, 3-2, with fouls, a
booking, five goals, three replays cut short, a visit to the bench (tactics, then a
substitution). It agrees in every compared field of every frame. (The person's
`quick_fire` is -1 on frames 1 and 2: the menus leave the pad's fire counter at -1, a
button down and not yet seen released, and the match's first poll makes a short press
of it. The counters are at 0x82539C8C and 0x82539C98, pad 1 and pad 2; the converter
hands them over as `fire_counter_start` and the rig starts from them.) What it took:

- **The pad.** The record's pad state is the input of the frame that made the record
  (not of the one after). The bench is the right shoulder button; the left one does
  nothing in a match. The bench itself is the PC game's, on the pitch: its variables
  sit at 0x824F1288..0x824F12F4 (state 0x824F12A8, formation entry 0x824F12AC, player
  to leave 0x824F12B0/B4, player to enter 0x824F12B8, block 0x824F12E0, fire block
  0x824F12E4, last direction 0x824F12E8, delay 0x824F12EC, direction 0x824F12F0).
- **The bench lists' key repeat** (`xblaBenchRepeat`, bench_subs.c). The block of four
  frames after a step is the PC game's (0x82195808). On top of it the line-up list
  (0x82194368; the marks menu too) and the tactics list (0x82191C78) each have a key
  repeat of their own at the head of the handler: a direction seen again acts only when
  its count reaches the wait, 25 calls for the first repeat, 4 after it; a change acts
  at once and sets the wait to 25 -- but does not start the count anew, so the first
  repeat comes after anything from 1 to 25 calls. No direction counts as one. The words
  (last direction, wait, count: 0x824B1528/2C + 0x82671B20, 0x824B1530/34 + 0x82671B24)
  are never set back by the game; ours start each match at -1, 25, 0, and are part of
  the match's state (`_xblaBenchRepeat`, sim_state.c).
- **The fire block** (0x8218D720). A replay cut short with fire sets it; the frame
  after, the teams are skipped once and the block is over, whatever is held. The PC
  game waits for both buttons to be let go.
- **The end-of-game line** (0x82168A68): one draw when the goals are three or more
  apart (0x82168808), else when four or more fell (0x82168938) -- `DOS_EV_GAME_OVER`.
- **Substitutes allowed**: 0x8253B300 ("3 from 5": 0x8253B300 from 0x8253B304).
- **The rig**, for what the recording does not carry (the referee walks in from the
  camera's edge: camera - 20 from above, + 271 from below, 0x82198A40 -- the same
  rule as ours); on the frame after a goal's replay the
  frame counter is one further and the goal's camera mode is over (the replay ends
  it, as in the PC game; it decides whether the next break waits 75 or 60); a replay
  cut short also sets the fire block (`fire_blocked` in the setup, told from the
  teams' turns standing still).

### The camera (2026-11-30)

The game's camera (0x821982D0, called first in the frame, then the scroll 0x82190D20) is
the PC game's routine on a view of 320x256: the aim is the target less 160/128, the pan
range 352, the Y clamps 16..608 (80..560 in training), the position's 0..352 and
16..624, the cap 0x50000 (0x824B1760), the lead +-2 up to 40. Its own values: the margin
is 48 in open play and 24 at corners, throw-ins, a card and on the way back from the
bench; at the bench there is no test of where the camera stands -- a goal in view keeps
24, else 48 while a substitute walks and 0 otherwise; 48 while a player is waited for.
The whole pixel and the fraction are two words (0x82539C50/58, the fraction 4 below
each) and the fraction is added signed, so a fraction of a half or more counts as below
the pixel. At the final whistle the camera is parked at 80 lines, as in DOS. The 0x8266
CDE4 word (-12828) is the training game.

With this (`move_camera.c`, the view pinned to 320x256 in `MatchViewEnter`), our own
camera agrees with the recorded one in every frame of m4, m5 and h2, fraction included;
the rig no longer takes the camera from the recording, and compares it.

**`on_screen` is not the game camera's.** The sprite pass (0x82197A68) asks the renderer
(0x820AE098 -> 0x821561B8): on screen when `-w * sx < ox + x * sx < W` and the same in y,
with x the sprite's x itself (no centre taken off), y less z, w/h the graphic's, sx 2.25,
sy 2, W 1024 -- and (ox, oy) the origin of the renderer's own picture, which follows the
play smoothly on its own (ox runs 0..-488 = 672 * 2.25 - 1024; many values for one game
camera). 0x820ADA88 non-zero makes everything on screen. The focus that picture follows
is the pair MoveCamera writes (0x82671BA4/A8: target plus lead over the zoom, which is
1). What reads `on_screen` in the game: the referee (0x821CB970), the bench's camera
(the goals), 0x82198CD8.

**That picture, rebuilt (2026-11-30).** The renderer's camera is a small class (vtable
0x82015B90, made by 0x82158BE0): SetTarget (0x82158970) takes the point to look at,
takes half the picture off (1024 / 2.25 / 2 = 227.56 and 128) and keeps the corner on
the 672 x 880 pitch; its step (0x82158B38) adds `(target - position) * dt * 3` with
`dt` capped at 0.02 s; a flag makes the next target land at once (set when the camera
is made). MoveCamera hands the point over through 0x82190D20 after the sprite pass, so
a frame's sprites are tested against the picture the frame before left.

`dt` is the real time of the frame: on the recordings the share closed per frame runs
from 4.4 % to 5.5 % where it should be 5 %, and a frame that took long moves the picture
by several steps at once. So the original's `on_screen` hangs on the machine's timing
and no rule can match it to the last sprite. The style's rule (`_xblaView`,
move_camera.c, match state) is that camera with a sixtieth for every frame, in 16.16:
a twentieth of the way per frame; the picture starts at the point (336, 16); after the
replay of a goal it is 96 % of the way to the next target a frame later (measured, three
of three in m5), and all the way when the replay was cut short with the fire button.
Against the recordings its corner is 0.15 to 0.25 pixels off on average (99th
percentile 2.5; the rest are the long frames), and `on_screen` agrees in 99.4 to 99.8 %
of the sprite tests (m4 432 of 120114, m5 1823 of 563160, h2 2152 of 599045, h3 6016 of
930313, h4 1232 of 518940). The rig still plays a recording with the recorded flag --
what hangs on it has to be compared frame by frame -- and prints that count;
`SWOS_REPLAY_OWN_ONSCREEN=1` plays it with ours, `SWOS_XBLA_VIEW_DUMP=<file>` writes
our corner a frame.

### A penalty and a sending-off (2026-11-30)

h6: 18056 frames, two people at two pads, with a foul by the last man (a straight red
card, the side a man short from there) and a penalty in open play. It agrees in every
frame as it stands -- nothing in the style had to change for it. h5 (one person, three
matches on end in one recording, no card that mattered) agrees through its first match,
16557 frames (`--frames 16557`); the converter takes a recording from its first record
only, so the matches after the first are not played.

### In XBOX's place (2026-11-30)

XBLA has the value 2, which was XBOX's (SWOS 2020's approximation of this game: its style
4, section 9 -- what that section says of XBOX is history now, the 60 fps column of the
table lives on in AMIGA60). `style = xbox` and `--gameplay=xbox` are still read, as XBLA;
SWOS.ini is written with `xbla`. Told apart from the old rules: a peer by NETPLAY_COMPAT
24; a recording by its state layout, which `--srp-resim` refuses when it is not this
build's; a recording's header by bit 256 beside 32 (32 alone is the old XBOX, 2026-11-02 to
2026-11-30). Playing a recording back is not touched: it shows recorded positions. The
names the server gives stay -- the ranking is still "XBOX SWOS WORLD ONLINE", the speedrun
boards' style still XBOX, and the game reads them for XBLA; XBLA's own speedruns are not
sent yet (mod_online_records.c `record_style`).

### On line (2026-11-30)

The style plays through the netplay frame step as the other styles do. What it took: its
picture's camera in the match state (`_xblaPicture`: the clock's sprite and the replay
ring are placed by it, and GGPO's sync test found frame 101 different after a load).
Checked with the recordings as input, the style's own `on_screen` in force
(`SWOS_REPLAY_OWN_ONSCREEN=1`: the recorded flag is the rig's and is not rolled back):
`--netplay-match=synctest:4` re-simulates m4, m5 and h3 with matching checksums throughout
(33056 frames of h3, 8264 loads); two peers over the loopback with stalls
(`--netplay-match=p2p --netplay-stall=8`, 359 rollbacks) both come out as the plain run,
26420 frames to the final whistle. The recordings with a replay cut short stop at that
frame: the block is the rig's doing from outside, not the match's. HOST MATCH's third
button asks for XBLA (`Gameplay_Hosted60`), a joiner plays the host's style, and
NETPLAY_COMPAT is 24 -- the match state has the style's four regions in every style, so a
build without them cannot share a match. `tests/netplay_compat.txt` is not updated (its
corpus is not on this machine).

### A career's match (2026-11-30)

h7: 17632 frames, a league match of a career (a person against the computer). It agrees
in every frame; the style did not change for it, the converter did:

- **The teams.** The two TeamFiles at 0x82509E50 are a friendly's. A match is handed two
  pointers (0x8266B70C, 0x8266B710): in a career the person's team lies in a buffer of
  its own (0x82500618) and the opponent in the list of the league's teams.
- **Rand before the kick-off.** Entering a competition (DIY 0x821ABB28, season
  0x821ABDE8, career 0x821ABEE0) sets Rand's counter and index from a frame count
  (0x82539C1C). The draws before the kick-off can then lie on the far side of the
  counter's wrap: read with the key before, or with the key as it is when the counter
  stands at 0 and nothing was drawn there yet.

### Before the kick-off (2026-11-30)

Three numbers are drawn before the match begins and the recording starts: the one the
players' form is rolled with (0x8266B714), the team playing up (0x824F212C) and the team
kicking off (0x824F2128). In the first match after the game's start they are what ours
draws (220, 2, 1); in a later one they are not, so the converter passes them on and the
rig puts them in place of our draws (`game_rand_value`, `team_playing_up`,
`team_starting`). The pitch type is the byte 0x825433C1. Around them: the appearance
percentages 0x8266B718/1C, "the game is a friendly" 0x82543340, the pitch flag of the
skill roll 0x8254333C; the skill roll itself (0x82186A28, 0x821824A0, 0x82182658) is
ours, the bottom team's 12 points included.

Rand itself is a counter into the table of random bytes, xored with a key, so where it
stood before the first of those draws follows from the first record and the form number:
the converter works it out (`rand_before`) and the rig sets it at the draw. That also
gives the numbers of the first frame (where the players stand to walk in).

**A competition's match** (h3: 33059 frames, a DIY cup with extra time and penalties, a
person, soft pitch, the second match of a session). "The game is a friendly" 0x82543340
is 0, the pitch flag 0x8254333C is -1, extra time and penalties are allowed
(0x82543370, 0x82543374). The rig still starts the match like a friendly but tells it
that it is none (`friendly`, `pitch_flag` in the setup): the computer's team is then
rolled with the competition's terms, as in ours. The price rank offset of that roll
needs the competition itself, which the recording does not hold; the rig takes it from
the setup (`price_rank_offset`; h3 agrees with 0 -- the roll is capped at 125).

**The pad's moment.** The record's pad is the last state the game was given before the
record was written, and that is the pause check's at the top of the loop, a moment
after the frame's own read. Where the pad changed in between, the frame saw the state
before; the converter tells it from the direction the pad's team took on the frame. (A
recorder that notes the pad at the frame's read would end the guess.)

With these h3 agrees in every frame (33059: the cup tie, fouls, bookings of both sides,
extra time, the shoot-out), the start-up `quick_fire` of h2 included (`fire_counter_start`). What it showed in the game itself, all three the PC game's:

- **A header from a stand** (0x821CC0B0): the player is turned towards the held
  direction, but there is no switch to the aim animation (`headers.c`).
- **Bookings in a competition**: the match's third parameter (0x8254334C) is 1 there, and
  with it the computer's players are booked too (`TryBookingThePlayer`). The card
  decision itself (0x821CF448..) is ours, roll for roll. The chance of a card is drawn
  before the form number, so Rand is set one draw earlier still.
- **The end of a shoot-out**: the players leave (state 24, then the result), no winner is
  named and state 30 never appears (`goalkeeper.c`).

### Two people (2026-11-30)

h4: 17913 frames, a friendly of two people on two pads, with the stick, the statistics
screen, the bench called and left by its button, headers from a stand. It agrees in
every frame. What it showed:

- **A header from a stand, the hit** (0x821CC148): the turn towards the held direction
  goes clockwise when the *direction held* is up..down-right and counter-clockwise
  otherwise -- the routine has reloaded the input by then and tests that, not the
  difference (`PlayerHittingStaticHeader`). One step, a second if that is not it yet.
- **Leaving the bench by its button** (0x82196E..): the "leaving" flag is cleared, not
  set, so the camera does not go by the bench's leaving point (`leaveSubsMenu`).
- **The statistics** (Y; the PC game's 'S'): the key is taken on one frame, the screen
  goes up at that frame's end and holds the next frame in a loop of its own (0x8216F944)
  until fire, which sets the fire block. No frame of the screen is in a recording. The
  game tick runs on meanwhile, as in DOS (`interrupts.c`, `match_step.c`).
- **The stick**: the left stick is a direction, each axis on its own, from about 3/8 of
  its way (the step measured between 12734 and 12976; the converter takes 12931).
- **The rig**: the bench is called on the frame of the press (the one-frame deferral is
  an estimate for the DOS recordings); the converter gives 'S' on the frame before the
  held one and reads the stick.

To record two people the runtime must report a second local user: the title does not
take the second pad otherwise (`REX_EXTRA_LOCAL_USERS=1`, a local change to the SDK's
xam_user.cpp; `run_rec.ps1 -TwoPads` sets it and `--hid.shared_pads=false`).

Not ported: 0x82164EA8 and the tests the lines make before they draw (0x8266CDE4,
0x824A51C0, 0x824F11F4, 0x824F11E0, 0x8265A980 -- commentary options, most likely). Not
in the recording: the camera's velocities, the shot chance tables, the user tactics, the
options a friendly is played with (game length, season) -- the converter takes those as
arguments. For the style itself (not the rig) still to build then: the goal replay's extra
frame, the renderer's picture for `on_screen`, and drawing a 320x256 view on our screen --
all three done since (`_xblaView`, "The camera"; "The picture and the recordings").

### The picture and the recordings (2026-11-30 / 2026-12-01)

**The simulation's view is 320x256 in every view** (`MatchViewEnter`): in the Amiga view the
camera ran on 336x272 before, which is another game. What is SHOWN is the chosen view, mapped
onto the camera's range (352) as the other styles map theirs.

**The picture has a camera of its own** (`move_camera.c` `g_xblaPictureCam`,
`XblaPictureCam_Corner`; camera.c): the Amiga style's numbers -- 336x272, margins 63 / 37,
51 / 37 / 0 at the bench as the Amiga's -- aimed at the game camera's target plus its lead,
vertically 16..592. It is only the picture, but match state (`_xblaPicture`): the clock's
sprite and the replay ring are placed by it. Tried and dropped, at the screen: the
renderer's soft camera as the picture (the pitch answers about a third of a second late,
which feels like input lag), the same four times faster (the lead makes it seasick), and the
game camera itself (its signed fraction makes the picture shake by a pixel under the
sub-pixel scroll). Input lag measured with `SWOS_INPUT_LATENCY=1` (`[latency]` in SWOS.log at
the match's end, without VSync): 7.8 ms into the match and 24.3 ms to the picture,
against the PC style's 6.5 / 20.5 -- no lag of the style's own; what was felt was VSync,
which the `--vsync` switch had saved into SWOS.ini.

**A `.SRP` and the live stream keep the game's camera, in whole pixels** (`replay_v2.c`
`write_head`, since 2026-12-01): the 320x256 camera the match is computed with, its fraction
cleared, as the Xbox 360 game's highlights keep it -- the original's `.HIL` holds that
camera in whole pixels beside the point its Enhanced picture aims at. With the fraction it
flickered (the fraction is signed and stands half a pixel to and fro, as the original's
does); the whole pixels stand still (a new recording of m5: two steps back and forth in
20339 frames). META says 256 for the simulated height. Every viewer maps it onto its own
picture as for the PC style's 320x200 camera; a 320x256 view shows the original's framing,
a wider one follows that camera's margins rather than the Amiga-style picture the match was
played through. The picture's camera is not in the file: it would be a second track (the
original's counterpart is its Enhanced aim point), a format change for later. Between
2026-12-01 01:52 (ea71782a) and this, `.SRP`s held the picture's camera with height 272;
before, the game camera with its fraction and height 256 -- swos.eu's replayer takes only
the whole pixels of an XBLA file with height 256.

**The highlights and the match's replay of a goal** keep the origin each frame was drawn
from, in whole pixels, as in every style; played back, that origin is shown as recorded
(camera.c: the picture's camera is let go of while `_replayState` is set). The frame after a
goal's replay is the style's own (`_xblaView[5]`: the frame counter one further, the goal's
camera mode over, the picture at the kick-off), whether or not United shows the replay.

## Authoritative swos-2020 files
- `src/options.cpp` — `setGameStyleVariables()` (1563-1843, THE table),
  `setDeltaZVariables()` (1467-1525), `--game-style` parse (619-634).
- `src/util/util.cpp:485-495` — `setFixedPoint()`.
- `src/game.cpp` — clock (`UpdateTime` ~15101), `getFrameTimerString` (2122-2195),
  `KeeperAI` (482-522), style enum (474-481), `fps_rate` (8927).
- `src/video/render.cpp` — pacing (`getTargerFPS` 4620, `frameDelay` 4719).
- `swos/swos.asm` — DOS defaults + consumer sites; `GS_*` block ~250950, physics
  ~203742. `swos/symbols.txt` — per-symbol C types.
- `issue-list.txt` — multiplayer frame-time + per-mode notes.

## Open questions
- **`GS_54_49` — SETTLED BY MEASUREMENT:** `70` (§3 note ¹). The earlier
  decision here ("default 54, runtime tweak to 69") is superseded; both 54 and 69
  are wrong against a DOS recording. `src/dos_gameplay.c` uses 70.
- Do we want the 60-FPS styles at all, or just DOS-70/Amiga-50?
- ~~Does our match-clock path already key off `GS_54_49`?~~ Yes:
  `game_state.c:UpdateTime` reads `_gsFramesPerGameSecond`, which
  `ApplyGameStyle` sets.
