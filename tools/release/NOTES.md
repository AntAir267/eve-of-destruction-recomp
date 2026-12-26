# Test Drive: Eve of Destruction: Recompiled 0.1.0-alpha

The first download: the Xbox version of Test Drive: Eve of Destruction (2004, USA) as a native Linux game with Vulkan
graphics. You need your own copy of the game; nothing of it is in this download.

**As far as we know, nobody has properly played it by hand yet.** Everything below comes from scripted test runs. If you play
it, you are the first real tester.

## Setting it up
You need a copy of the USA Xbox disc: a disc image (.iso or .xiso) or a folder with the disc's files.
1. Make the AppImage executable and run it.
2. Show it your copy. One in your Downloads folder with "Eve of Destruction" in its name is offered by itself; you can also choose it, or
   drag it onto the window. It checks the files, then builds the game on your computer. This happens once and needs no internet. It took
   about 7 minutes on our test computer and on a Steam Deck; a slower one takes longer.
3. After that, the same file starts the game.

Have 2 GB of free disk space for the setup; about 1.1 GB stays in use. Everything is kept in ~/.local/share/eod-native: the game, your saves (save/) and setup.log. If
setup fails, please add setup.log to your report.

## What the tests have shown
- It starts, plays its films and goes through the menus into races.
- Whole races finish: with the game's own computer driver in the player's car, a No-Rules Race and a School Bus Race ran
  to the end, showed their results and points and went on to the next event.
- A new career starts, and you can drive around the town. In tests on an NVIDIA card and on a Steam Deck the first event was
  finished (the race to the track and three races), and money and rank went up.
- Those careers were saved, the game restarted, and the saves loaded with the same money and rank.
- In a test race on a Steam Deck it held 60 frames a second at up to 1920x1440.
- The settings pages and QUIT in the game's own menus work, and settings are kept.

## What nobody has tried
- Choosing your copy through the setup's file window, or dragging it there. If neither works, start the AppImage from a terminal with
  `--setup-from` and the path of your disc image or folder.
- **A career beyond its first event.** One event is all the tests have finished.
- Many saves over a long career. Saving worked in the tests, but only with a career a few minutes old.
- How it feels to drive with a real controller, and how it sounds.
- Split screen, most of the tracks and cars, and most of the event types.

## What to test
- Playing a career from the start: how far you get, and what goes wrong.
- Saving, quitting, and loading the save.
- Your controller, including plugging one in while playing, and your graphics card.
- Every other event type, track and car.

## Known faults
- In 16:9, the panel before a race is stretched. The original does this too.
- Above the original resolution, a thin black column shows at the left edge of the picture.

## Settings
OPTIONS, SETUP, DISPLAY in the game's own menu: resolution, 4:3, 16:9 or 16:10, smoothing, filtering, skipping the intro, car
detail and shadow distance. The game starts with the original's look. QUIT is on the main menu (B).

It needs a 64-bit Linux from 2024 or later (glibc 2.38) and a graphics driver with Vulkan 1.3. There is no Windows download yet.

Reports go to the issues page of the project. Please never attach game files.
