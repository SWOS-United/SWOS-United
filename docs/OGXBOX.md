# SWOS United on the original Xbox

**Experimental.** The first Xbox, the one of 2001: the same game as on the computer, built with
[nxdk](https://github.com/XboxDev/nxdk), the free Xbox SDK. No Microsoft development kit is
involved. (The gameplay style called XBLA is something else: the Xbox 360's game, which every
version of SWOS United can play.)

There is no ready-made download yet. You build it yourself, as below.

- [What you need](#what-you-need)
- [Building it](#building-it)
- [Putting it on the Xbox](#putting-it-on-the-xbox)
- [Controls](#controls)
- [Picture](#picture)
- [What works, and what doesn't](#what-works-and-what-doesnt)
- [If something goes wrong](#if-something-goes-wrong)

## What you need

- An original Xbox that runs homebrew (a modchip or a softmod), with FTP to copy files to it: most
  replacement dashboards have it. The normal 64 MB of memory are enough.
- A controller. A second one, an arcade stick, or a USB keyboard on an adapter works too.
- **Your own copy of *Sensible World of Soccer 96/97***, as everywhere. SWOS United Setup makes the
  game's data from it on a computer, once: [INSTALL.md](../INSTALL.md). The result is the
  **`assets`** folder, which goes onto the Xbox. It holds the original game's graphics and sound:
  it is for your own console, please don't pass it on.
- For online play, a network cable and an [account](https://swos.swosunited.com/register).

[xemu](https://xemu.app), the Xbox emulator, runs it as well. The game's sound does not play
there; on a real Xbox it does.

## Building it

On Linux (WSL too), with the packages nxdk asks for: GNU make, clang, lld, llvm, bison, flex, CMake
and git. The staging script also wants Python 3 with Pillow. It has been built with clang 14 and
nxdk `fafbe41`; the files in `third_party/*_ogxbox` replace files of that version, so another one
may need them brought up to date.

```sh
git clone --recursive https://github.com/XboxDev/nxdk.git ~/tools/nxdk
git clone --recursive -b ogxbox https://github.com/SWOS-United/SWOS-United.git
cd SWOS-United

export NXDK_DIR=~/tools/nxdk
export PATH=$NXDK_DIR/bin:/usr/lib/llvm-14/bin:$PATH     # (where your clang and lld are)
make -f Makefile.ogxbox -j8
```

This makes `bin-ogxbox/default.xbe`, with `default.tbn` beside it: the picture XBMC shows for the
game. (nxdk makes an `.iso` as well. The game's data is not in it: leave it.)

## Putting it on the Xbox

```sh
scripts/stage_ogxbox.sh dist/SWOSU <your assets folder>
```

puts everything into one folder, about 150 MB:

| | |
|---|---|
| `default.xbe`, `default.tbn` | the game and its picture |
| `assets/` | the data made from your copy of the game |
| `data/`, `data_json/`, `grafs/`, `grafs_aga/`, `mods/`, `sound/`, `sound_dos/` | SWOS United's own files |
| `cacert.pem` | the certificates for logging in and downloads: only the few the game's servers need, to save memory |

Copy that folder to where your games or homebrew are, for example `F:\Games\SWOSU`, and start it
from the dashboard. The game keeps everything in its own folder: the settings in `SWOS.ini`, your
careers, tactics, highlights and replays in `save/`.

**To update,** copy the new files over the old ones, **all** of them and not `default.xbe` alone:
the menus are files too, and an old menu does not fit a new game. `SWOS.ini` and `save/` are not in
the staged folder, so they stay as they are.

If XBMC goes on showing an old picture, it has kept a copy of its own under
`UserData\Thumbnails\Programs`.

## Controls

**In the menus**

| | |
|---|---|
| D-pad | moves from button to button |
| Left stick | moves a pointer |
| A | chooses |
| B | back |

**In a match**

| | |
|---|---|
| D-pad or left stick | runs |
| A | fire |
| B | fire as well; the bench in the PC style |
| Start | leaves the match |
| White | pause |
| Black | in a replay: the frame box shown and hidden |
| Back | statistics |
| Y | instant replay |
| X | replay after the match |

**Two controllers.** Both work in the menus, and you play with the one you confirm with: START MATCH
offline, GO or CONFIRM in the online lobby. No need to change anything in the CONTROLS menu.

**Typing.** A text field opens the on-screen keyboard: A types, X deletes, Y is a space, White and
Black move the cursor, the left trigger is shift, B cancels, Start is done. A USB keyboard types
directly (German layout when the dashboard is German, otherwise US).

## Picture

VIDEO OPTIONS has the Xbox's own rows. **RESOLUTION** is AUTO, 480, 720P or 1080I; the game starts
again to change it. 720p and 1080i need a component cable and the mode switched on in the dashboard,
otherwise the next lower one is used. AUTO takes 720p where it can. **SCREEN POSITION** moves the
picture away from edges the TV hides.

The Amiga style plays at 50 pictures a second and most of these modes show 60. Smooth motion
evens that out.

## What works, and what doesn't

**Works:** friendlies, leagues, cups and careers, World 26/27 and its updates included; the original
seasons, which the game can download; online matches, against PCs too; watching live matches;
match replays and highlights, SWOS Galore's too; most mods.

**Doesn't, or not yet:**

- **Arcade mode** is left out: it needs 4 MB the Xbox does not have.
- **Memory is short.** With many mods on, something may not find room. Turn some off first.
- **An online match that is shown live is not kept as a replay on the Xbox**, for the same reason.
  [swos.eu](https://swos.eu) has the recording.
- **The program does not update itself.** World 26/27's data does.
- **Leaving with QUIT TO DASHBOARD** once ended on a black screen. That should be fixed; if you see
  it, please report it with the log.

Online, both players need versions that play alike. The game compares them and says so if they
don't.

## If something goes wrong

The game writes a log into its own folder:

| | |
|---|---|
| `SWOS.log` | the last run |
| `SWOS.prev.log` | the one before it |
| `SWOS_hang.log` | where it was, if it stood still for some seconds |

Only two runs are kept. **Fetch the logs by FTP before you start the game again**, and attach them to
your [report](https://github.com/SWOS-United/SWOS-United/issues). Say that it is the original Xbox,
which version (the bottom line of the main menu), which RESOLUTION, and what you did.

For developers: the makefile (`Makefile.ogxbox`) says how the build is put together,
`bin-ogxbox/main.map` names the function at an address in the log, and a file `SWOS.env` beside the
XBE, a `NAME=value` a line, sets the environment variables the game's tests use.
