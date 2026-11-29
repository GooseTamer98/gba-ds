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
cmake -S "$DEPS/mgba" -B "$DEPS/mgba/build-3ds" -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
	"${MGBA_OPTS[@]}" -D3DS=ON -DUSE_LZMA=OFF -DCMAKE_C_FLAGS="-march=armv6k -mtune=mpcore -mfloat-abi=hard -O2 -D_GNU_SOURCE"
make -C "$DEPS/mgba/build-3ds" -j"$(nproc)" mgba > "$OUT/mgba.log" 2>&1 || { grep -E "error|\*\*\*" "$OUT/mgba.log" | head -30; exit 1; }

# SDL2 with the N3DS backend (SDL 2.28 and later)
if [ ! -f "$PREFIX/lib/libSDL2.a" ]; then
	[ -d "$DEPS/SDL2" ] || git clone -q --depth 1 -b "$SDL_BRANCH" https://github.com/libsdl-org/SDL.git "$DEPS/SDL2"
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
	if "$CC" -std=gnu11 -O2 -march=armv6k -mtune=mpcore -mfloat-abi=hard -D__3DS__ -D_GNU_SOURCE \
		-DGBADS_VERSION="\"$VER\"" $DEFS -I"$DEVKITPRO/libctru/include" -I"$DEPS/mgba/include" -I"$DEPS/mgba/build-3ds/include" \
		-Ithird_party/rzstd/include -Wall -Wno-unused-parameter -c "$f" -o "$OUT/$(basename "$f" .c).o" 2> "$OUT/$(basename "$f" .c).log"; then
		echo "ok    $f"
	else
		echo "FAIL  $f"; head -n 15 "$OUT/$(basename "$f" .c).log"; fail=1
	fi
done
echo "3DS step 1: $([ $fail = 0 ] && echo built || echo 'some files failed')"
exit $fail
