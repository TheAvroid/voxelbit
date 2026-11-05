#!/usr/bin/env bash
# splash_xvfb.sh -- the Linux loading screen OFF SCREEN (2026-11-04): builds tests/splash_xvfb.cpp against the engine
# build's own splash object, runs it on a private Xvfb display with a fake load, and grabs frames from that display
# into OUT (default ./splash-frames). Nothing appears on the desktop and nothing plays on its speakers.
#   tools/splash_xvfb.sh [OUT] [W H] [secs] [marks]       (needs: xvfb, ffmpeg; run engine/build.sh first)
set -euo pipefail
ENGINE=$(cd "$(dirname "$0")/.." && pwd)
B=$ENGINE/build/linux
OUT=${1:-./splash-frames}; W=${2:-1920}; H=${3:-1080}; SECS=${4:-8}; MARKS=${5:-40}
DATA=${VOXELBIT_DATA:-$(cd "$ENGINE/.." && pwd)}
mkdir -p "$OUT"
flags() { awk -v k="  $1 = " '/build .*splash_linux\.cpp\.o:/{f=1} f&&index($0,k)==1{print substr($0,length(k)+1); exit}' "$B/CMakeFiles/impl-Release.ninja"; }
O=$B/external_app/CMakeFiles/v1.dir/Release/src/platform
eval g++ "$(flags DEFINES)" "$(flags INCLUDES)" "$(flags FLAGS)" -o "$OUT/splash_xvfb" "$ENGINE/tests/splash_xvfb.cpp" \
    "$O/splash_linux.cpp.o" "$O/miniaudio_impl.c.o" -L"$B/bin/Release" -lFalcor -Wl,-rpath,"$B/bin/Release" -lX11 -lXext -lpthread -ldl -lm
N=:$((90 + RANDOM % 9))
Xvfb "$N" -screen 0 "$((W + 64))x$((H + 64))x24" -nolisten tcp >/dev/null 2>&1 & XV=$!
trap 'kill $XV 2>/dev/null' EXIT
sleep 1
DISPLAY=$N V2_SPLASH_SILENT=1 "$OUT/splash_xvfb" "$DATA/engine/assets/loading" "$W" "$H" "$SECS" "$MARKS" & SP=$!
for i in $(seq 1 "$SECS"); do sleep 1; DISPLAY=$N ffmpeg -loglevel error -y -f x11grab -video_size "$((W + 64))x$((H + 64))" -i "$N" -frames:v 1 "$OUT/frame_$i.png" || true; done
wait $SP
echo "splash_xvfb: frames in $OUT; the screen's own log is $(dirname "$(mktemp -u)")/voxelbit-cache/splash.log"
