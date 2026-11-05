#!/usr/bin/env bash
# run.sh -- run.bat for Linux (the native port, 2026-11-04): the same world, keys and settings, natively.
#   1. builds the engine first (engine/build.sh -- ninja does nothing when nothing changed);
#      VOXELBIT_NOBUILD=1 starts the last build as it is.
#   2. starts the game; the build's and the game's output go to engine/build/run.log, the five sessions before it
#      to engine/build/logs/run-1..5.log (a crash's log is there after the next launch). Arguments pass through.
# The maps are not in git (tahoe80CC alone is 47 GB): the data root is this checkout when it has the map, else the
# Windows checkout on the dual-boot drive, else whatever VOXELBIT_DATA says.
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE=$HERE/engine
EXE=$ENGINE/build/linux/bin/Release/v1
LOG=$ENGINE/build/run.log
MAP=engine/assets/dem/tahoe80CC.vbdem

if [ -z "${VOXELBIT_DATA:-}" ]; then
  if [ -f "$HERE/$MAP" ]; then VOXELBIT_DATA=$HERE
  else
    WIN=$(findmnt -nro TARGET -S /dev/nvme0n1p3 2>/dev/null | head -1)
    [ -z "$WIN" ] && udisksctl mount -b /dev/nvme0n1p3 >/dev/null 2>&1 && WIN=$(findmnt -nro TARGET -S /dev/nvme0n1p3 | head -1)
    [ -n "$WIN" ] && [ -f "$WIN/voxelbit/$MAP" ] && VOXELBIT_DATA=$WIN/voxelbit
  fi
fi
export VOXELBIT_DATA=${VOXELBIT_DATA:-$HERE} VOXELBIT_HOME=${VOXELBIT_HOME:-$HERE}

mkdir -p "$ENGINE/build/logs"
rm -f "$ENGINE/build/logs/run-5.log"
for i in 4 3 2 1; do [ -f "$ENGINE/build/logs/run-$i.log" ] && mv -f "$ENGINE/build/logs/run-$i.log" "$ENGINE/build/logs/run-$((i+1)).log"; done
[ -f "$LOG" ] && cp -f "$LOG" "$ENGINE/build/logs/run-1.log"
echo "run: $(date) -- linux, native" > "$LOG"

if [ "${VOXELBIT_NOBUILD:-0}" != "1" ]; then
  "$ENGINE/build.sh" >> "$LOG" 2>&1 || { echo "run: the build failed -- see $LOG" | tee -a "$LOG"; [ -x "$EXE" ] || exit 1; }
fi
[ -x "$EXE" ] || { echo "run: no build at $EXE -- see $LOG"; exit 1; }

# run.bat's environment, unchanged (see run.bat for the measurements behind each number)
export V2_DECK_ALL=1 V2_TREE_SLOTS=5767168 V2_CANOPY=0 V2_CANOPY_FAR=1.334 V2_CANOPY_LOD=-2 V2_ONLINE_FORCE=1

WORLD=(--clip-dem "$VOXELBIT_DATA/$MAP" --no-dome --granite --forest-spawn)
case " $* " in *" --clip-dem "*) WORLD=() ;; esac
cd "$(dirname "$EXE")" || exit 1
exec "$EXE" --loading-window --load-trace --build-mode "${WORLD[@]}" "$@" >> "$LOG" 2>&1
