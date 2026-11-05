#!/usr/bin/env bash
# player.sh -- player.bat for Linux (the native port, 2026-11-04): the players' build -- --player, no developer
# keys, no build step -- on tahoe80OA. Output to engine/build/player.log. Data root as run.sh finds it.
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
EXE=$HERE/engine/build/linux/bin/Release/v1
MAP=engine/assets/dem/tahoe80OA.vbdem
if [ -z "${VOXELBIT_DATA:-}" ]; then
  if [ -f "$HERE/$MAP" ]; then VOXELBIT_DATA=$HERE
  else
    WIN=$(findmnt -nro TARGET -S /dev/nvme0n1p3 2>/dev/null | head -1)
    [ -z "$WIN" ] && udisksctl mount -b /dev/nvme0n1p3 >/dev/null 2>&1 && WIN=$(findmnt -nro TARGET -S /dev/nvme0n1p3 | head -1)
    [ -n "$WIN" ] && [ -f "$WIN/voxelbit/$MAP" ] && VOXELBIT_DATA=$WIN/voxelbit
  fi
fi
export VOXELBIT_DATA=${VOXELBIT_DATA:-$HERE} VOXELBIT_HOME=${VOXELBIT_HOME:-$HERE}
[ -x "$EXE" ] || { echo "player: no build at $EXE -- run engine/build.sh"; exit 1; }
WORLD=(--clip-dem "$VOXELBIT_DATA/$MAP" --no-dome --granite --forest-spawn)
case " $* " in *" --clip-dem "*) WORLD=() ;; esac
cd "$(dirname "$EXE")" || exit 1
exec "$EXE" --player --loading-window "${WORLD[@]}" "$@" > "$HERE/engine/build/player.log" 2>&1
