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
