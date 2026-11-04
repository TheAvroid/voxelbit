#!/usr/bin/env bash
# proton-test.sh -- does voxelbit run under Proton on this Linux GPU box?
#
# The cloud-play plan rents Vast.ai machines, and Vast only offers Linux
# (its VMs must use docker.io/vastai/kvm Ubuntu images). voxelbit is a Windows
# game: D3D12 ray queries, DLSS Ray Reconstruction, NRC (which loads CUDA
# behind the renderer), Streamline frame generation. This script answers, on
# the real rented machine, which of those survive Proton -- before anything
# else of the cloud service gets built.
#
# WHAT IT DOES
#   1. checks the box: NVIDIA driver, Vulkan, a display, the NGX files DLSS needs
#   2. installs GE-Proton + umu-launcher (latest releases, versions logged)
#   3. gets the game: the shipped installer from voxelbit.net (default), or a
#      folder you copied over with --from
#   4. runs it once per pass -- D3D12, D3D12 without Streamline, the
#      engine's own --vulkan mode, and D3D12 with the CUDA-backed NRC SDK
#      (--nrc-sdk; off in the shipped game) -- rendering N frames to a screenshot
#   5. writes REPORT.txt: per pass, device / DLSS RR / NRC / CUDA / frame gen /
#      PhysX / "a ray-traced frame came out" -- plus the raw logs, GPU samples
#      and the screenshots, all in one results-*.tar.gz
#
# USAGE (on the Ubuntu machine)
#   bash proton-test.sh                         # download the installer, all passes
#   bash proton-test.sh --from ~/voxelbit       # a game folder copied over instead
#   bash proton-test.sh --passes "vulkan" --frames 600 --timeout 1200
#   bash proton-test.sh --dev-root /media/pop-os/XXXX/voxelbit
#       the DEV build straight off the Windows drive: the prefix's C:\voxelbit becomes a link to that
#       folder, so the game sees exactly the paths it has on Windows, and v1.exe runs from
#       C:\voxelbit\engine\build\bin\Release. No installer, no website upload.
#
# Copying the installed game over from Windows instead of downloading it
# (PowerShell, fill in the host/port Vast shows for the machine):
#   scp -P PORT -r "$env:LOCALAPPDATA\voxelbit" root@HOST:~/voxelbit
#
# If this file picked up Windows line endings on the way:  sed -i 's/\r$//' proton-test.sh

set -uo pipefail

# ---- options ---------------------------------------------------------------
WORK="${WORK:-$HOME/vb-proton}"
FROM=""
DEVROOT=""
URL="https://voxelbit.net/voxelbit.exe"
# VULKAN FIRST (round 3, 2026-10-17): the engine has a working Vulkan backend now -- Slang compiles
# straight to SPIR-V, so dxil-spirv (both earlier blockers) is never involved. vulkan-nosl = without
# Streamline (no frame generation), in case the interposer is what trips. The D3D12 passes stay
# for comparison; d3d12-nosl before d3d12 because Streamline overflowed the stack under Proton
# (PROTON-FINDINGS.txt 5).
# ROUND 4 (2026-10-17): Streamline is OFF under Wine by default now (main.cpp -- with it on, --vulkan hung
# at the end of loading), so "vulkan" alone is the cloud configuration; "vulkan-sl" forces it back on.
PASSES="vulkan"
FRAMES=300
TIMEOUT=900          # seconds per pass; the first run compiles every shader
while [ $# -gt 0 ]; do
  case "$1" in
    --from)    FROM="$2"; shift 2 ;;
    --dev-root) DEVROOT="$2"; shift 2 ;;
    --url)     URL="$2"; shift 2 ;;
    --passes)  PASSES="$2"; shift 2 ;;
    --frames)  FRAMES="$2"; shift 2 ;;
    --timeout) TIMEOUT="$2"; shift 2 ;;
    -h|--help) sed -n 2,33p "$0"; exit 0 ;;
    *) echo "unknown option: $1" >&2; exit 2 ;;
  esac
done

OUT="$WORK/results-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$WORK" "$OUT"
REPORT="$OUT/REPORT.txt"
say()  { echo "== $*" | tee -a "$OUT/steps.log"; }
note() { echo "$*" >> "$REPORT"; }
SUDO=""; [ "$(id -u)" -ne 0 ] && SUDO="sudo"

note "voxelbit proton test -- $(date -u '+%Y-%m-%d %H:%M UTC') on $(hostname)"
note "$(. /etc/os-release 2>/dev/null; echo "${PRETTY_NAME:-unknown OS}"), kernel $(uname -r)"
note ""

# ---- 1. the box ------------------------------------------------------------
say "checking the machine"
if ! command -v nvidia-smi >/dev/null; then
  note "FAIL  no nvidia-smi -- no NVIDIA driver on this machine, nothing else can work"
  echo "no NVIDIA driver"; exit 1
fi
note "gpu    $(nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv,noheader)"

# Vulkan device creation fails (VK_ERROR_INITIALIZATION_FAILED) without /dev/nvidia-uvm, and the
# Pop!_OS live USB does not make it (PROTON-FINDINGS.txt 1). nvidia-modprobe -u -c=0 loads the
# module and creates the node the way the driver's own tools do.
if [ ! -e /dev/nvidia-uvm ]; then
  $SUDO modprobe nvidia-uvm 2>/dev/null
  command -v nvidia-modprobe >/dev/null && $SUDO nvidia-modprobe -u -c=0 2>/dev/null
  # the live USB has no nvidia-modprobe (round 2, 2026-10-17): make the node by hand from the
  # major number the loaded module registered
  if [ ! -e /dev/nvidia-uvm ]; then
    UVM_MAJOR=$(awk '$2=="nvidia-uvm"{print $1}' /proc/devices)
    [ -n "$UVM_MAJOR" ] && $SUDO mknod -m 666 /dev/nvidia-uvm c "$UVM_MAJOR" 0 2>/dev/null
  fi
  if [ -e /dev/nvidia-uvm ]; then note "uvm    /dev/nvidia-uvm was missing -- created"
  else note "WARN  /dev/nvidia-uvm missing and could not be created -- Vulkan will likely fail"; fi
fi

$SUDO apt-get update -qq >/dev/null 2>&1
$SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y -qq \
  curl ca-certificates python3 tar xz-utils unzip vulkan-tools xvfb >>"$OUT/apt.log" 2>&1 \
  || note "WARN  apt-get install had errors -- see apt.log"

if vulkaninfo --summary >"$OUT/vulkaninfo.txt" 2>&1 && grep -qi nvidia "$OUT/vulkaninfo.txt"; then
  note "vulkan NVIDIA Vulkan driver found ($(grep -m1 -i 'apiVersion' "$OUT/vulkaninfo.txt" | tr -s ' '))"
else
  note "FAIL  Vulkan does not see the NVIDIA GPU -- Proton (vkd3d-proton) needs it; see vulkaninfo.txt"
fi

# DLSS under Proton needs the driver's Windows-side NGX files; Proton copies
# them into the prefix when PROTON_ENABLE_NVAPI=1.
NGX=$(ls /usr/lib/x86_64-linux-gnu/nvidia/wine/nvngx.dll /usr/lib/nvidia/wine/nvngx.dll \
         /usr/lib64/nvidia/wine/nvngx.dll 2>/dev/null | head -1)
if [ -n "$NGX" ]; then note "ngx    $NGX"
else note "WARN  driver's wine/nvngx.dll not found -- DLSS will likely be unavailable"; fi

# A display: the engine opens a (minimized) window even for a screenshot run.
XVFB_PID=""
if [ -z "${DISPLAY:-}" ]; then
  if [ -S /tmp/.X11-unix/X0 ]; then export DISPLAY=:0
  else
    Xvfb :99 -screen 0 1920x1080x24 >"$OUT/xvfb.log" 2>&1 & XVFB_PID=$!
    export DISPLAY=:99; sleep 2
    note "WARN  no desktop running -- using Xvfb :99; a present failure may be Xvfb, not Proton"
  fi
fi
note "display $DISPLAY"
note ""

# ---- 2. Proton + umu -------------------------------------------------------
latest_asset() {   # repo, regex -> download URL of the newest matching asset
  curl -fsSL "https://api.github.com/repos/$1/releases/latest" | python3 -c "
import json,re,sys
for a in json.load(sys.stdin)['assets']:
    if re.search(r'$2', a['name']): print(a['browser_download_url']); break"
}
say "installing GE-Proton and umu-launcher"
if [ ! -d "$WORK/proton" ]; then
  u=$(latest_asset GloriousEggroll/proton-ge-custom '^GE-Proton[0-9-]+(-x86_64)?\.tar\.gz$')   # not the -aarch64 one
  [ -z "$u" ] && { note "FAIL  could not find a GE-Proton release"; exit 1; }
  mkdir -p "$WORK/proton" && curl -fsSL "$u" | tar -xz -C "$WORK/proton"
fi
PROTONPATH=$(ls -d "$WORK"/proton/*/ | head -1); PROTONPATH=${PROTONPATH%/}
if [ ! -d "$WORK/umu" ]; then
  u=$(latest_asset Open-Wine-Components/umu-launcher 'zipapp\.tar$')
  [ -z "$u" ] && { note "FAIL  could not find an umu-launcher release"; exit 1; }
  mkdir -p "$WORK/umu" && curl -fsSL "$u" | tar -x -C "$WORK/umu"
fi
UMU=$(find "$WORK/umu" -name umu-run -type f | head -1)
note "proton $(basename "$PROTONPATH")   umu $(basename "$(dirname "$UMU")")"

export PROTONPATH GAMEID=umu-0 WINEPREFIX="$WORK/prefix"
export PROTON_ENABLE_NVAPI=1 DXVK_ENABLE_NVAPI=1 PROTON_LOG=1 PROTON_LOG_DIR="$OUT"
export VKD3D_CONFIG=dxr11
# Proton's default nvcuda.dll is a stub and Falcor crashed on it; the real passthrough lets it report
# "CUDA is unavailable" and carry on (PROTON-FINDINGS.txt 2 -- the game does not need CUDA).
export PROTON_NVIDIA_NVCUDA=1
# Falcor's own shader cache stays on the Linux side, never in the Windows build folder.
mkdir -p "$WORK/shadercache"
SC="$WORK/shadercache"
export V2_SHADER_CACHE_DIR="Z:$(printf '%s' "$SC" | tr '/' '\\')"   # Wine's Z: is /, so this is the same folder

# ---- 3. the game -----------------------------------------------------------
say "getting the game"
if [ -n "$DEVROOT" ]; then
  [ -f "$DEVROOT/engine/build/bin/Release/v1.exe" ] \
    || { note "FAIL  no engine/build/bin/Release/v1.exe under $DEVROOT -- is the Windows drive open in Files?"; exit 1; }
  # Make the prefix once (umu creates it on first run), then C:\voxelbit -> the Windows folder.
  [ -d "$WINEPREFIX/drive_c" ] || "$UMU" "" >"$OUT/prefix.log" 2>&1   # umu-run "" = make the prefix only
  if [ -e "$WINEPREFIX/drive_c/voxelbit" ] && [ ! -L "$WINEPREFIX/drive_c/voxelbit" ]; then
    mv "$WINEPREFIX/drive_c/voxelbit" "$WINEPREFIX/drive_c/voxelbit-installed"
  fi
  ln -sfn "$DEVROOT" "$WINEPREFIX/drive_c/voxelbit"
  GAME="$WINEPREFIX/drive_c/voxelbit/engine/build/bin/Release"
  note "game   DEV build, C:\\voxelbit -> $DEVROOT ($(stat -c %y "$GAME/v1.exe" | cut -d. -f1))"
elif [ -n "$FROM" ]; then
  GAME="$FROM"
  note "game   copied folder $FROM"
else
  GAME="$WINEPREFIX/drive_c/voxelbit"
  if [ ! -f "$GAME/voxelbit.exe" ]; then
    curl -fL -o "$WORK/voxelbit-setup.exe" "$URL" 2>>"$OUT/steps.log" \
      || { note "FAIL  download of $URL failed"; exit 1; }
    # /VERYSILENT also skips the installer's "launch now" (skipifsilent).
    "$UMU" "$WORK/voxelbit-setup.exe" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP- \
      '/DIR=C:\voxelbit' >"$OUT/install.log" 2>&1
  fi
  note "game   installer $URL ($(stat -c %s "$WORK/voxelbit-setup.exe" 2>/dev/null || echo '?') bytes)"
fi
EXE=""
for e in voxelbit.exe v1.exe; do [ -f "$GAME/$e" ] && { EXE=$e; break; }; done
[ -z "$EXE" ] && { note "FAIL  no voxelbit.exe or v1.exe in $GAME -- see install.log"; exit 1; }
note ""

# ---- 4. the passes ---------------------------------------------------------
pass_line() {   # log, pattern, fail-pattern, label
  local hit; hit=$(grep -m1 -E "$2" "$1" | sed 's/^ *//')
  if [ -z "$hit" ]; then note "  ??    $4: no line in the log (never got that far)"
  elif [ -n "$3" ] && echo "$hit" | grep -qE "$3"; then note "  FAIL  $hit"
  else note "  ok    $hit"; fi
}
for P in $PASSES; do
  case "$P" in
    d3d12)      ARGS="" ;;
    d3d12-nosl) ARGS="--no-sl" ;;
    vulkan)     ARGS="--vulkan" ;;
    vulkan-nosl) ARGS="--vulkan --no-sl" ;;
    vulkan-sl)  ARGS="--vulkan --sl" ;;
    nrc-sdk)    ARGS="--nrc-sdk" ;;   # the CUDA-backed SDK; OFF in the shipped game
    *) note "skipping unknown pass $P"; continue ;;
  esac
  say "pass $P (up to ${TIMEOUT}s)"
  LOG="$OUT/game-$P.log"; SHOT="proton-$P.png"
  rm -f "$GAME/$SHOT"
  nvidia-smi --query-gpu=timestamp,utilization.gpu,memory.used,power.draw \
    --format=csv -l 2 >"$OUT/gpu-$P.csv" 2>/dev/null & SMI=$!
  START=$(date +%s); touch "$OUT/.pass-start"
  # An explicit 1280x720 window: started at the full-screen size, vkd3d-proton refuses the first
  # swap chain resize with E_FAIL (PROTON-FINDINGS.txt 6). A stream is 720p/1080p anyway.
  # THE GAME'S OWN LINES go to a file of their own (V2_STDOUT_FILE, main.cpp): under Wine its stdout never
  # reaches the umu log, so the device / DLSS / PhysX / fps lines were missing from rounds 1-3.
  V2LOG="$OUT/v2-$P.log"; rm -f "$V2LOG"
  export V2_STDOUT_FILE="Z:$(printf '%s' "$V2LOG" | tr '/' '\\')"
  # THE WORLD: the dev tree has the real Tahoe map, and the camera the Windows tests use stands in the
  # forest on it (--tahoe alone is the forest strip, whose middle that camera is off -- sky only)
  # ...AS A PLAYER (--player, what player.bat and a cloud session run): a fresh Wine prefix has no settings
  # file, and the defaults are the wiped world's -- every WORLD layer off, so round 3's first pass showed
  # bare ground and sky. A players' build forces every layer, life and the wind on.
  if [ -n "$DEVROOT" ]; then
    WORLD=(--player --clip-dem C:/voxelbit/engine/assets/dem/tahoe40.vbdem --no-dome --granite
           --cam-x -7651 --cam-z 13491 --pitch -15)
  else
    WORLD=(--player --tahoe)
  fi
  ( cd "$GAME" && timeout -k 30 "$TIMEOUT" "$UMU" "./$EXE" "${WORLD[@]}" --no-sound \
      --windowed --loading-window --width 1280 --height 720 --stats \
      $ARGS --shot "$SHOT" --shot-frame "$FRAMES" ) >"$LOG" 2>&1
  unset V2_STDOUT_FILE
  [ -s "$V2LOG" ] && LOG="$V2LOG"   # read the game's lines where they really are
  CODE=$?; SECS=$(( $(date +%s) - START ))
  kill $SMI 2>/dev/null
  pkill -f "$EXE" 2>/dev/null; "$PROTONPATH/files/bin/wineserver" -k 2>/dev/null
  # only the logs THIS pass wrote -- a dev build folder holds thousands of old v1.exe.N.log files
  find "$GAME" -maxdepth 1 -name '*.log' -newer "$OUT/.pass-start" -exec cp {} "$OUT/" \; 2>/dev/null
  for f in "$OUT"/v1.exe.*.log "$OUT"/voxelbit.exe.*.log; do [ -f "$f" ] && mv "$f" "$OUT/$P-$(basename "$f")"; done
  # Proton rewrites steam-<id>.log every run: keep each pass's own
  for f in "$OUT"/steam-*.log; do [ -f "$f" ] && mv "$f" "$OUT/$P-$(basename "$f")"; done

  note "PASS $P  ($([ -z "$ARGS" ] && echo default || echo "$ARGS"), ${SECS}s, exit $CODE$([ $CODE -eq 124 ] && echo ' = TIMED OUT'))"
  pass_line "$LOG" '^v2 -- Falcor'        ''             'device'
  pass_line "$LOG" '^  gpu  '             'unreported'   'gpu / video memory'
  pass_line "$LOG" '^  dlss     (ray|unav)' 'unavailable' 'DLSS Ray Reconstruction'
  if [ "$P" = nrc-sdk ]; then pass_line "$LOG" '^  nrc sdk' 'unavailable' 'NRC SDK'
  else note "  --    NRC SDK off by default (the game's own NRC shaders run, no CUDA)"; fi
  pass_line "$LOG" '^  cuda  '            'unavailable'  'CUDA'
  pass_line "$LOG" '^  sl  '              'refused|unavailable' 'Streamline frame generation'
  pass_line "$LOG" '^  physx'             'unavailable'  'PhysX'
  FPS=$(grep -E '^  [0-9.]+ fps' "$LOG" | tail -n 3 | sed 's/^ *//' | cut -c1-90 | paste -sd'|')
  if [ -n "$FPS" ]; then note "  fps   last seconds: $FPS"; else note "  ??    fps: no --stats line"; fi
  if [ -s "$GAME/$SHOT" ]; then
    cp "$GAME/$SHOT" "$OUT/"
    note "  ok    a ray-traced frame came out after $FRAMES frames -> $SHOT (look at it)"
  else
    note "  FAIL  no screenshot -- the game never finished $FRAMES frames"
    note "        last lines:"; tail -n 8 "$LOG" | sed 's/^/          /' >>"$REPORT"
  fi
  PEAK=$(awk -F', ' 'NR>1{gsub(/ MiB/,"",$3); if($3+0>m)m=$3+0} END{print m+0}' "$OUT/gpu-$P.csv")
  note "  vram  peak ${PEAK} MiB"
  note ""
done

# Proton's own log: the lines that name the NVIDIA pieces.
note "proton log, NVIDIA-related lines (first 30):"
cat "$OUT"/*steam-*.log 2>/dev/null | grep -iE 'nvcuda|nvngx|nvapi|cuda|dlss|ngx' | head -30 \
  | sed 's/^/  /' >>"$REPORT"

[ -n "$XVFB_PID" ] && kill "$XVFB_PID" 2>/dev/null
tar -czf "$OUT.tar.gz" -C "$WORK" "$(basename "$OUT")"
say "done -- $REPORT"
echo
cat "$REPORT"
echo
echo "everything: $OUT.tar.gz"
