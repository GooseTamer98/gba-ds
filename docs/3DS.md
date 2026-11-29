# GBA DS on the New Nintendo 3DS

Status: step 1 (the toolchain). New 3DS only (the second core and the faster
CPU), the games GBA DS has profiles for, nothing PokeDaisy-style (no screens
rebuilt from game memory: Philosophy, principles 3 and 4).

## Screens

SDL 2.30's N3DS video backend gives two displays: top 400x240, bottom
320x240 (touch). The app already runs one window per panel (Banana, the Stock
Linux OS), so the plan is the same: the game on one display, the second
screen's picture (map, HUD, logo) on the other, drawn with SDL's software
renderer (no GL on the 3DS), scaled to fit.

## Steps

1. **Toolchain (this branch's first commit):** `scripts/build-3ds.sh` in
   devkitPro's container (`.github/workflows/3ds.yml`) builds libmgba and SDL2
   for the 3DS and compiles the second-screen module and the core.
2. The app: `ui.c` on the N3DS displays, input, audio, ROM list, a `.3dsx`.
3. Speed: which profiles the ARM11 can run (map captures on the second core,
   the Pinball twins and climb copies are the heavy ones; the rest first).
4. Packaging (`.cia` / `.3dsx`), settings, per-game second-screen checks.

Builds can only run on GitHub Actions (this workspace can't reach devkitPro),
and every build is tried on the device by the owner.

## What the PokeDaisy 3DS port taught (owner's summary)

That port was a rewrite of an Android app in C. GBA DS is already C on SDL2,
so most of it carries over; what matters is the hardware:

- **Speed.** libmgba alone on a New 3DS took 8.8 ms a frame for FireRed
  (budget 16.7 ms); armGBA (a recompiler for the ARM11, behind mGBA's own
  `struct mCore`, renderer on the third core) took 6-7 ms. GBA DS's second
  screen needs more than one core's frame: the hidden copy for map captures,
  the HUD split's extra renderer, the Pinball twins and DK's climb copy.
  Plan: libmgba first (the HUD split, sprite rules and captures hook mGBA's
  renderer, so they only work on it), measure, then consider armGBA for the
  visible game alone, with libmgba for the hidden copies.
- **Memory.** Reserve one cartridge buffer at start (that port: 32 MB, 16 MB
  for an Old 3DS `.3dsx`); allocating per game fragmented the heap. GBA DS
  runs a second copy of the game for map captures, so the two copies must
  share the ROM buffer (mGBA's `FIXED_ROM_BUFFER`).
- **Sound** goes through the DSP (`ndsp`, 32728 Hz); the player dumps the DSP
  firmware once. SDL's N3DS audio backend does this.
- **Controls:** the touch screen is not used in-game (Philosophy, principle 5);
  START on the game list quits to the Homebrew Launcher.
- **Files** on the SD card under `sdmc:/gba-ds/` (roms, states, logs); saves
  are copied before every start and never overwritten by a state load.
- **Packaging:** `.3dsx` first, a `.cia` (bannertool, makerom) for the larger
  memory mode later; the workflow attaches the build as an artifact.
- **Testing without the console:** Azahar (3DS emulator) can run the `.3dsx`
  on fixture ROMs; the second-screen pictures can also be checked on the host
  with `tools/regress.py` as for every other target.
- Not planned (as in that port): DS games, RetroAchievements, overlays.

## Test build 1 (first run on a New 3DS)

Untested on a console: it links, nothing more is known. From the run's page
(Actions > 3DS > the newest run > Artifacts > `gba-ds-3ds`):

1. Unzip; put `gba-ds.3dsx` in `sdmc:/3ds/gba-ds/` (Homebrew Launcher).
2. ROMs in `sdmc:/gba-ds/roms/` (or `sdmc:/roms/gba/`).
3. Start it from the Homebrew Launcher. New 3DS only.

What to report: does it start, what is on each screen (top / bottom), does the
game list show, does a game start, does the second screen show anything, and the
log if one was written (`gba-ds.log` beside the `.3dsx`). Known gaps: no sound
path checked, no touch/input mapping checked, no packaging (`.cia`), no
SMDH icon, no update or download (they fail on purpose, `src/n3ds_compat.c`).
