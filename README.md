# Test Drive: Eve of Destruction — native Linux port (alpha)

A static recompilation of the Xbox game *Test Drive: Eve of Destruction* (Monster Games /
Atari, 2004, USA release) to native x86-64 Linux with a Vulkan renderer. The game's
`default.xbe` is translated to C and runs on
[AntBox](https://github.com/AntAir267/antbox), a shared Xbox recompilation toolkit (Xbox
kernel, NV2A graphics on Vulkan, audio, USB pads).

This repository holds only the per-game work: build scripts, function seeds, the entry
setup and a few hooks. It holds **no game files and no generated code**. You need your own
copy of the game; the build reads its `default.xbe` and generates the C on your machine.

## Try it

**[Download 0.1.0-alpha for Linux](https://github.com/AntAir267/eve-of-destruction-recomp/releases/tag/v0.1.0-alpha)**, an AppImage. It contains nothing of the game: you show it your own copy of the USA Xbox disc (a disc image
or a folder with the disc's files), and it builds the game from that on your computer, once. You need a 64-bit Linux from 2024 or
later (glibc 2.38) and a graphics driver with Vulkan 1.3. There is no Windows download yet.

## How far it is

**Stage: alpha. As far as we know, nobody has properly played it by hand yet.** What follows comes from scripted test runs. If you
play it, you are one of the first real testers, and reports are very welcome.

Shown by the tests:
- It starts, plays its films and goes through its menus into races.
- Whole races finish, with the game's own computer driver in the player's car: the results and points show and the next event
  starts.
- A new career finished its first event (the race to the track and three races), and money and rank went up. It was saved, the
  game restarted, and the save loaded with the same numbers. Tested on an NVIDIA card and on a Steam Deck.
- In a test race on a Steam Deck it held 60 frames a second at up to 1920x1440.

Not tried by anyone:
- A career beyond its first event.
- How it feels to drive with a real controller, and how it sounds.
- Split screen, most of the tracks and cars, and most of the event types.

Known faults:
- In 16:9, the panel before a race is stretched. The original does this too.
- Above the original resolution, a thin black column shows at the left edge of the picture.

## Settings

OPTIONS, SETUP, DISPLAY in the game's own menu: resolution, 4:3, 16:9 or 16:10, smoothing, filtering, skipping the intro, car
detail and shadow distance. The game starts with the original's look. QUIT is on the main menu (B).

Skipping the intro, full car detail and longer shadows come from CharlieSteal's Windows port of this game,
[TDEOD-XBERecomp](https://github.com/CharlieSteal/TDEOD-XBERecomp), which also documented the game's film player.

## Building

You need Linux x86-64, clang 20 with lld, CMake, Ninja, Python 3, glslangValidator, the
SDL2 and Vulkan development files, and a Vulkan 1.3 GPU driver.

1. Put AntBox beside this checkout, at the pinned commit:
   ```bash
   git clone https://github.com/AntAir267/antbox ../antbox
   git -C ../antbox checkout "$(cat ANTBOX_PIN)"
   ```
2. Extract your own copy of the game (the disc's files, with `default.xbe` at the top) into
   `game/` in this checkout, or point `EOD_GAME_DIR` at it.
3. Generate the C from the game and build:
   ```bash
   python3 -m venv .venv && .venv/bin/pip install capstone==5.0.9
   ./regen.sh          # default.xbe -> src/game/recomp/gen/*.c (about 3 minutes)
   EOD_SYSROOT=/usr ./build.sh
   ```
4. Run it:
   ```bash
   bin/eod [--game-dir DIR] [--save-dir DIR] [--headless]
   ```
   The game folder defaults to `game/`, and saves go to `~/.local/share/eod-native/save`.

Generated code only builds against the AntBox commit that generated it, so run
`./regen.sh` again after moving AntBox.

`ANTBOX_PIN` names the AntBox commit this game is built and tested against; use that one. `tools/career_check.sh` plays the
first career event without a window, saves, restarts and loads (about 13 minutes); it needs the built game and the game files.

## Legal

This is not affiliated with or endorsed by Atari, Monster Games or Microsoft. No game code,
data or generated code is included or distributed. Use your own legally obtained copy.
The code in this repository is under the MIT licence (`LICENSE`).
