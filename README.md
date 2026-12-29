<p align="center"><img src="docs/images/swosunited-logo.png" alt="SWOS United" width="420"></p>

<p align="center">
  <a href="https://github.com/SWOS-United/SWOS-United/releases/latest"><img src="https://img.shields.io/github/v/release/SWOS-United/SWOS-United?label=release&color=007ec6" alt="release"></a>
  <a href="https://github.com/SWOS-United/SWOS-United/releases"><img src="https://img.shields.io/github/downloads/SWOS-United/SWOS-United/total?label=downloads&color=4c1" alt="downloads"></a>
  <img src="https://img.shields.io/badge/Windows-10%2B-007ec6" alt="Windows 10+">
  <img src="https://img.shields.io/badge/macOS-11%2B-007ec6" alt="macOS 11+">
  <img src="https://img.shields.io/badge/Intel%20%2B%20Apple%20Silicon-Universal-555" alt="Intel + Apple Silicon: Universal">
  <a href="LICENSE"><img src="https://img.shields.io/github/license/SWOS-United/SWOS-United?label=license&color=4c1" alt="license"></a>
</p>

# SWOS United

***Sensible World of Soccer*, rebuilt in C from the Amiga original.** Same game, same feel,
on **Windows (10 or later), macOS, Linux**, the **Amiga 1200**, **Android**, **iPhone/iPad**
and **PortMaster handhelds**, with **online play**: ranked matches, leagues and rankings on
[swos.swosunited.com](https://swos.swosunited.com).

<p align="center"><b><a href="https://swos.swosunited.com/download">Download SWOS United</a></b></p>

## Getting started

**Official downloads: [swos.swosunited.com/download](https://swos.swosunited.com/download)**
(the files themselves are on this repository's
[Releases](https://github.com/SWOS-United/SWOS-United/releases)).

1. **[Download it](https://swos.swosunited.com/download)** for your computer or phone.
2. **[Install it](INSTALL.md)**: a step-by-step guide with pictures.
3. For online play, **[register](https://swos.swosunited.com/register)** an account and log in
   from MULTIPLAYER.

SWOS United needs **your own copy of *Sensible World of Soccer 96/97*** (the PC version from
[GOG](https://www.gog.com/en/game/sensible_world_of_soccer_9697) is the easiest). The
game's graphics, music and teams aren't included: SWOS United Setup makes them from your
copy, once. [INSTALL.md](INSTALL.md) shows you how.

## On the original Xbox (experimental)

<img src="docs/images/swosunited-cover.png" alt="SWOS United's cover" width="150" align="right">

SWOS United also runs on the **first Xbox**, the one of 2001, if it can start homebrew: up to 720p
and 1080i, with careers, World 26/27, replays, live matches and **online play against PCs**. It is
built with the free SDK [nxdk](https://github.com/XboxDev/nxdk), and lives on the branch
[`ogxbox`](https://github.com/SWOS-United/SWOS-United/tree/ogxbox) for now. There is no ready-made
download yet: **[docs/OGXBOX.md](docs/OGXBOX.md)** says how to build it, put it on the console and
play, and what doesn't work yet.

<br clear="right">

## Screenshots

| | |
|---|---|
| ![Title screen](docs/images/screenshots/united/01_title.png) | ![Main menu](docs/images/screenshots/united/03_main_menu_amiga.png) |
| The title screen | The main menu |
| ![Main menu, PC colours](docs/images/screenshots/united/04_main_menu_pc.png) | ![Choosing kits](docs/images/screenshots/united/02_uniforms.png) |
| The main menu, PC colours | Choosing kits for a match |
| ![Matchmaking](docs/images/screenshots/united/08_matchmaking.png) | ![Premier League table](docs/images/screenshots/united/05_league_table.png) |
| Online matchmaking: ranked, leagues, rankings | A World 26/27 league |
| ![Champions League](docs/images/screenshots/united/09_champions_league.png) | ![FIFA ranking](docs/images/screenshots/united/07_fifa_ranking.png) |
| The Champions League's league phase | The moving national-team ranking |
| ![Italy's competitions](docs/images/screenshots/united/10_italy_competitions.png) | ![Bank statement](docs/images/screenshots/united/06_bank_statement.png) |
| Real leagues and cups, Serie D included | Career finances, FFP and UEFA prizes |

## What's in it

- **The whole game:** friendlies, leagues, cups and the full career.
- **Three play styles:** AMIGA, DOS and XBLA, each true to its original.
- **Online multiplayer:** ranked matches, online leagues and rankings, across all platforms,
  with a [swos.swosunited.com](https://swos.swosunited.com) account.
- **Smooth motion** at your monitor's refresh rate, and **widescreen** at any resolution with
  sharp pixels.
- **AMIGA or PC look:** graphics, menus, sound and music of your choice.
- **No more kit clashes:** 50 kit colours; the keeper and the referee always stand out.
- **Replays and LIVE CAST:** keep your matches, watch live games.
- **SWOS 2020 features:** speedruns, challenges, Galore and more.
- **World 26/27 careers:** nearly 2,400 clubs and over 41,000 players, 211 national teams,
  91 countries with their real leagues and formats, and every continental club competition
  in its current format.
- **And more:** gamepads, two players on one screen, mods, a built-in updater, a real Amiga
  version for the A1200/A4000 (AGA), and a 16-colour one for OCS/ECS Amigas with a 68020 or
  better, from the same source code.

## Documentation

| | |
|---|---|
| [INSTALL.md](INSTALL.md) | Installing and setting up, step by step |
| [docs/PLAYING.md](docs/PLAYING.md) | Keys, gamepads, two players, arcade mode |
| [docs/SETTINGS.md](docs/SETTINGS.md) | `SWOS.ini`, the command line, display and CRT options, where saves go |
| [docs/BUILDING.md](docs/BUILDING.md) | Building from source, for every platform |
| [docs/OGXBOX.md](docs/OGXBOX.md) | The original Xbox: building, installing, controls, limits |
| [docs/DEVELOPERS.md](docs/DEVELOPERS.md) | How the code is laid out, and where it came from |
| [docs/INDEX.md](docs/INDEX.md) | Every other document (netplay, replays, formats, the Amiga, ...) |

## Found a bug?

**Please report it: [github.com/SWOS-United/SWOS-United/issues](https://github.com/SWOS-United/SWOS-United/issues)**,
or on the [Discord](https://discord.gg/jFsBSSw). Every report helps, however small. Say
which version you have (the bottom line of the main menu), what you did and what happened,
and attach your `SWOS.log` (where it is: [INSTALL.md](INSTALL.md#if-something-goes-wrong)).
A screenshot or your save helps too.

## Contributing

Pull requests are welcome -- small and focused, please, and a big change discussed in an issue
first. AI-assisted work too, if you understand and have tested every line. See
[CONTRIBUTING.md](CONTRIBUTING.md).

## Where it comes from

SWOS United is its own game, built on **[OpenSWOS](https://github.com/benbaker76/OpenSWOS)**,
Ben Baker's C port of the Amiga *Sensible World of Soccer*, with SWOS 2020's online play,
menus and features brought in. Its online play, servers and accounts are its own: SWOS
United and OpenSWOS players do not meet online. Please report SWOS United's bugs here, not to
OpenSWOS.

## License

Copyright (C) 2025-2026 Ben Baker and the OpenSWOS contributors, and the SWOS United
contributors.

SWOS United's own source code is free software: you can redistribute it and/or modify it
under the terms of the **GNU General Public License, version 3 or (at your option) any
later version** (GPL-3.0-or-later). See [LICENSE](LICENSE). In short: anyone who
distributes a build of SWOS United, changed or not, must make its complete source code
available under the same license.

It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

The license does **not** cover:

- ***Sensible World of Soccer* itself.** The game and its graphics, sound, music, data
  files and code are © Sensible Software and their current rights holders, and nothing
  here grants any right to them. SWOS United is a fan project and is not affiliated with
  Sensible Software or its current rights holders.
- **Third-party code in `third_party/`**, which keeps its own license (see each folder):
  GGPO-X, ENet, miniz, SimpleMatchmaker, opl_models, qrcodegen, pl_mpeg and C4ppy77's pitch-weather (MIT),
  mbedTLS (Apache-2.0 or GPL-2.0-or-later), Opal (public domain), dr_mp3 (public domain or
  MIT-0), and Tile Map Editor's runtime.
- **The original Xbox build's third-party code.** It is built with [nxdk](https://github.com/XboxDev/nxdk),
  the free Xbox SDK, and contains parts of it: nxdk's own libraries and pbkit (MIT), its USB stack
  (Nuvoton, Apache-2.0; the controllers' driver MIT), PDCLib (CC0), libc++ (Apache-2.0 with
  LLVM exceptions), SDL2 (zlib) and lwIP (BSD). The files of nxdk that SWOS United changed are in `third_party/pbkit_ogxbox`,
  `third_party/pdclib_ogxbox` and `third_party/usb_ogxbox`, each with its license.
- **GeoLite2.** The matchmaking server can tell the players which country each of them
  connects from (`third_party/matchmaker/OPENSWOS.md`, "Countries"). This product includes
  GeoLite2 Data created by MaxMind, available from [https://www.maxmind.com](https://www.maxmind.com).
  The data file is the server operator's and is not part of this repository.
- **The season engine's rules in `src/rules/`**, which came under the MIT license
  (Copyright Davide Lorigliola, [src/rules/LICENSE-MIT](src/rules/LICENSE-MIT)).

## Support development

If you enjoy SWOS United and want to support its development:

- PayPal: <https://paypal.me/playaveli>

## Credits

```
Sensible World of Soccer

Developer                      Sensible Software
Publisher                      Renegade
Producer                       Graeme Boxall
Programmer / Coder             Chris Chapman
Graphics                       Jon Hare, Stoo Cambridge
Music & Sound                  Alex Joseph, Graham King, Jason Page,
                               Jon Hare, Richard Joseph

OpenSWOS

Project Manager                benbaker76
Port to C                      benbaker76
Reverse Engineering            benbaker76 (Amiga) / zkz (DOS)
AGA                            benbaker76
SWOS 2026-27 Mod               Aminta
Multiplayer (GGPO-X)           thd79
Server Help                    Redhair
Test Lead                      Playaveli
Beta Testers                   Brummie, crom1, ElMichaJ, Elsheimy, EMPI,
                               gatifun, Mladen, Mózg, petarku, Predicador,
                               Rebel, Redhair, starwindz, thd79, umtytm,
                               Yashalkok
Donators                       benbaker76, Playaveli, starwindz, Petarku,
                               gatifun, burellapaolo, az0man0,
                               Cartoplotus68, JoSon, aliko

SWOS United

Project Manager                Playaveli
Engineering Lead               benbaker76
SWOS 2020 Lead Developer       starwindz
Multiplayer (GGPO-X)           thd79
Webmaster                      ElMichaJ
XBLA Game Style                Redhair
Additional Programming         Redhair
Graphics                       Redhair
```

- **Ben Baker** ([github.com/benbaker76](https://github.com/benbaker76)) —
  reverse-engineered the SWOS Amiga 68k assembly in
  **[SWOS-RE](https://github.com/benbaker76/SWOS-RE)**, which this C port grew
  out of, and author of the port (originally two trees, `SWOS_C` for Amiga and
  `SWOS_C_SDL` for SDL, merged here into one).
- **Zlatko Karakaš** ([github.com/zlatkok](https://github.com/zlatkok/)) —
  reverse-engineered the original DOS version.
- **Richard Joseph** — RJP1 audio engine.
- **gabomdq** & contributors — SDL_GameControllerDB.
