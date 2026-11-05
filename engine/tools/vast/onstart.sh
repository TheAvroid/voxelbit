#!/usr/bin/env bash
# onstart.sh -- A vast.ai BOX FROM NOTHING TO STREAMING (2026-11-04; README.md beside this says how to launch one).
#
#   1. checks the container can reach the GPU's graphics, its encoder and NGX (NVIDIA_DRIVER_CAPABILITIES=all)
#   2. installs what the build links against (Ubuntu 24.04), and the NVIDIA Vulkan ICD file if the image lacks it
#   3. fetches the release's parts (GitHub API, GH_TOKEN) -- or takes them from ASSET_DIR -- and checks SHA256SUMS
#   4. unpacks the build, its data and the published map under ROOT
#   5. serves the map on 127.0.0.1:8765 (mapserve.py) and runs the game headless into STREAM_URL, started again if it
#      ever exits (unless STREAM_SECONDS: one run of that length, then stop)
#
# THE KNOBS (environment):
#   STREAM_URL     where the video goes -- rtsp://user:pass@host/path, rtmp://..., srt://..., udp://..., or a file path
#   GH_TOKEN       a GitHub token that can read REPO's releases (fine-grained, this repo only, Contents: read-only)
#   REPO, TAG      the release (default TheAvroid/voxelbit, vast-tahoe80CC)      MAP   the published map (tahoe80CC)
#   ASSET_DIR      take the parts from this folder instead of GitHub (a local test; scp'd files)
#   ROOT           where it all goes (default /workspace/voxelbit)
#   FG             frame generation (default 4x: an RTX 50; the game brings it down to what the card can)
#   STREAM_FPS STREAM_WIDTH STREAM_KBPS STREAM_SECONDS   --stream-* (README.md)
#   GAME_ARGS      the rest of the game's flags (default run.sh's world: --build-mode --no-dome --granite --forest-spawn)
#   CABIN          a houses-file line for the place (default the Tahoe fire lookout's): the spawn is that cabin
#   FOREGROUND=1   run the game in this shell instead of in the background
#   PLAY=1         PLAY IT FROM YOUR PC (engine/tools/vast/play.py): the video an SRT listener on VIDEO_PORT (9000/udp),
#                  the keyboard and mouse on INPUT_PORT (9001/tcp), keyed by PLAY_KEY (one is made and printed if unset)
set -euo pipefail
REPO=${REPO:-TheAvroid/voxelbit}
TAG=${TAG:-vast-tahoe80CC}
MAP=${MAP:-tahoe80CC}
ROOT=${ROOT:-/workspace/voxelbit}
FG=${FG:-4x}
GAME_ARGS=${GAME_ARGS:---build-mode --no-dome --granite --forest-spawn}
CABIN=${CABIN-tahoe -7309.20 10154.70 1404.80}
PLAY=${PLAY:-0}
VIDEO_PORT=${VIDEO_PORT:-9000}
INPUT_PORT=${INPUT_PORT:-9001}
if [ "$PLAY" = 1 ]; then
    STREAM_URL=${STREAM_URL:-srt://0.0.0.0:$VIDEO_PORT?mode=listener&latency=60000&pkt_size=1316}
    PLAY_KEY=${PLAY_KEY:-$(head -c 18 /dev/urandom | base64 | tr -d '/+=' | cut -c1-24)}
fi
: "${STREAM_URL:?set STREAM_URL -- where the video goes (rtsp://..., srt://..., or a file path) -- or PLAY=1}"
SUDO=; [ "$(id -u)" = 0 ] || SUDO=sudo
say() { echo "[onstart $(date +%T)] $*"; }
mkdir -p "$ROOT"/{parts,bin,data,maps,home/appdata,logs}

# -- 1. THE GPU, ALL OF IT: compute alone (vast's default) has no Vulkan, no NVENC and no NGX ----------------------
nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv,noheader || { say "no GPU visible"; exit 1; }
have() { ldconfig -p | grep -q "$1"; }
have libGLX_nvidia.so.0 || { say "the driver's Vulkan/graphics libraries are not in the container -- start it with NVIDIA_DRIVER_CAPABILITIES=all"; exit 1; }
have libnvidia-encode.so.1 || { say "no NVENC in the container (libnvidia-encode) -- NVIDIA_DRIVER_CAPABILITIES=all"; exit 1; }
have libnvidia-ngx.so.1 || say "WARNING: no libnvidia-ngx -- DLSS and frame generation will be off (NVIDIA_DRIVER_CAPABILITIES=all)"

# -- 2. WHAT THE BUILD LINKS AGAINST (ldd over the build, 2026-11-04) -----------------------------------------------
. /etc/os-release
[ "${VERSION_ID:-}" = "24.04" ] || say "WARNING: built on Ubuntu 24.04; this image is ${PRETTY_NAME:-unknown}"
if ! command -v ffmpeg >/dev/null || ! command -v zstd >/dev/null || ! ldconfig -p | grep -q libgtk-3.so.0 || ! ldconfig -p | grep -q "libEGL.so.1 "; then
    say "installing packages"
    export DEBIAN_FRONTEND=noninteractive
    $SUDO apt-get update -q
    $SUDO apt-get install -y -q --no-install-recommends ffmpeg libvulkan1 libgtk-3-0t64 libcurl4t64 libtbb12 libxcursor1 \
        libxi6 libxinerama1 libxrandr2 libxkbcommon0 libxext6 libegl1 libgomp1 python3 zstd curl jq ca-certificates
fi
# THE VULKAN ICD, HEADLESS: the toolkit mounts the driver's libraries but not always the file naming them -- and the
# GLX one (what a desktop's file names) cannot start without an X display: "Could not get 'vkCreateInstance' via
# 'vk_icdGetInstanceProcAddr'" in an ubuntu:24.04 container (2026-11-04). The EGL one does (vulkaninfo: RTX 4070,
# driver 595.99). Always written, and the game pointed at it alone (an image's own GLX file would otherwise be tried).
ICD=/etc/vulkan/icd.d/nvidia_egl_icd.json
$SUDO mkdir -p /etc/vulkan/icd.d
echo '{"file_format_version":"1.0.1","ICD":{"library_path":"libEGL_nvidia.so.0","api_version":"1.4.0"}}' | $SUDO tee "$ICD" >/dev/null
have libEGL_nvidia.so.0 || { say "no libEGL_nvidia in the container -- NVIDIA_DRIVER_CAPABILITIES=all"; exit 1; }
export VK_DRIVER_FILES=$ICD VK_ICD_FILENAMES=$ICD

# -- 3. THE PARTS: from ASSET_DIR, or the release by the GitHub API (re-runs skip what is already here and whole) -----
cd "$ROOT/parts"
if [ -n "${ASSET_DIR:-}" ]; then
    say "taking the parts from $ASSET_DIR"
    cp -u "$ASSET_DIR"/SHA256SUMS "$ASSET_DIR"/voxelbit-*.part* "$ASSET_DIR"/map-"$MAP".* .
else
    : "${GH_TOKEN:?set GH_TOKEN -- a token that can read the releases of $REPO (README.md)}"
    say "fetching release $TAG of $REPO"
    curl -fsSL -H "Authorization: Bearer $GH_TOKEN" -H "Accept: application/vnd.github+json" \
        "https://api.github.com/repos/$REPO/releases/tags/$TAG" |
        jq -r '.assets[] | "\(.id) \(.size) \(.name)"' > assets.txt
    [ -s assets.txt ] || { say "release $TAG has no assets (or the token cannot read it)"; exit 1; }
    fetch() {   # id size name
        if [ -f "$3" ] && [ "$(stat -c %s "$3")" = "$2" ]; then return 0; fi
        curl -fsSL --retry 5 --retry-delay 3 -H "Authorization: Bearer $GH_TOKEN" -H "Accept: application/octet-stream" \
            "https://api.github.com/repos/$REPO/releases/assets/$1" -o "$3.tmp" && mv "$3.tmp" "$3" && echo "  got $3"
    }
    export -f fetch; export GH_TOKEN REPO
    grep -E " (SHA256SUMS|voxelbit-.*|map-$MAP\..*)$" assets.txt | xargs -P 6 -L 1 bash -c 'fetch "$@"' _
fi
say "checking SHA256SUMS"
sha256sum -c --quiet SHA256SUMS

# -- 4. UNPACKED, ONCE PER SET OF PARTS (the checksums' own hash marks what is unpacked) ------------------------------
SUM=$(sha256sum SHA256SUMS | cut -c1-16)
if [ "$(cat "$ROOT/unpacked" 2>/dev/null)" != "$SUM" ]; then
    unpack() { say "unpacking $1 -> $2"; rm -rf "$2"; mkdir -p "$2"; cat "$1".tar.zst.part* | zstd -dc | tar -xf - -C "$2"; }
    unpack voxelbit-bin "$ROOT/bin"
    unpack voxelbit-data "$ROOT/data"
    unpack "map-$MAP" "$ROOT/maps"
    echo "$SUM" > "$ROOT/unpacked"
fi

# -- 5. THE MAP SERVER AND THE GAME -----------------------------------------------------------------------------------
export VOXELBIT_DATA=$ROOT/data VOXELBIT_HOME=$ROOT/home LOCALAPPDATA=$ROOT/home/appdata VOXELBIT_MAPS=$ROOT/maps
export V2_DECK_ALL=1 V2_TREE_SLOTS=5767168 V2_CANOPY=0 V2_CANOPY_FAR=1.334 V2_CANOPY_LOD=-2   # (run.sh's)
[ -n "$CABIN" ] && [ ! -f "$LOCALAPPDATA/voxelbit-houses-dev.txt" ] && echo "$CABIN" > "$LOCALAPPDATA/voxelbit-houses-dev.txt"
if ! curl -fs -o /dev/null "http://127.0.0.1:8765/maps/$MAP/manifest.txt"; then
    say "serving $MAP on 127.0.0.1:8765"
    nohup python3 "$ROOT/bin/mapserve.py" serve --port 8765 > "$ROOT/logs/mapserve.log" 2>&1 &
    for _ in $(seq 1 50); do curl -fs -o /dev/null "http://127.0.0.1:8765/maps/$MAP/manifest.txt" && break; sleep 0.2; done
fi
run_game() {
    cd "$ROOT/bin"
    local n=0
    while :; do
        n=$((n + 1))
        say "game run $n -> $STREAM_URL"
        set +e
        V2_REMOTE_KEY=${PLAY_KEY:-} ./v1 --headless-stream "$STREAM_URL" --fg "$FG" --map-url "http://127.0.0.1:8765/maps/$MAP/" \
            ${PLAY_KEY:+--remote-input "$INPUT_PORT"} \
            ${STREAM_FPS:+--stream-fps "$STREAM_FPS"} ${STREAM_WIDTH:+--stream-width "$STREAM_WIDTH"} \
            ${STREAM_KBPS:+--stream-kbps "$STREAM_KBPS"} ${STREAM_SECONDS:+--stream-seconds "$STREAM_SECONDS"} \
            $GAME_ARGS > "$ROOT/logs/game-$n.log" 2>&1
        local rc=$?
        set -e
        say "game run $n ended (exit $rc) -- its log: $ROOT/logs/game-$n.log"
        [ -n "${STREAM_SECONDS:-}" ] && return $rc
        sleep 5
    done
}
if [ "$PLAY" = 1 ]; then
    say "PLAY: on your PC run   python3 play.py <this box's address> --video-port <VIDEO_PORT's public port> --input-port <INPUT_PORT's public port> --key $PLAY_KEY"
    echo "$PLAY_KEY" > "$ROOT/play-key.txt"
fi
if [ "${FOREGROUND:-0}" = 1 ]; then
    run_game
else
    export -f run_game say; export ROOT STREAM_URL FG MAP GAME_ARGS STREAM_FPS STREAM_WIDTH STREAM_KBPS STREAM_SECONDS VK_DRIVER_FILES VK_ICD_FILENAMES PLAY_KEY INPUT_PORT
    nohup bash -c run_game > "$ROOT/logs/onstart-game.log" 2>&1 &
    say "the game is running in the background -- tail -f $ROOT/logs/onstart-game.log $ROOT/logs/game-*.log"
fi
