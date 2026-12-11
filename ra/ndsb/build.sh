#!/bin/bash
# Our nds-bootstrap fork (devdocs/achievements.md) -> out/_nds/nds-bootstrap-nightly.nds, in WSL:
#   wsl -d Ubuntu -- bash /mnt/c/<path to>/3ds-menu/ra/ndsb/build.sh
# nds-bootstrap at 3f740a4 (the commit devdocs/twilight.md was researched at) in ~/src/nds-
# bootstrap, branch "achievements", apply.py's changes on it, built with nds-bootstrap's own CI
# toolchain (devkitpro/devkitarm:20241104, unpacked by pull_dkp.sh into ~/dkp-20241104: today's
# libnds 2 lacks headers it uses), apart from the system's devkitPro the menu builds with.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
NDSB=${NDSB:-$HOME/src/nds-bootstrap}
if [ ! -d "$NDSB" ]; then
	git clone https://github.com/DS-Homebrew/nds-bootstrap.git "$NDSB"
fi
cd "$NDSB"
git rev-parse -q --verify achievements >/dev/null || git checkout -q -b achievements 3f740a4
git checkout -q achievements
git checkout -q -- .                 # upstream's files as they were: apply.py makes every change afresh
python3 "$HERE/apply.py"
[ -x "$HOME/dkp-20241104/opt/devkitpro/devkitARM/bin/arm-none-eabi-gcc" ] || bash "$HERE/pull_dkp.sh"
export DEVKITPRO=$HOME/dkp-20241104/opt/devkitpro DEVKITARM=$HOME/dkp-20241104/opt/devkitpro/devkitARM
export PATH=$DEVKITARM/bin:$DEVKITPRO/tools/bin:$HOME/bin:$PATH
mkdir -p "$HOME/bin"
[ -x "$HOME/bin/lzss" ] || gcc lzss.c -o "$HOME/bin/lzss"
# one job at a time: two of its loaders share objects (a parallel build races on them)
make -C retail nightly > "$REPO/out/ndsb-build.log" 2>&1 || { tail -30 "$REPO/out/ndsb-build.log"; exit 1; }
mkdir -p "$REPO/out/_nds"
cp retail/bin/nds-bootstrap-nightly.nds "$REPO/out/_nds/nds-bootstrap-nightly.nds"
echo "out/_nds/nds-bootstrap-nightly.nds: $(stat -c %s "$REPO/out/_nds/nds-bootstrap-nightly.nds") bytes (SD card: /_nds/)"
