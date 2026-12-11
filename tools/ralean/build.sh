#!/bin/bash
# tools/ralean (ralean.c) -> out/ra/ralean, with the system's gcc: 32-bit when it can (as the ARM7,
# so the heap's sizes are the module's), else 64-bit (the size check then allows for the PC's LEAN).
# From PowerShell: wsl -d Ubuntu -- bash /mnt/c/<path to>/3ds-menu/tools/ralean/build.sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
RA=$HERE/../../ra
OUT=$HERE/../../out/ra
mkdir -p "$OUT"
SRC="$HERE/ralean.c $RA/rcheevos/*.c $RA/rc_compat.c $RA/rc_util.c $RA/lean.c $RA/rhash/md5.c"
FLAGS="-O2 -w -DRC_NO_THREADS -DRC_STATIC -DNDEBUG -DLEAN_COMPILER -I$RA -I$RA/include -I$RA/rcheevos -I$RA/rhash"
if echo 'int main(void){return 0;}' | gcc -m32 -x c - -o /tmp/m32test 2>/dev/null; then
	gcc -m32 $FLAGS $SRC -lm -o "$OUT/ralean" && echo "built out/ra/ralean (32-bit)"
else
	gcc $FLAGS $SRC -lm -o "$OUT/ralean" && echo "built out/ra/ralean (64-bit)"
fi
