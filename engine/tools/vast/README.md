# voxelbit on vast.ai

A rented GPU runs the game **headless** (there is no display there) and streams it: every frame, DLSS frame
generation's included, goes into NVENC and out to an RTSP / SRT / RTMP / UDP address or a file. See
`--headless-stream` (`engine/src/platform/app.h`, `Options::headlessStream`) and `platform/streamer.h`
(`Config::feed`). Written 2026-11-04 on the `linux` branch.

## What runs where

| step | where | what |
|---|---|---|
| build | this PC | `engine/build.sh` (Linux build, Falcor fork, DLSS, PhysX ...) |
| publish the map | this PC | `python3 engine/tools/mapserve.py publish tahoe80CC --from <dem>/tahoe80CC` with `VOXELBIT_MAPS=~/voxelbit-maps`. Tahoe 80 km published is **11 GB** (its `.vbtile` ground plus trees, shrubs, boulders, outcrops); the 25.6 GB `.vbdem` and 12.8 GB `.vbcov` it was baked from stay home |
| package | this PC | `VOXELBIT_DATA=<data root> engine/tools/vast/package.sh [map]` -> `dist/vast/`: `voxelbit-bin` (the build + `mapserve.py`), `voxelbit-data` (`game/`, `engine/assets` without `dem/` and `llm/`, `source/wip`), `map-<map>`, each a zstd'd tar in <2 GiB parts, and `SHA256SUMS` |
| upload | this PC | `nohup engine/tools/vast/upload.sh > upload.log 2>&1 &` -> GitHub release `vast-tahoe80CC` on the private repo. Resumable (a part already there at its size is skipped). **Hours** on a home line. |
| run | the vast box | `onstart.sh`: checks the GPU, installs packages, downloads + verifies the parts, unpacks, serves the map on 127.0.0.1:8765, runs the game headless into `STREAM_URL` (started again if it exits) |

A new build only needs `package.sh` + `upload.sh` again: the map's parts are unchanged, so only `voxelbit-bin`/`-data`
and `SHA256SUMS` go up.

## Launching a box

1. **A token for the box** (the repo is private): GitHub -> Settings -> Developer settings -> Fine-grained tokens ->
   *Only select repositories*: `TheAvroid/voxelbit`, permission *Contents: Read-only*. Give it a short expiry. It can
   read the repo and nothing else; revoke it when you are done.
2. **The instance** (vast.ai console or `vastai create instance`):
   - **Image:** `ubuntu:24.04` (the build is Ubuntu 24.04's; `onstart.sh` installs the rest).
   - **GPU:** an RTX 50 series for 3-6x frame generation (an RTX 40 does 2x). 16 GB of VRAM or more is comfortable
     for Tahoe; 12 GB runs in the low-VRAM load.
   - **Disk:** 40 GB (11 GB of map parts + 11 GB unpacked + the build).
   - **Docker options / environment** -- the important one is the first:
     ```
     -e NVIDIA_DRIVER_CAPABILITIES=all
     -e GH_TOKEN=<the token>
     -e STREAM_URL=<where the video goes>
     ```
     vast's default is `compute,utility`: no Vulkan, no NVENC, no NGX -- `onstart.sh` stops and says so.
   - **On-start script:**
     ```
     curl -fsSL -H "Authorization: Bearer $GH_TOKEN" -H "Accept: application/octet-stream" \
       "$(curl -fsSL -H "Authorization: Bearer $GH_TOKEN" https://api.github.com/repos/TheAvroid/voxelbit/releases/tags/vast-tahoe80CC \
          | python3 -c 'import json,sys; print(next(a["url"] for a in json.load(sys.stdin)["assets"] if a["name"]=="onstart.sh"))')" \
       -o /root/onstart.sh && bash /root/onstart.sh
     ```
     (the release carries the `onstart.sh` of the build it was packaged from)
3. **Watch it:** `ssh` in, `tail -f /workspace/voxelbit/logs/game-*.log`. Every 5 s the game prints
   `feed: N s, frames in, out (rate a second; the video's rate is R)` -- a rate under R means the card cannot keep the
   stream's pace (lower `STREAM_FPS`/`STREAM_WIDTH`, or `FG`).

## Playing it from your PC (`PLAY=1`)

The box plays like the local game: your keyboard and mouse go to it, its picture and sound come back.

1. Launch the box as above with **`-e PLAY=1`** (and `-e PLAY_KEY=<anything long>`, or one is made and written to
   `/workspace/voxelbit/play-key.txt` and the log). Expose two ports in the docker options:
   **`-p 9000:9000/udp -p 9001:9001`** -- the picture (SRT) and the input (TCP). No `STREAM_URL` needed.
2. In the vast console, *IP & port info* shows the box's address and the public port each of those maps to.
3. On your PC (Linux; ffmpeg on the PATH; Python 3):
   ```
   python3 engine/tools/vast/play.py <box address> --video-port <public of 9000> --input-port <public of 9001> --key <PLAY_KEY>
   ```
   (the release carries `play.py` too). The first run sets up `~/.voxelbit-play` (glfw, PyOpenGL). A window opens with
   the game; click into it and the mouse is the game's, exactly as locally; **Esc** in the game frees it, **F12** frees it
   here whatever the game says. The sound plays through PulseAudio/PipeWire.

How it is built: `--remote-input <port>` (`platform/remoteinput.h`: the wire, one player at a time, keyed) feeds the
events through Falcor's own door (`Window::ICallbacks`, so `InputState` -- which movement reads -- sees them too); mouse
look takes the relative motion; the encoder runs NVENC's ultra-low-latency tuning; when the player goes, every held key
is let go and the picture listens again at once. Measured here (game headless in an ubuntu:24.04 container, client
on the same PC): W held 2 s walked ~10 m, a 600 px turn turned 52 degrees, 118 of 120 frames a second arrived, the first
3.4 s after connecting (most of it the wait for a keyframe), and again 3.4 s for each player after.

Not measured yet: the delay from a key to the picture over the internet -- SRT's resend window is 60 ms
(`--latency` on play.py, `latency=` in the box's URL); the rest is the line's own round trip plus ~2 frames.

## Where the video goes (`STREAM_URL`)

- `rtsp://user:pass@update.voxelbit.net:30000/live/voxelbit` -- the site's MediaMTX (the stream key's two halves,
  `obs:<hex>` = user `obs`, pass `<hex>`), so voxelbit.net/social shows it
- `srt://host:port` or `udp://host:port?pkt_size=1316` -- MPEG-TS to anything that listens (UDP drops frames on loss)
- `rtmp://...` -- FLV to an RTMP ingest (Twitch, YouTube)
- `/workspace/voxelbit/out.mkv` -- a file (with `STREAM_SECONDS` for a fixed length), copied off afterwards

## The knobs (environment for `onstart.sh`)

| variable | default | |
|---|---|---|
| `FG` | `4x` | frame generation; the game lowers it to what the card can (RTX 40: 2x) |
| `STREAM_FPS` | 60 x the multiplier | frames of video a second (the engine renders 1/multiplier of them) |
| `STREAM_WIDTH` | 1920 | the video's width; the game renders at it too |
| `STREAM_KBPS` | 12000 per 60 fps | |
| `STREAM_SECONDS` | (forever) | one run of this long, then stop |
| `GAME_ARGS` | `--build-mode --no-dome --granite --forest-spawn` | run.sh's world |
| `CABIN` | the Tahoe fire lookout | the spawn (a houses-file line); empty for the map's own home |
| `TAG`, `MAP`, `REPO`, `ROOT` | `vast-tahoe80CC`, `tahoe80CC`, `TheAvroid/voxelbit`, `/workspace/voxelbit` | |
| `ASSET_DIR` | | take the parts from a folder instead of GitHub |

## Not yet

- **Sound** is on in `PLAY` mode (a box has no audio device: miniaudio's null backend mixes on its own clock, checked in a
  container -- the stream carries AAC 48 kHz); off otherwise unless `V2_FEED_SOUND=1`.
- **play.py on Windows**: the picture and the input work in principle (glfw, PyOpenGL, ffmpeg); the sound output is
  PulseAudio's, so a Windows client is silent. Untested there.
- **Verified** on this PC: headless with no display, Tahoe from the published map at the cabin (2400 frames, rendered
  60/s shown 120/s on an RTX 4070), file and UDP outputs, and `onstart.sh` end to end in an `ubuntu:24.04` container
  with the NVIDIA runtime. **Not** on a real vast.ai box yet, and 3x+ frame generation not on an RTX 50.
