#!/bin/bash
# The ARM7 module's code (ra/dsmod/mod.c) on the PC (hosttest.c): hosttest.sh <set.lean> [unlocked ids]
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
R=$HERE/../../ra
OUT=$HERE/../../out/ra
mkdir -p "$OUT"
gcc -O1 -w -DRA_HOST -DRC_NO_THREADS -DRC_STATIC -DNDEBUG -I$R/dsmod -I$R -I$R/include -I$R/rcheevos \
	"$HERE/hosttest.c" "$R/dsmod/mod.c" "$R/lean.c" "$R/rc_eval.c" -lm -o "$OUT/hosttest"
"$OUT/hosttest" "$@"
