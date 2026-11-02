# voxelbit

A voxel world path traced in real time. No rasteriser and no textures — every frame
casts rays through a grid of 10 cm voxels on the GPU, and what you see is where the
light actually went.

**$10 from [voxelbit.net](https://voxelbit.net).** Checkout is Stripe; a licence key
comes back on the thanks page and by email, with the download. The download is one file,
`voxelbit.exe` — an installer that asks where to put the game, puts it there, and adds a
Start menu entry and an uninstaller. No admin rights, and nothing to install first. The
game asks for the key once, on its first launch, and remembers it. **One key is one PC:**
the first computer to use a key keeps it; for a new PC, email voxelbitmail@gmail.com or
ask on the Discord. A refund
revokes the key.

The world is a real place, measured: **Lake Tahoe**, a 40 × 40 km block of the Sierra
Nevada streamed around you at true scale. The ground is lidar at 1 m. Every tree, boulder
and shrub stands where the survey found it — 11.7 million lidar crowns, 7.3 million
boulders and 6.4 million shrubs — with the species read from LANDFIRE's vegetation map,
and mushrooms and beehives grown on the trees they belong to. The lake and the peaks' snow
are where the data puts them.

Everything in it can be taken apart. Your bare hand and every tool take a chunk out of
whatever they hit — trunk, boulder, shrub or ground. Trees fall where you cut them; a rock
cut through comes loose; both break into pieces once they land. All of it runs on one
physics rule: anything cut free from the world becomes a body, it settles where it lands,
and nothing floats.

## Requirements

**An NVIDIA RTX card.** Ray tracing, DLSS Ray Reconstruction, Frame Generation and the
neural radiance cache all go through the NVIDIA stack, so this is not a portable
renderer and was never meant to be one. An RTX 4070 is the lowest that has been
measured. Windows 10 or 11, 16 GB of RAM, and about 20 GB of disk once installed —
the download is about 2 GB, and most of what it unpacks is the streamed Lake Tahoe block.
An internet connection is needed for the first launch (the key check); after that the
game plays offline for 30 days between checks.

The game sets itself up for the card it finds: an RTX 40-series runs DLSS Ultra
Performance with 2× Frame Generation, a 50-series Performance with 4×.

It installs to `%LOCALAPPDATA%\voxelbit` by default. Screenshots and recordings land in
that folder, and there is an uninstaller in the Start menu and in Add/Remove Programs.

**Windows will call it an unrecognized app the first time.** The installer is unsigned,
so SmartScreen shows its click-through warning — *More info* then *Run anyway*. A code
signing certificate is the only thing that removes it.

## What is in it

- **Path traced**, up to six bounces per pixel per frame, with **ReSTIR GI** resampling the
  indirect light and a **SHaRC** hash radiance cache terminating paths early.
- **RTXGI DDGI** probes for the diffuse fill, and **DLSS Ray Reconstruction** denoising
  and upscaling the result. Frame Generation and Reflex on top.
- **World-anchored volumetric fog** — a snapped two-cascade clipmap that stores what
  each parcel of air can *see* rather than how it looks, so the medium is the same
  medium from every direction.
- **Volumetric clouds**, a periodic density cache marched per pixel, with the wind
  riding the day cycle.
- **A sun and a moon.** The moon hangs at the anti-solar point with real phases, a
  photographed face, and moonlight ray traced by the same shadow rays the sun uses.
- **PhysX 5** for everything that comes loose, CUDA interop, and RTX Mega Geometry
  clusters.
- **Real terrain, streamed.** Lidar and USGS 3DEP elevation baked into a clipmap that
  streams from disk as you move, with the trees, boulders and shrubs placed where the
  survey measured them. `--clip-dem FILE` loads another baked block.
- **Wildlife** — deer, black bears, wolves, a red fox, rabbits, horses you can ride, owls,
  songbirds, fish, frogs and bees that defend their hives — and a soundscape to go with it.

## Playing it

WASD to walk, mouse to look, left click to swing what you are holding (or punch, with
an empty hand), scroll to change tools. **Shift** sprints, **Space** jumps, **Caps Lock**
crouches. **E** opens the crafting grid — wood and stone you have collected become
tools, and your first stone tool unlocks the Stone Age. **F5** cycles first person,
behind and in front. **Y** for the DLSS and frame generation settings, **G** to respawn,
**R** to reload, **Q** to drop, **ESC** for the menu. Right click a horse to ride it —
Shift gallops, Caps Lock gets off. Sprint, jump, crouch and craft can be rebound from the
key list in the menu.

The developer's build (`run.bat`, `developer.bat`) adds the tools the players' build
leaves out: **F** to fly, **T** for the console, **C** for cinema mode, **O** for the
arcade level, **I** for the asset editor, **Enter** to record, **F1** for every key. In
the console, **/locate** takes you to anything in the world — a species, a summit, a lake
by its real name.

There are no hearts or hunger icons: damage and hunger show as pixels creeping in from
the edge of the screen — red for health, gold for hunger. Eat to fill up.

The settings menu is four cards: **controls** (sensitivity and the key list), **visuals**
(fullscreen, the compass, the crosshair, the reconstruction mode), **general**, and
**sound** (master, ambient and effects). Fullscreen covers whichever monitor the window
is on; the game starts windowed every time, whatever you left it as.

## Building it

```
engine\build.bat        # build the engine  (Visual Studio, "Desktop development with C++")
run.bat              # build engine\build if anything changed, then play Lake Tahoe
developer.bat        # the same world on the live build (engine\build-live), with blink's live code reload
player.bat           # the players' version: the developer's keys (flight, console, panels) left out
```

All three pass their arguments through to the game, and `--clip-dem FILE` swaps in
another streamed block. `run.bat` logs to `engine\build\run.log`.

The engine lives in [`engine/`](engine/). It needs the NVIDIA SDKs it links — `engine/CMakeLists.txt`
says which, and every one of them degrades to "unavailable" at startup rather than
failing to build, so a checkout with none of them still compiles and runs.

### Building the shipped installer

```
python tools\package.py --installer   # stages the game and writes voxelbit.exe
python tools\package.py --check       # is the shipped exe older than the engine?
```

`package.py` lays the engine and the content out under `dist/stage`, then hands that tree
to [Inno Setup](https://jrsoftware.org/isinfo.php) — `tools/voxelbit.iss` — which
compresses it with LZMA2 and writes `voxelbit.exe` into [`website/`](website/), which is
where the download link points. The installer is about 2.1 GB now, most of it the
Tahoe block's streamed files — far over the 512 MiB Cloudflare's free plan will cache,
so downloads come uncached from the origin and are slower than they should be. `dist/`
is swept afterwards; `--stage-only` keeps it.

Whatever world `run.bat` launches has to be what `tools/voxelbit.iss` launches and what
`package.py` ships, or a buyer starts over empty sky; and every `asset("source/...")`
the engine reads needs a line in `package.py`'s content list, or it is missing from the
installed game.

Inno Setup 6 has to be installed — `package.py` finds `ISCC.exe` in the usual places
and on `PATH`, and says so if it cannot.

**It is an Inno installer because the old one was being deleted as malware.** The
original `voxelbit.exe` was a launcher stub with the whole game appended after its PE
image and unpacked at runtime, which is structurally what a dropper does — Defender's
ML classifier scored it `Trojan:Win32/Sabsik.FL.A!ml` and *silently deleted it on
download*. The game's own binaries were never the problem: the same files in a plain zip
pass a clean scan. It was the hand-rolled self-extractor around them. A recognised
package format gives a classifier far less to object to.

That is not a substitute for code signing — the installer is unsigned, so SmartScreen
still shows "unrecognized app" on first run. A click-through warning instead of a silent
deletion.

The self-extracting path still builds (`launcher\build.bat`, then `package.py` with no
flag, or `--zip` for a plain archive) and is kept for comparison. It is not what ships.

The layout under `dist/stage/data` is the same shape as this repository on purpose:
every asset path in the engine goes through `asset()` in
[`engine/src/core/assetroot.h`](engine/src/core/assetroot.h), which joins a repository-relative
path onto a root, so a path that works in the source tree works in the shipped game with
no translation in between. That header is also the reason the game can run anywhere at
all — until September 2026 forty-four asset paths began `C:/voxelbit/`.

## Where things are

```
engine/        the engine: C++ and Slang, on NVIDIA Falcor
game/          the art -- .vox models, sound, the pixel font
source/        the authoring tree the art is built from
tools/         the voxelisers and bakers that produced it
launcher/      the old self-extracting launcher -- superseded, see above
website/       the download page, and the shipped installer it serves --
               built into it by tools/package.py --installer
```

## History

voxelbit began as a WebGPU renderer in a browser tab — one `index.html` holding a voxel
ray tracer written in JavaScript and WGSL. That engine was retired in September 2026
once the native one had overtaken it on every axis that mattered; it is in the git
history for anyone who wants a look.

Between the two there were five others — attempts on OptiX, on Falcor with inline ray
tracing, on Bevy Solari and on a Rust spectral renderer — which sat side by side for
comparison for a while and were deleted once this one had won. The engine in `engine/` was
called `v7` while they existed, then `v2`, and took `v1` when the browser game was
retired and it became the only one.

## Community

There is a Discord: **https://discord.gg/AtW5fWZtSG**.

## Licence

Proprietary and closed source. The source code is private; the game is released only as
the compiled `voxelbit.exe`, sold from voxelbit.net. Buying a key lets you install and
play it on one PC, and record, stream and share videos of yourself playing it. You may
not copy, redistribute, modify, decompile or rip anything out of it without permission.
Outside contributions are not accepted; bug reports are welcome on the Discord. People
invited to work on voxelbit contribute under [CONTRIBUTOR_AGREEMENT.md](CONTRIBUTOR_AGREEMENT.md):
voxelbit owns all contributed work and credits it appropriately. See
[LICENSE](LICENSE) for the exact terms, including the third-party components that carry
their own.
