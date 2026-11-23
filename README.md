# voxelbit

A voxel world path traced in real time. No rasteriser and no textures — every frame
casts rays through a grid of 10 cm voxels on the GPU, and what you see is where the
light actually went.

**$10 from [voxelbit.net](https://voxelbit.net), once.** No subscription, and every update
after that is free. The site has one button, **Download**. It gets `voxelbit.exe`, a small
launcher that installs the game, keeps it up to date and starts it. **The first 30 minutes
are free:** a PC with no key plays the full game for half an hour of real play, and then
the buy panel opens in the game. Checkout is Stripe. The licence key comes by email,
and the game remembers it. **One key is one PC:** the first computer
to use a key keeps it. For a new PC, email voxelbitmail@gmail.com or ask on the Discord.
A refund revokes the key.

The world is real places, measured at true scale and streamed around you as you move:

- **North Cascades**, a 50 × 50 km block of the Washington Cascades centred on Diablo Lake.
  The game starts here.
- **Great Smoky Mountains**, 50 × 50 km along the main ridge, from Newfound Gap to
  Clingmans Dome.
- **Rocky Mountain National Park**, 50 × 50 km around Bear Lake.

The compass in the ESC menu moves you between them. The ground is lidar at 1 m. Every
tree, boulder and shrub stands where the survey found it, with its species read from
LANDFIRE's vegetation map. Lakes, rivers, roads, bridges and tunnels come from the
surveys and OpenStreetMap, and the snow sits on the peaks where the data puts it.

Everything in it can be taken apart. Your bare hand and every tool take a chunk out of
whatever they hit — trunk, boulder, shrub or ground. Trees fall where you cut them; a rock
cut through comes loose; both break into pieces once they land. All of it runs on one
physics rule: anything cut free from the world becomes a body, it collides with
everything else, it settles where it lands, and nothing floats.

## Requirements

**An NVIDIA RTX 50-series card.** Ray tracing, DLSS Ray Reconstruction, Multi Frame
Generation and the neural radiance cache all go through the NVIDIA stack. This is not a
portable renderer and was never meant to be one. You also need Windows 10 or 11, 16 GB of
RAM and about 20 GB of disk. Most of that is the three places' streamed ground. An
internet connection is needed for the first launch (the download and the key check).
After that the game plays offline for 30 days between checks.

The game installs to `%LOCALAPPDATA%\voxelbit`, with a Start menu entry. Screenshots
land in that folder.

**Windows will call it an unrecognized app the first time.** The launcher is unsigned,
so SmartScreen shows its click-through warning — *More info* then *Run anyway*. Only a
code signing certificate removes it.

## What is in it

- **Path traced**, up to six bounces per pixel per frame, with **ReSTIR GI** resampling the
  indirect light and a **SHaRC** hash radiance cache ending paths early.
- **RTXGI** probes and the **neural radiance cache** for the diffuse fill. **DLSS Ray
  Reconstruction** denoises and upscales the result. Frame Generation and Reflex run on
  top.
- **Volumetric cumulus clouds** of many sizes, drifting on the wind through the day, and
  world-anchored fog that is the same medium from every direction.
- **WaveWorks water** on the lakes, with surveyed lake beds under it.
- **A sun and a moon.** The moon has real phases and a photographed face. Moonlight is
  ray traced by the same shadow rays the sun uses.
- **PhysX 5** for everything that comes loose, with CUDA interop and RTX Mega Geometry
  clusters.
- **Wildlife** with its own calls: deer, moose, black bears, wolves, foxes, beavers,
  raccoons, rabbits, turkeys, owls, eagles, songbirds, fish, frogs, and bees that defend
  their hives. Horses can be ridden.
- **Vehicles.** Type `/car`, `/plane`, `/jet` or `/boat` in the **T** box to spawn one.
- **Multiplayer** over a relay: `/join` and `/leave` in the same box.

## Playing it

WASD to walk, mouse to look, left click to swing what you are holding (or punch, with
an empty hand), scroll to change tools. **Shift** sprints, **Space** jumps, **Caps Lock**
crouches. **E** opens the crafting grid: wood and stone you collect become tools, and
your first stone tool unlocks the Stone Age. **F5** cycles first person, behind and in
front. **G** respawns, **Q** drops, **T** opens the chat and command box, **ESC** opens
the menu. Right click a horse to ride it. Shift gallops, Caps Lock gets off. Sprint,
jump, crouch and craft can be rebound from the key list in the menu.

You start with nothing. There are no hearts or hunger icons: damage and hunger show as
pixels creeping in from the edge of the screen, red for health and gold for hunger. Eat
to fill up.

The developer's build adds the tools the shipped game leaves out: **F** to fly, the
full console on **T**, **C** for cinema mode, **F1** for every key, and **Enter** or
**F9** to record. Recording drives OBS over its WebSocket server, and the game starts OBS
itself if it is closed. `V2_RECORDER=builtin` brings back the old in-game recorder. In
the console, **/locate** takes you to anything in the world: a species, a summit, a lake
by its real name.

## Building it

```
engine\build.bat             # build the engine  (Visual Studio, "Desktop development with C++")
.bat files\earth.bat         # play the three places on the developer's build
.bat files\asset.bat         # the asset editor: the game's life, in first person
.bat files\fps.bat           # the FPS blockout map  (--tdm for 3v3 team deathmatch)
```

The launchers live in [`.bat files/`](.bat%20files/), pass their arguments through to the
game, and log to `engine\build\`. `earth.bat` boots the North Cascades block at 80 km,
the next size up from the 50 km that ships.

The engine lives in [`engine/`](engine/). It needs the NVIDIA SDKs it links.
`engine/CMakeLists.txt` says which, and each one degrades to "unavailable" at startup
instead of failing the build, so a checkout with none of them still compiles and runs.

### Publishing an update

```
python tools\publish_update.py          # stage the game, cut it into pieces, sign a manifest
python tools\vps_update_upload.py VER   # upload that release
```

`publish_update.py` stages the game through `tools/package.py`. Its `PLACES` list is
what ships, and its `MAP` is the place the game boots on. The staged tree is cut into
content-addressed 16 MB pieces and listed in a manifest signed with the release key.
The launcher ([`updater/`](updater/)) fetches the manifest, checks the signature,
downloads only the pieces it is missing, and swaps them in behind the loading screen.
Code updates stay small, and a re-baked place re-uploads only its ground.

Two rules keep the shipped game from coming up empty. The places in `package.py` have
to be the places `earth.bat` launches. Every `asset("source/...")` the engine reads needs
a line in `package.py`'s content list, or it is missing from the installed game.

Every asset path in the engine goes through `asset()` in
[`engine/src/core/assetroot.h`](engine/src/core/assetroot.h), which joins a
repository-relative path onto a root. A path that works in the source tree works in the
shipped game with no translation in between.

The old Inno Setup installer (`python tools\package.py --installer`, `tools/voxelbit.iss`)
and the self-extracting launcher before it (`launcher/`) still build, but neither ships.
The self-extractor was retired because Defender's ML classifier scored it as
`Trojan:Win32/Sabsik.FL.A!ml` and silently deleted it on download.

## Where things are

```
engine/        the engine: C++ and Slang, on NVIDIA Falcor
game/          the art -- .vox models, sound, the pixel font
source/        the authoring tree the art is built from, and the places' bakes
tools/         the voxelisers, the place bakers, packaging and publishing
updater/       the launcher players download: install, update, start
.bat files/    the launchers
website/       voxelbit.net
notices/       the third-party licences that ship with the game
launcher/      the old self-extracting launcher -- superseded
```

## History

voxelbit began as a WebGPU renderer in a browser tab: one `index.html` holding a voxel
ray tracer written in JavaScript and WGSL. That engine was retired in September 2026,
once the native one had overtaken it on every axis that mattered. It is in the git
history for anyone who wants a look.

Between the two there were five others, on OptiX, on Falcor with inline ray tracing, on
Bevy Solari and on a Rust spectral renderer. They sat side by side for comparison for a
while and were deleted once this one had won. The engine in `engine/` was called `v7`
while they existed, then `v2`, and took `v1` when the browser game was retired and it
became the only one.

The first world was Lake Tahoe, a 40 km and then 80 km block of the Sierra Nevada. It
shipped until November 2026, when the three places above replaced it.

## Community

There is a Discord: **https://discord.gg/AtW5fWZtSG**.

## Licence

Proprietary and closed source. The source code is private; the game is released only as
the compiled game, sold from voxelbit.net. Buying a key lets you install and play it on
one PC, and record, stream and share videos of yourself playing it. You may not copy,
redistribute, modify, decompile or rip anything out of it without permission. Outside
contributions are not accepted; bug reports are welcome on the Discord. See
[LICENSE](LICENSE) for the exact terms, and [`notices/`](notices/) for the third-party
components that carry their own.
