#!/bin/sh
# voxelbit live -- install MediaMTX on the relay VPS (user 2026-11-02: "OBS sends straight to your relay server, which
# passes it to a player on the site"). Run as root on the VPS, from a folder holding this script, mediamtx.yml,
# mediamtx.service and Caddyfile:
#
#     sh setup.sh <udp port>        (the port the WebRTC media uses -- one the ForestRacks filter passes, see README)
#
# Safe to run again: it keeps the stream key it made the first time (/etc/mediamtx/stream.key).
set -eu
PORT="${1:?usage: sh setup.sh <udp port>}"
VER=v1.21.3
SHA=0a2ea7eba96023631efa1bea7804823a9145b043b6646a8a05798d4ac24ed635
HERE="$(cd "$(dirname "$0")" && pwd)"

# -- the program, checked against the release's own checksum --
if [ ! -x /opt/mediamtx/mediamtx ] || ! /opt/mediamtx/mediamtx --version 2>/dev/null | grep -q "$VER"; then
    T=$(mktemp -d)
    curl -fsSL -o "$T/m.tar.gz" "https://github.com/bluenviron/mediamtx/releases/download/$VER/mediamtx_${VER}_linux_amd64.tar.gz"
    echo "$SHA  $T/m.tar.gz" | sha256sum -c -
    mkdir -p /opt/mediamtx
    tar -xzf "$T/m.tar.gz" -C "$T" mediamtx
    install -m 755 -o root -g root "$T/mediamtx" /opt/mediamtx/mediamtx
    rm -rf "$T"
fi

# -- its own user, its config (the stream key made once, kept) --
id mediamtx >/dev/null 2>&1 || useradd --system --no-create-home --shell /usr/sbin/nologin mediamtx
mkdir -p /etc/mediamtx
[ -s /etc/mediamtx/stream.key ] || (umask 077; openssl rand -hex 16 > /etc/mediamtx/stream.key)
KEY=$(cat /etc/mediamtx/stream.key)
IP=$(ip -4 route get 1.1.1.1 | awk '{for (i = 1; i < NF; i++) if ($i == "src") print $(i + 1)}')   # (this box's public IPv4)
sed -e "s/__STREAM_KEY__/$KEY/" -e "s/__UDP_PORT__/$PORT/g" -e "s/__PUBLIC_IP__/$IP/" "$HERE/mediamtx.yml" > /etc/mediamtx/mediamtx.yml
chown root:mediamtx /etc/mediamtx/mediamtx.yml /etc/mediamtx/stream.key
chmod 640 /etc/mediamtx/mediamtx.yml
chmod 600 /etc/mediamtx/stream.key
install -m 644 "$HERE/mediamtx.service" /etc/systemd/system/mediamtx.service
systemctl daemon-reload
systemctl enable --now mediamtx
systemctl restart mediamtx

# -- the media port --
ufw allow "$PORT/udp" comment 'voxelbit live (WebRTC)' >/dev/null
ufw allow "$PORT/tcp" comment 'voxelbit live (WebRTC over TCP)' >/dev/null
ufw allow 30000/tcp comment 'voxelbit live (the game publishing, RTSP over TCP)' >/dev/null

# -- Caddy: /live/* and /live-status beside the update files (the old file kept) --
caddy validate --config "$HERE/Caddyfile" --adapter caddyfile   # (checked BEFORE it replaces the running one)
[ -f /etc/caddy/Caddyfile.before-live ] || cp /etc/caddy/Caddyfile /etc/caddy/Caddyfile.before-live
cp "$HERE/Caddyfile" /etc/caddy/Caddyfile
systemctl reload caddy

sleep 2
systemctl is-active mediamtx
curl -fsS https://update.voxelbit.net/live-status; echo
echo
echo "the game: /stream key obs:$KEY   (it publishes to rtsp://update.voxelbit.net:30000/live/voxelbit)"
echo "OBS:  Service WHIP"
echo "      Server        https://update.voxelbit.net/live/voxelbit/whip"
echo "      Bearer Token  obs:$KEY"
