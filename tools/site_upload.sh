#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# site_upload.sh -- C:/voxelbit/website files -> voxelbit.net (forestracks public_html), by FTPS.
#
# (user 2026-11-03: "can you upload these changes automaticaaly to the website server?")
#
#   bash tools/site_upload.sh index.html social/index.html social/api.php
#
# Paths are relative to website/ and land at the same path under public_html. Assets go first and every .html/.php
# LAST (a page must never point at an asset that is not there yet -- Cloudflare caches the 404 for 4 h). A file over
# 50 MB goes up as <name>.part and is renamed when whole (a half-uploaded exe was cached once, 2026-09-24).
#
# THE LOGIN: C:/voxelbit/config/website-ftp.txt (gitignored), three lines -- host, user, password -- and an optional fourth:
# the folder public_html is in, from the login's own root. An FTP account rooted at public_html needs none; the main
# hosting login (root /home/voxelbit) needs "domains/voxelbit.net/public_html". Never FileZilla's saved logins.
# ---------------------------------------------------------------------------
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SITE="$ROOT/website"
LOGIN="$ROOT/config/website-ftp.txt"   # (in config/ since 2026-11-11 -- the main folder's loose .txt files moved; config/ is gitignored)
[ -f "$LOGIN" ] || LOGIN="$ROOT/website-ftp.txt"
[ -f "$LOGIN" ] || { echo "no $LOGIN -- host, user, password on three lines"; exit 2; }
HOST="$(sed -n 1p "$LOGIN" | tr -d '\r')"
USER_="$(sed -n 2p "$LOGIN" | tr -d '\r')"
PASS="$(sed -n 3p "$LOGIN" | tr -d '\r')"
BASE="$(sed -n 4p "$LOGIN" | tr -d '\r' | sed 's|^/*||; s|/*$||')"
[ -n "$BASE" ] && BASE="$BASE/"
[ -n "$HOST" ] && [ -n "$USER_" ] && [ -n "$PASS" ] || { echo "$LOGIN needs host, user, password"; exit 2; }
[[ "$PASS" == PUT-YOUR-* ]] && { echo "$LOGIN: line 3 is still the placeholder -- the DirectAdmin password goes there"; exit 2; }
[ $# -gt 0 ] || { echo "usage: site_upload.sh <path under website/>..."; exit 2; }

# THE CERTIFICATE'S NAME: the hosting server (216.21.4.34) presents web.forestracks.com's certificate, but that name
# resolves to Cloudflare -- so curl is sent to the IP while checking the certificate as web.forestracks.com (verified
# TLS, no -k). A host line that is a name is used as it is.
FTPNAME="$HOST"
CONNECT=()
if [[ "$HOST" =~ ^[0-9.]+$ ]]; then
  FTPNAME="web.forestracks.com"
  CONNECT=(--connect-to "$FTPNAME:21:$HOST:21")
fi

# the login goes to curl on stdin, never on its command line (where any process can read it)
cfg() { printf 'user = "%s:%s"\n' "$USER_" "$PASS"; }

# assets first, pages last
assets=(); pages=()
for f in "$@"; do
  [ -f "$SITE/$f" ] || { echo "missing: website/$f"; exit 2; }
  case "$f" in *.html|*.php) pages+=("$f") ;; *) assets+=("$f") ;; esac
done

up() {
  local f="$1" size
  size=$(stat -c %s "$SITE/$f")
  if [ "$size" -gt 52428800 ]; then
    # THE BIG ONES (2026-11-05, bg17.webm 111 MB): the server drops the idle CONTROL connection while a long upload
    # runs, so curl ends in "(56) response reading failed" with every byte there and the rename never sent. So:
    # send, then ask the .part's size on a fresh connection, and rename only when it is whole.
    cfg | curl -sS -K - "${CONNECT[@]}" --ssl-reqd --ftp-create-dirs -T "$SITE/$f" "ftp://$FTPNAME/$BASE$f.part" || true
    local got
    got=$(cfg | curl -sS -K - "${CONNECT[@]}" --ssl-reqd -I "ftp://$FTPNAME/$BASE$f.part" 2>/dev/null |
          tr -d '\r' | awk -F': ' 'tolower($1)=="content-length"{print $2}')
    if [ "$got" != "$size" ]; then echo "FAILED: $f.part is ${got:-missing} of $size bytes -- run again"; exit 1; fi
    cfg | curl -sS -K - "${CONNECT[@]}" --ssl-reqd -o /dev/null -l "ftp://$FTPNAME/${BASE}" \
      -Q "RNFR $BASE$f.part" -Q "RNTO $BASE$f" || { echo "FAILED: rename of $f.part"; exit 1; }
  else
    cfg | curl -sS -K - "${CONNECT[@]}" --ssl-reqd --ftp-create-dirs -T "$SITE/$f" "ftp://$FTPNAME/$BASE$f"
  fi
  echo "up: $f ($size bytes)"
}

for f in ${assets[@]+"${assets[@]}"}; do up "$f"; done
for f in ${pages[@]+"${pages[@]}"}; do up "$f"; done

# the pages, checked at the origin (a fresh query string: past Cloudflare, nothing cached)
for f in ${pages[@]+"${pages[@]}"}; do
  url="https://voxelbit.net/$f"
  [ "$f" = index.html ] && url="https://voxelbit.net/"
  got=$(curl -sS "$url?nocache=$RANDOM$RANDOM" | wc -c)
  echo "live: $url ($got bytes; local $(stat -c %s "$SITE/$f"))"
done
