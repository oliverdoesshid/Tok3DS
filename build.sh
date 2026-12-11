#!/bin/sh
# Build tiktok3ds.3dsx and tiktok3ds.cia. Run it in this folder: bash build.sh
set -e
cd "$(dirname "$0")"

if [ -z "${DEVKITPRO:-}" ] && [ -n "${DEVKITARM:-}" ]; then
	DEVKITPRO=${DEVKITARM%/devkitARM}
fi
DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
DEVKITARM=${DEVKITARM:-$DEVKITPRO/devkitARM}
export DEVKITPRO DEVKITARM
export PATH="$DEVKITPRO/tools/bin:$DEVKITARM/bin:$PATH"

if [ ! -f "$DEVKITARM/3ds_rules" ]; then
	echo "devkitPro was not found in $DEVKITPRO." >&2
	echo "Set DEVKITPRO, or on Windows run build.cmd." >&2
	exit 1
fi

# An old .cia must not pass for this build: when makerom is missing, make
# skips the .cia and says so.
rm -f tiktok3ds.cia
make -j4
# Keep only what a user needs: the .3dsx and the .cia.
rm -f tiktok3ds.elf tiktok3ds.map tiktok3ds.smdh ./*.tmp
if [ -f tiktok3ds.cia ]; then
	echo "Done: $(pwd)/tiktok3ds.cia"
else
	echo "Done: $(pwd)/tiktok3ds.3dsx"
fi
