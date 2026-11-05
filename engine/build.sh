#!/usr/bin/env bash
# build.sh -- build.bat for Linux (the native port, 2026-11-04).
#
# Same shape as build.bat: Falcor is the top-level CMake project and this directory joins it through
# FALCOR_EXTERNAL_APP_DIR; v1 builds with v2's own Slang (external/slang, 2026.13.1 -- see build.bat for why
# it must be this one and why BUILD_DIR is typed STRING); USD is off. Vulkan is the only API on Linux.
#
# Setting up external/ the first time (it is not in git; see PATCHES.md "Rebuilding the fork on Linux"):
#   external/falcor   the fork, copied from the Windows checkout, then its packman step for linux-x86_64
#   external/slang    slang-2026.13.1-linux-x86_64.tar.gz from github.com/shader-slang/slang/releases
#
# USAGE   engine/build.sh            configure once, then build v1 (Release) into engine/build/linux
#         JOBS=8 engine/build.sh     fewer compile jobs (default 20 of this machine's 28 threads)
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
FALCOR_DIR=${FALCOR_DIR:-$HERE/external/falcor}
OUT=$HERE/build/linux
CMAKE=$FALCOR_DIR/tools/.packman/cmake/bin/cmake
NINJA=$FALCOR_DIR/tools/.packman/ninja/ninja

[ -f "$FALCOR_DIR/CMakeLists.txt" ] || { echo "v1: no Falcor checkout at $FALCOR_DIR (see PATCHES.md)"; exit 1; }
[ -x "$CMAKE" ] || { echo "v1: no packman cmake -- run Falcor's packman step for linux-x86_64 first"; exit 1; }
[ -f "$HERE/external/slang/lib/libslang.so" ] || { echo "v1: no Slang 2026.13.1 at $HERE/external/slang"; exit 1; }

# miniaudio (platform/xaudio_linux.h): one pinned header, checked
MA=$HERE/external/miniaudio/miniaudio.h
MA_SHA=ac7af4de748b7e26b777f37e01cee313a308a7296a3eb080e2906b320cc55c89
if [ ! -f "$MA" ] || ! echo "$MA_SHA  $MA" | sha256sum -c --status; then
  echo "v1: fetching miniaudio 0.11.25"
  mkdir -p "$(dirname "$MA")"
  curl -fsSL -o "$MA" https://raw.githubusercontent.com/mackron/miniaudio/0.11.25/miniaudio.h
  echo "$MA_SHA  $MA" | sha256sum -c --status || { echo "v1: miniaudio.h does not match its pinned hash"; rm -f "$MA"; exit 1; }
fi

# the DLSS SDK's Linux half (render/dlss.h, render/dlssg_linux.h): headers, libnvsdk_ngx.a, the three models
DL=$HERE/external/dlss
if [ ! -f "$DL/lib/Linux_x86_64/libnvsdk_ngx.a" ]; then
  echo "v1: fetching the DLSS SDK 310.9.16 (Linux)"
  R=https://raw.githubusercontent.com/NVIDIA/DLSS/v310.9.16
  mkdir -p "$DL/include" "$DL/lib/Linux_x86_64/rel"
  for f in $(curl -fsSL "https://api.github.com/repos/NVIDIA/DLSS/contents/include?ref=v310.9.16" | python3 -c "import json,sys; print(' '.join(e['name'] for e in json.load(sys.stdin)))"); do
    curl -fsSL -o "$DL/include/$f" "$R/include/$f"
  done
  curl -fsSL -o "$DL/lib/Linux_x86_64/libnvsdk_ngx.a" "$R/lib/Linux_x86_64/libnvsdk_ngx.a"
  for f in libnvidia-ngx-dlss.so.310.9.16 libnvidia-ngx-dlssd.so.310.9.16 libnvidia-ngx-dlssg.so.310.9.16; do
    curl -fsSL -o "$DL/lib/Linux_x86_64/rel/$f" "$R/lib/Linux_x86_64/rel/$f"
  done
  curl -fsSL -o "$DL/LICENSE.txt" "$R/LICENSE.txt"
fi

# CUDA when the toolkit is here (render/cuda.h): Ubuntu 24.04's is 12.0, whose nvcc takes GCC 12 at most -- the host
# compiler for .cu only (apt install nvidia-cuda-toolkit g++-12); everything else stays on the default GCC
CUDA_ARGS=()
if command -v nvcc >/dev/null && command -v g++-12 >/dev/null; then
  CUDA_ARGS=(-DCMAKE_CUDA_COMPILER="$(command -v nvcc)" -DCMAKE_CUDA_HOST_COMPILER="$(command -v g++-12)")
fi

if [ ! -f "$OUT/CMakeCache.txt" ]; then
  "$CMAKE" -S "$FALCOR_DIR" -B "$OUT" -G "Ninja Multi-Config" \
    -DCMAKE_MAKE_PROGRAM="$NINJA" \
    -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ \
    -DFALCOR_EXTERNAL_APP_DIR="$HERE" \
    -DFALCOR_ENABLE_USD=OFF \
    -DFALCOR_LOCAL_SLANG=ON \
    -DFALCOR_LOCAL_SLANG_DIR="$HERE/external/slang" \
    -DFALCOR_LOCAL_SLANG_BUILD_DIR:STRING=. \
    -DV2_D3D12_PREVIEW=OFF -DV2_LIVE=OFF \
    -DV2_DLSS_DIR="$HERE/external/dlss" \
    -DV2_SHARC_DIR="$HERE/external/sharc" \
    "${CUDA_ARGS[@]}"
fi
"$CMAKE" --build "$OUT" --config Release --target v1 -j "${JOBS:-20}"
echo "v1: built $OUT/bin/Release/v1"
