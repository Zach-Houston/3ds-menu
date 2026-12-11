#!/bin/bash
# The ARM7 achievements module (ractl.h) -> out/ra/ndsra.mod, with devkitARM (no libnds).
# From PowerShell: wsl -d Ubuntu -- bash /mnt/c/<path to>/3ds-menu/ra/dsmod/build.sh
set -e
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
export PATH=$DEVKITPRO/devkitARM/bin:$PATH
HERE=$(cd "$(dirname "$0")" && pwd)
RA=$HERE/..
OUT=$HERE/../../out/ra
OBJ=$OUT/obj
mkdir -p "$OBJ"
CFLAGS="-mthumb -mthumb-interwork -march=armv4t -mcpu=arm7tdmi -Os -std=gnu11 -Wall -Wno-unused-function
	-ffunction-sections -fdata-sections -fno-strict-aliasing -funsigned-char
	-DRC_NO_THREADS -DRC_STATIC -DNDEBUG -I$HERE -I$RA -I$RA/include -I$RA/rcheevos"
for f in $HERE/mod.c $RA/lean.c $RA/rc_eval.c; do
	arm-none-eabi-gcc $CFLAGS -c "$f" -o "$OBJ/$(basename "$f" .c).o"
done
arm-none-eabi-gcc -marm -mthumb-interwork -march=armv4t -c "$HERE/start.s" -o "$OBJ/start.o"
arm-none-eabi-gcc -nostartfiles -T "$HERE/mod.ld" -Wl,--gc-sections -Wl,-Map,$OBJ/ndsra.map \
	-mthumb-interwork -march=armv4t -Wl,--no-warn-rwx-segments \
	"$OBJ/start.o" "$OBJ/mod.o" "$OBJ/lean.o" "$OBJ/rc_eval.o" -lm -lc -lgcc -o "$OBJ/ndsra.elf"
arm-none-eabi-objcopy -O binary "$OBJ/ndsra.elf" "$OUT/ndsra.mod"
arm-none-eabi-size "$OBJ/ndsra.elf"
echo "ndsra.mod: $(stat -c %s "$OUT/ndsra.mod") bytes; heap $(( 0x03780000 - 0x800 - 0x$(arm-none-eabi-nm "$OBJ/ndsra.elf" | awk '$3=="__end"{print $1}') )) bytes"
