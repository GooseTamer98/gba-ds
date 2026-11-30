#!/bin/bash
# New Nintendo 3DS build, step 1 (docs/3DS.md): cross-builds libmgba and SDL2
# (its N3DS video backend: two displays, 400x240 top and 320x240 bottom) with
# devkitARM, then compiles the second-screen module and the core it runs on
# for the 3DS. Run inside the devkitpro/devkitarm container (the 3DS workflow
# does); the app itself comes in a later step.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$PWD"
DEPS="$ROOT/deps"
OUT="$ROOT/build/3ds"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
export DEVKITARM="${DEVKITARM:-$DEVKITPRO/devkitARM}"
TOOLCHAIN="$DEVKITPRO/cmake/3DS.cmake"
PREFIX="$DEPS/3ds-prefix"
mkdir -p "$DEPS" "$OUT" "$PREFIX"
. scripts/mgba-options.sh

[ -f "$TOOLCHAIN" ] || { echo "no $TOOLCHAIN: run this in the devkitpro/devkitarm container"; exit 1; }

# mGBA's core library only: no 3DS frontend (src/platform/3ds), no 3DS-specific VFS
if [ ! -d "$DEPS/mgba" ]; then
	git clone -q https://github.com/mgba-emu/mgba.git "$DEPS/mgba"
	git -C "$DEPS/mgba" checkout -q "$MGBA_COMMIT"
fi
# mGBA's 3DS network-socket file is for its own frontend (needs libctru's socket headers); the core does not use it
: > "$DEPS/mgba/src/platform/3ds/socket.c"
: > "$DEPS/mgba/src/gba/sio/dolphin.c"   # Dolphin link cable over sockets: nothing in the app calls it
# mGBA's 3DS platform settings are for its own frontend: 16-bit colour (GBA DS draws 32-bit pixels, so the picture came out
# doubled and scrambled) and a 32 MB fixed ROM buffer taken at start-up (the 3DS heap is ~41 MB; 16 MB fits nearly every game)
sed -i 's/ COLOR_16_BIT COLOR_5_6_5//' "$DEPS/mgba/src/platform/3ds/CMakeLists.txt"
python3 - "$DEPS/mgba/src/platform/3ds/ctru-heap.c" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
a = s.index('\tromBuffer = malloc(0x02000000);')
b = s.index('\tromBuffer = malloc(0x01000000);')
open(p, 'w').write(s[:a] + s[b:])
PY
cmake -S "$DEPS/mgba" -B "$DEPS/mgba/build-3ds" -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
	"${MGBA_OPTS[@]}" -D3DS=ON -DUSE_LZMA=OFF -DCMAKE_C_FLAGS="-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -fomit-frame-pointer -fwrapv -mword-relocations -O3 -D_GNU_SOURCE"
make -C "$DEPS/mgba/build-3ds" -j"$(nproc)" mgba zlibstatic > "$OUT/mgba.log" 2>&1 || { grep -E "error|\*\*\*" "$OUT/mgba.log" | head -30; exit 1; }

# SDL2 with the N3DS backend (SDL 2.28 and later)
if [ ! -f "$PREFIX/lib/libSDL2.a" ]; then
	[ -d "$DEPS/SDL2" ] || git clone -q --depth 1 -b "$SDL_BRANCH" https://github.com/libsdl-org/SDL.git "$DEPS/SDL2"
	# SDL's 3DS present copies the picture pixel by pixel into the rotated screen memory (each write a cache miss: ~173,000 of
	# them a frame for the two screens); copy it in 8x8 blocks instead, so every cache line is written whole
	python3 - "$DEPS/SDL2/src/video/n3ds/SDL_n3dsframebuffer.c" <<'PY'
import re, sys
p = sys.argv[1]
s = open(p).read()
new = r'''CopyFramebuffertoN3DS(u32 *dest, const Dimensions dest_dim, const u32 *source, const Dimensions source_dim)
{
    int rows = SDL_min(dest_dim.width, source_dim.height);
    int cols = SDL_min(dest_dim.height, source_dim.width);
    const int dw = dest_dim.width, sw = source_dim.width;
    int y0 = 0;
    for (; y0 + 8 <= rows; y0 += 8) {
        const u32 *s = source + y0 * sw;
        u32 *d = dest + (dw - 1 - y0 - 7);
        for (int x = 0; x < cols; ++x) {
            u32 *o = d + dw * x;
            o[7] = s[x];
            o[6] = s[x + sw];
            o[5] = s[x + 2 * sw];
            o[4] = s[x + 3 * sw];
            o[3] = s[x + 4 * sw];
            o[2] = s[x + 5 * sw];
            o[1] = s[x + 6 * sw];
            o[0] = s[x + 7 * sw];
        }
    }
    for (int y = y0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            dest[dw - y - 1 + dw * x] = source[x + y * sw];
        }
    }
}
'''
s2, n = re.subn(r"CopyFramebuffertoN3DS\(u32 \*dest, const Dimensions dest_dim, const u32 \*source, const Dimensions source_dim\)\n\{.*?\n\}\n", lambda m: new, s, count=1, flags=re.S)
assert n == 1, "SDL's CopyFramebuffertoN3DS not found"
open(p, "w").write(s2)
PY
	cmake -S "$DEPS/SDL2" -B "$DEPS/SDL2/build-3ds" -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
		-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF
	make -C "$DEPS/SDL2/build-3ds" -j"$(nproc)" install
fi

# the second-screen module and the core (what `make module-check` builds, no SDL),
# compiled for the 3DS: objects only, to see what the ARM11 toolchain says
CC="$DEVKITARM/bin/arm-none-eabi-gcc"
DEFS=$(sed -n 's/^C_DEFINES = //p' "$DEPS/mgba/build-3ds/CMakeFiles/mgba.dir/flags.make")
VER=$(cat VERSION)
fail=0
for f in src/workers.c src/twins.c src/toggle.c src/second.c src/hud.c src/rgba.c \
         src/emu.c src/patch.c src/mapcap.c src/profiles.c src/logo_masks.c src/climb.c src/logo.c; do
	if "$CC" -std=gnu11 -O2 -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -fomit-frame-pointer -fwrapv -mword-relocations -D__3DS__ -D_GNU_SOURCE \
		-DGBADS_VERSION="\"$VER\"" $DEFS -I"$DEVKITPRO/libctru/include" -I"$DEPS/mgba/include" -I"$DEPS/mgba/build-3ds/include" \
		-Ithird_party/rzstd/include -Wall -Wno-unused-parameter -c "$f" -o "$OUT/$(basename "$f" .c).o" 2> "$OUT/$(basename "$f" .c).log"; then
		echo "ok    $f"
	else
		echo "FAIL  $f"; head -n 15 "$OUT/$(basename "$f" .c).log"; fail=1
	fi
done
echo "3DS step 1: $([ $fail = 0 ] && echo built || echo 'some files failed')"

# step 2a: the rest of the app compiled against SDL2's N3DS backend, to list what has to change
# (not a failure of the run: the app is not ported yet)
appfail=0
for f in src/main.c src/config.c src/i18n.c src/i18n_data.c src/font.c src/ui.c src/library.c src/mapper.c \
         src/hotkeys.c src/folderpick.c src/game.c src/paths.c src/image.c src/brand_data.c src/bezel.c \
         src/bezel_logo.c src/cheats.c src/chtdl.c src/esinteg.c src/textfont.c src/pixfont.c src/fonts_data.c src/ra.c \
         src/http.c src/sha256.c src/widedl.c src/update.c src/clocks.c src/upscale.c src/upscale_shaders.c; do
	b=$(basename "$f" .c)
	if "$CC" -std=gnu11 -O2 -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -fomit-frame-pointer -fwrapv -mword-relocations -D__3DS__ -D_GNU_SOURCE \
		-DGBADS_VERSION="\"$VER\"" $DEFS -I"$DEVKITPRO/libctru/include" -I"$DEPS/mgba/include" \
		-I"$DEPS/mgba/build-3ds/include" -I"$PREFIX/include/SDL2" -Ithird_party/rzstd/include -Ithird_party/libwebp -Ithird_party/rcheevos/include -Ithird_party/rcheevos/src \
		-Wall -Wno-unused-parameter -c "$f" -o "$OUT/$b.o" 2> "$OUT/$b.log"; then
		echo "app ok    $f"
	else
		echo "app FAIL  $f: $(grep -c 'error' "$OUT/$b.log") errors"; grep -m4 'error' "$OUT/$b.log"; appfail=$((appfail+1))
	fi
done
echo "3DS step 2a: $appfail app files do not compile yet"

# step 2b: the vendored libraries (WebP logos, RZIP states), then link every object into a .3dsx
# (libctru's main, SDL2, libmgba). Unresolved symbols are listed, not fatal yet.
CF="-std=gnu11 -O2 -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft -fomit-frame-pointer -fwrapv -mword-relocations -D__3DS__ -D_GNU_SOURCE"
mkdir -p "$OUT/libs"
for f in third_party/libwebp/src/dec/*.c third_party/libwebp/src/dsp/*.c third_party/libwebp/src/utils/*.c third_party/rzstd/src/*.c; do
	"$CC" $CF -Ithird_party/libwebp -Ithird_party/rzstd/include -w -c "$f" -o "$OUT/libs/$(echo "$f" | tr / _).o" 2>> "$OUT/libs.log" || echo "lib FAIL $f"
done
# mGBA's bundled zlib (.zip ROMs, states), compiled straight in
Z="$DEPS/mgba/src/third-party/zlib"
mkdir -p "$OUT/zinc"
[ -f "$Z/zconf.h" ] || cp "$Z/zconf.h.in" "$OUT/zinc/zconf.h"   # cmake's generated header: the template is valid as it stands
for f in adler32 compress crc32 deflate gzclose gzlib gzread gzwrite infback inffast inflate inftrees trees uncompr zutil; do
	"$CC" $CF -include unistd.h -I"$Z" -I"$OUT/zinc" -w -c "$Z/$f.c" -o "$OUT/libs/zlib_$f.o" 2> "$OUT/zlib_$f.log" || { echo "zlib FAIL $f"; head -5 "$OUT/zlib_$f.log"; }
done
# the POSIX calls newlib lacks (src/n3ds_compat.c)
"$CC" $CF -I"$DEVKITPRO/libctru/include" -w -c src/n3ds_compat.c -o "$OUT/libs/n3ds_compat.o" 2> "$OUT/compat.log" || { echo "compat FAIL"; head -30 "$OUT/compat.log"; }
if [ "$appfail" = 0 ]; then
	APPOBJ=""
	for f in main config i18n i18n_data font ui library mapper hotkeys folderpick game paths image brand_data bezel bezel_logo \
	         cheats chtdl esinteg textfont pixfont fonts_data ra http sha256 widedl update clocks upscale upscale_shaders; do APPOBJ="$APPOBJ $OUT/$f.o"; done
	MODOBJ=$(ls "$OUT"/{workers,twins,toggle,second,hud,rgba,emu,patch,mapcap,profiles,logo_masks,climb,logo}.o)
	if "$CC" -specs=3dsx.specs -Wl,--wrap=pthread_create -Wl,--wrap=abort -march=armv6k -mtune=mpcore -mfloat-abi=hard  -o "$OUT/gba-ds.elf" $APPOBJ $MODOBJ "$OUT"/libs/*.o \
		"$DEPS/mgba/build-3ds/libmgba.a" -L"$PREFIX/lib" -L"$DEVKITPRO/libctru/lib" -lSDL2main -lSDL2 -lctru -lm > "$OUT/link.log" 2>&1; then
		echo "link ok"
		3dsxtool "$OUT/gba-ds.elf" "$OUT/gba-ds.3dsx" && echo "3dsx: $(ls -l "$OUT/gba-ds.3dsx")"
	else
		echo "link FAIL: $(grep -c 'undefined reference' "$OUT/link.log") undefined references"
		grep -o "undefined reference to .*" "$OUT/link.log" | sort | uniq -c | sort -rn | head -40 || true
		grep -v "undefined reference" "$OUT/link.log" | head -30 || true
	fi
fi
exit $fail
