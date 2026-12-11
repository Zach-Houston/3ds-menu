#!/bin/bash
# gpSP, libretro's GBA emulator, for the menu's GBA games (source/gba.c, devdocs/gba.md):
# out/gba/lib/libgpsp.a and its libretro.h in out/gba/include. Upstream at a fixed commit, built
# as its ctr (3DS) static core with its ARM dynarec; none of it is kept in this repository.
# build_wsl.sh runs this; it does nothing when that commit is built already ("force": again).
set -e
GPSP_COMMIT=5819380c2ffb0900219d700a382ee68c464ebb99
GPSP_URL=https://github.com/libretro/gpsp.git
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
export DEVKITARM=$DEVKITPRO/devkitARM
export CTRULIB=$DEVKITPRO/libctru
export PATH=$DEVKITARM/bin:$PATH
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$HERE/../out/gba
SRC=${GPSP_SRC:-$HOME/src/gpsp}
# Our one change to it (PATCHES names it, so a build without it is redone): the PSG's
# length/envelope/sweep tick (256 Hz) steps by 2^24 / the sound rate each sample, but gpSP's
# init_sound() fixes it at 256, right only at 65536 Hz; at 32768 those ran at half speed (notes
# held twice as long: harsh). The menu runs it at 32768: half the mixing of 65536.
# And (sync1): its 3DS dynarec cache sync, which cleaned the whole data cache and dropped the
# whole instruction cache after every translation, calls the menu's gpsp_host_cache_sync()
# (source/gba.c) with the new code's range instead, as gpSP's other ARM builds do.
PATCHES=tick1,sync1
BUILT="$GPSP_COMMIT $PATCHES"
if [ "$1" != "force" ] && [ -f "$OUT/lib/libgpsp.a" ] && [ "$(cat "$OUT/commit" 2>/dev/null)" = "$BUILT" ]; then
	exit 0
fi
if [ ! -d "$SRC/.git" ]; then
	mkdir -p "$(dirname "$SRC")"
	git clone -q "$GPSP_URL" "$SRC"
fi
cd "$SRC"
git cat-file -e "$GPSP_COMMIT^{commit}" 2>/dev/null || git fetch -q origin
git checkout -q -- .
git checkout -q "$GPSP_COMMIT"
sed -i 's/tick_counter += gbc_sound_tick_step;/tick_counter += (16777216u >> sound_freq_bits);/' sound.c
grep -q 'tick_counter += (16777216u >> sound_freq_bits);' sound.c || { echo "gpSP: the tick patch didn't apply"; exit 1; }
sed -i 's/^    ctr_flush_invalidate_cache();$/    { extern void gpsp_host_cache_sync(void *, void *); gpsp_host_cache_sync(baseaddr, endptr); }/' cpu_threaded.c
grep -q 'gpsp_host_cache_sync(baseaddr, endptr)' cpu_threaded.c || { echo "gpSP: the sync patch didn't apply"; exit 1; }
make platform=ctr clean >/dev/null
make platform=ctr -j"$(nproc)" >/dev/null 2>&1 || make platform=ctr   # again, to show the errors
mkdir -p "$OUT/lib" "$OUT/include"
cp gpsp_libretro_ctr.a "$OUT/lib/libgpsp.a"
cp libretro/libretro-common/include/libretro.h "$OUT/include/"
echo "$BUILT" > "$OUT/commit"
echo "built out/gba/lib/libgpsp.a (gpSP ${GPSP_COMMIT:0:7}, patches: $PATCHES)"
