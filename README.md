# Test Drive: Eve of Destruction — native Linux port (work in progress)

A static recompilation of the Xbox game *Test Drive: Eve of Destruction* (Monster Games /
Atari, 2004, USA release) to native x86-64 Linux with a Vulkan renderer. The game's
`default.xbe` is translated to C and runs on
[AntBox](https://github.com/AntAir267/antbox), a shared Xbox recompilation toolkit (Xbox
kernel, NV2A graphics on Vulkan, audio, USB pads).

This repository holds only the per-game work: build scripts, function seeds, the entry
setup and a few hooks. It holds **no game files and no generated code**. You need your own
copy of the game; the build reads its `default.xbe` and generates the C on your machine.

## How far it is

**Stage: early development. Not playable as a game yet; not tested by hand.**

What works, tested only in automated headless runs (no window, no person playing):
- It boots through the logos, the intro movies and the title screen. The films (logos, the
  boot clip, the attract film, the menu's films) play with the right picture and colours.
- Its menus work with a scripted controller: Action, Race, Single, a car, the Dennison
  track, into a Shortcut Race (3 laps, 14 cars).
- The race renders at full width, with the game's own antialiasing.
- An automated test driver (in `src/game/recomp/recomp_hooks.c`, on only when
  `EOD_AUTOPILOT=1`) drives the race for 150 seconds with no crash.
  It covers about 600–800 m, then usually gets stuck on a sharp corner; it does not finish laps.

That check (`tools/check.sh`) passed on the pinned AntBox release (2026-12-09) on an NVIDIA
GTX 1060 (with Vulkan validation, no errors) and an old AMD Radeon R7 240, and before that
on an NVIDIA RTX 3060 and an AMD integrated laptop GPU (RDNA 3.5).

Not done or not tested:
- **Nobody has played it in a window with a real controller yet.** Controls, feel and
  frame pacing are unchecked.
- **Sound has not been checked by ear.**
- Saving and loading, career mode, multiplayer / split screen, and the rest of the
  tracks, cars and modes have not been tried.
- The game asks to restart itself at boot; a workaround skips that for now.
- No options menu, no custom soundtracks, no graphics enhancements yet.
- Linux only. No Windows or Steam Deck build yet.

## Toolkit version

`ANTBOX_PIN` names the AntBox commit this game builds and is tested against.

It is AntBox's 2026-12-09 release, public commit `3b5e7ab`. AntBox releases before
2026-12-07 (public `f95c18c`) do not boot this game.

## Options

Off by default, so the game looks as it did on the Xbox. For now they are environment
variables; they will move into the game's own options menu.

- `EOD_SKIP_INTRO=1` skips the logo film and the clip after it, straight to "Press Start".
- `EOD_CAR_DETAIL=max` keeps every car on its finest model at any distance.
- `EOD_SHADOW_REACH=2` (up to `4`) makes car blob shadows and track decals fade out further away.
- `RECOMP_DISPLAY_WIDESCREEN=1` turns on the game's own 16:9 mode: a wider 3D view, with menus and the race HUD kept at their 4:3 shape. One flaw is the game's own: the pre-race event panel shows stretched.

These three come from CharlieSteal's Windows port of this game,
[TDEOD-XBERecomp](https://github.com/CharlieSteal/TDEOD-XBERecomp), which also documented
the game's film player.

## Building

You need Linux x86-64, clang 20 with lld, CMake, Ninja, Python 3, glslangValidator, the
SDL2 and Vulkan development files, and a Vulkan 1.2 GPU driver.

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

`tools/check.sh` is the automated check described above (headless, 150 s; it needs the built
binary and the game files).

## Legal

This is not affiliated with or endorsed by Atari, Monster Games or Microsoft. No game code,
data or generated code is included or distributed. Use your own legally obtained copy.
The code in this repository is under the MIT licence (`LICENSE`).
