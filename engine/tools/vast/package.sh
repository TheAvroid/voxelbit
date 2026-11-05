#!/usr/bin/env bash
# package.sh -- EVERYTHING A vast.ai BOX NEEDS, as release assets (2026-11-04; read README.md beside this first).
#
# Three things, each a zstd'd tar cut into parts under GitHub's 2 GiB-per-asset limit, plus SHA256SUMS:
#   voxelbit-bin    the Linux build (engine/build/linux/bin/Release): v1, libFalcor and the fork's libraries, DLSS, the
#                   shaders and their cache. Falcor's fork is not in git -- this is how it gets to the box.
#   voxelbit-data   what the game reads from VOXELBIT_DATA besides maps (measured with strace on a headless run):
#                   game/, engine/assets without dem/ (392 GB) and llm/ (the bot's model), and source/wip (three .vox)
#   map-<name>      a PUBLISHED map (tools/mapserve.py publish): Tahoe 80 km is 11 GB that way, not 49.7 -- its ground
#                   is the .vbtile, baked from the .vbdem and .vbcov, which are left behind
#
#   VOXELBIT_DATA=/media/.../voxelbit engine/tools/vast/package.sh [map] [out dir]
#     map: default tahoe80CC (published under $VOXELBIT_MAPS, default ~/voxelbit-maps)
#     out: default <repo>/dist/vast
#   BIN_ONLY=1: only the build again (and SHA256SUMS, onstart.sh, play.py) -- the data's and the map's parts are left as
#   they are, so a new build goes up in minutes and an upload of the map already running is not disturbed
set -euo pipefail
ENGINE=$(cd "$(dirname "$0")/../.." && pwd)
REL=$ENGINE/build/linux/bin/Release
DATA=${VOXELBIT_DATA:?set VOXELBIT_DATA to the data root (the voxelbit folder with game/ and engine/assets/)}
MAPS=${VOXELBIT_MAPS:-$HOME/voxelbit-maps}
MAP=${1:-tahoe80CC}
OUT=${2:-$(cd "$ENGINE/.." && pwd)/dist/vast}
PART=1900M   # (GitHub: under 2 GiB an asset)

[ -x "$REL/v1" ] || { echo "package: no build at $REL -- run engine/build.sh"; exit 1; }
[ -f "$MAPS/$MAP/manifest.txt" ] || { echo "package: $MAP is not published under $MAPS -- tools/mapserve.py publish $MAP --from <the .vbdem without its extension>"; exit 1; }
mkdir -p "$OUT"
BIN_ONLY=${BIN_ONLY:-0}
if [ "$BIN_ONLY" = 1 ]; then
    ls "$OUT"/voxelbit-data.tar.zst.part* "$OUT"/map-"$MAP".tar.zst.part* >/dev/null || { echo "package: BIN_ONLY needs a full package in $OUT first"; exit 1; }
    rm -f "$OUT"/voxelbit-bin.* "$OUT"/SHA256SUMS
else
    rm -f "$OUT"/voxelbit-bin.* "$OUT"/voxelbit-data.* "$OUT"/map-"$MAP".* "$OUT"/SHA256SUMS
fi

pack() {   # pack <name> <tar args...>: a zstd'd tar, cut into parts
    local name=$1; shift
    echo "package: $name ..."
    tar "$@" -cf - | zstd -T0 -q -"${ZLEVEL:-6}" | split -b "$PART" -d -a 2 - "$OUT/$name.tar.zst.part"
    ls -la "$OUT/$name".tar.zst.part* | awk '{s += $5} END {printf "package:   %.2f GB in %d part(s)\n", s / 1e9, NR}'
}
# (this machine's logs and crash notes stay here)
pack voxelbit-bin -C "$REL" --exclude='*.log' --exclude='v2-crash*' --exclude='core*' . -C "$ENGINE/tools" mapserve.py   # (+ the map server)
if [ "$BIN_ONLY" != 1 ]; then
    pack voxelbit-data -C "$DATA" --exclude='engine/assets/dem' --exclude='engine/assets/llm' game engine/assets source/wip
    ZLEVEL=3 pack "map-$MAP" -C "$MAPS" "$MAP"   # (mostly the ground's tiles, which hardly compress: a fast level)
fi

( cd "$OUT" && sha256sum voxelbit-bin.* voxelbit-data.* map-"$MAP".* > SHA256SUMS )
# what the box runs is the same commit's onstart.sh (it is also fetched by URL -- README.md)
cp "$ENGINE/tools/vast/onstart.sh" "$ENGINE/tools/vast/play.py" "$OUT/"
du -sh "$OUT"
echo "package: done -> $OUT (upload with engine/tools/vast/upload.sh)"
