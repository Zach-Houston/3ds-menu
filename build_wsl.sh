#!/bin/bash
# Builds menu.3dsx in WSL Ubuntu with devkitPro (devdocs/README.md, "Building").
# From PowerShell: wsl -d Ubuntu -- bash /mnt/c/<path to>/3ds-menu/build_wsl.sh [clean]
set -e
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=$DEVKITPRO/devkitARM
export PATH=$DEVKITPRO/tools/bin:$DEVKITARM/bin:$PATH
if [ ! -d "$DEVKITARM" ]; then
	echo "devkitPro isn't installed in this WSL distro (devdocs/README.md, Building)" >&2
	exit 1
fi
cd "$(dirname "$0")"
bash ra/dsmod/build.sh >/dev/null   # the ARM7 achievements module, built into the menu (source/ndsra_mod.s)
rm -f build/ndsra_mod.o
bash gba/build.sh                   # gpSP for the GBA games (out/gba), once
make "$@"
if [ -f menu.3dsx ]; then
	mkdir -p out/3ds/menu
	cp menu.3dsx out/3ds/menu/menu.3dsx
	echo "menu.3dsx: $(stat -c %s menu.3dsx) bytes -> out/3ds/menu/ (copy to the SD card's /3ds/menu/)"
fi
