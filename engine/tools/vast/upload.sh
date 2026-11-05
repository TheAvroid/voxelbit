#!/usr/bin/env bash
# upload.sh -- package.sh's output to a GitHub release on the (private) repo, RESUMABLE: an asset already there at the
# same size is skipped, so a run cut short (the home line, a reboot) picks up where it stopped. Tahoe's ~10 GB of
# parts takes hours on a home upload -- run it in the background:
#   nohup engine/tools/vast/upload.sh > upload.log 2>&1 &
# TAG (default vast-tahoe80CC), REPO (default TheAvroid/voxelbit), OUT (default <repo>/dist/vast). Needs `gh auth login`.
set -euo pipefail
ENGINE=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${OUT:-$(cd "$ENGINE/.." && pwd)/dist/vast}
REPO=${REPO:-TheAvroid/voxelbit}
TAG=${TAG:-vast-tahoe80CC}
[ -f "$OUT/SHA256SUMS" ] || { echo "upload: nothing packaged in $OUT -- run package.sh"; exit 1; }

if ! gh release view "$TAG" -R "$REPO" >/dev/null 2>&1; then
    gh release create "$TAG" -R "$REPO" --prerelease --title "voxelbit for vast.ai ($TAG)" \
        --notes "The Linux build, its data and a published map, for a headless vast.ai box -- see engine/tools/vast/README.md on the linux branch. Assets are zstd'd tars cut into parts; SHA256SUMS checks them."
fi
upload_one() {
    local f=$1 name size have
    name=$(basename "$f")
    size=$(stat -c %s "$f")
    have=$(gh release view "$TAG" -R "$REPO" --json assets -q ".assets[] | select(.name == \"$name\") | .size")
    if [ "$have" = "$size" ]; then echo "upload: $name already there"; return 0; fi
    echo "upload: $name ($((size / 1048576)) MB) $(date +%T)"
    local t0=$SECONDS
    gh release upload "$TAG" "$f" -R "$REPO" --clobber
    local dt=$((SECONDS - t0))
    [ "$dt" -gt 0 ] && echo "upload:   done in ${dt} s ($((size * 8 / dt / 1000000)) Mbps)"
}
# the small and the changing first (the build, its data, the checksums), the map's big parts last
for f in "$OUT"/SHA256SUMS "$OUT"/onstart.sh "$OUT"/play.py "$OUT"/voxelbit-bin.* "$OUT"/voxelbit-data.* "$OUT"/map-*; do
    [ -f "$f" ] && upload_one "$f"
done
echo "upload: all of $OUT is on $REPO release $TAG"
