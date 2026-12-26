# v1 -- working here alongside another Claude tab

**More than one Claude session works this tree at once.** That is normal here
and it is the single most common cause of a failure that looks like a code bug
and is not. Read this before you build or run anything.

## Your session id

Your scratchpad path is

    C:\Users\mrwbh\AppData\Local\Temp\claude\c--Users-mrwbh-pbrt-v4\<uuid>\scratchpad

That `<uuid>` is your identity for everything below. Pass it as `-Session`.

## Build and run through the helper, not directly

```powershell
$S = '<your-uuid>'
$T = 'C:\voxelbit\engine\tools\claude-session.ps1'

& $T status -Session $S                    # who holds what, before you touch anything
& $T build  -Session $S                    # takes the build lock, then build.bat
& $T build  -Session $S -Wait              # ...and queue instead of giving up
& $T run    -Session $S -Args '--shot C:\...\out.png --shot-frame 2'
```

`build` takes a lock so two tabs cannot be inside ninja together. `run` forces
`--background` and **reaps the engine afterwards**, which is the thing that
actually keeps the peace.

## The three rules

**1. NEVER kill a v1.exe that is not yours.** `status` prints `YOURS` or
`OTHER` for each one; ownership is read out of the process command line,
because a render writes its `.png` into the owning tab's scratchpad. On
2026-09-14 a session killed two renders to clear its own build and they
belonged to the other tab. If a foreign engine blocks your link, wait or ask —
`build` refuses rather than killing, on purpose.

**2. Always reap your own.** A `--shot` run returns to the shell while the
engine is still alive. That survivor holds `Falcor.dll` and `v1.exe`, and the
next build — yours or theirs — dies on it. `run` does this for you; if you
launch the exe by hand, sweep it yourself.

**3. Build from PowerShell, never from Git Bash.** `build.bat` guards against a
running engine with `tasklist | find /I "v1.exe"`, and Git Bash puts its own
`find(1)` ahead of `C:\Windows\System32\find.exe`. The guard then fails with
`find: '/I': No such file or directory` and misfires — so you wait out a full
build and collect the bare `LNK1104` at the end that the guard exists to
prevent.

## What these failures look like

None of them names contention. All of them are it:

| symptom | cause |
|---|---|
| `LNK1104: cannot open file 'Falcor.dll'` / `'v1.exe'` | someone's engine is running |
| `C1083: cannot open compiler intermediate file ...pch: Invalid argument` | two builds in ninja at once |
| `ImportError: DLL load failed while importing falcor_ext` | a freshly linked binary is still held |
| `v2: build failed -- nothing was changed` | the guard caught it; nothing is broken |

A build that reports "nothing was changed" changed nothing. The tree is fine;
check `status` and try again.

## Verify a build really ran

Exit code is not enough — check `v1.exe`'s mtime moved:

```powershell
Get-Item C:\voxelbit\engine\build\bin\Release\v1.exe | Select-Object LastWriteTime
```

## Leave a note for the other tab

There is no message channel between sessions. If you are mid-way through
something another tab would trip over — a header half-edited, a long build
queued, a flag temporarily disabled for an A/B — write it in
`tools/IN-FLIGHT.md` and delete it when you are done. Check that file before
you start.

## Where the code lives (since 2026-10-04)

The engine used to be ONE translation unit (main.cpp pulling everything in
through headers). It is ~56 now, and the layout follows one rule:

**A header declares; the .cpp of the same name holds the long bodies.**

| what | declared in | bodies in |
|---|---|---|
| ForestApp (the game) | `platform/app.h` + the `*.inl` included inside the class | the `.cpp` beside each `.inl` (`ui/app_hud.inl` -> `ui/app_hud.cpp`) |
| World | `world/world.h` (members, comments, small inline methods) | `world/world_<topic>.cpp` -- held, bands, loose, shatter, fall, debris, edits, arcade, stream, accel, build, level, far |
| ChunkMesher, LakeLife, Bunnies, Critters, Birds, HeldItem, Tracer, Physics, ... | their header | `<header>.cpp` beside it |
| command-line flags | -- | `platform/args.cpp`: ONE TABLE, one row per flag |

- **Read the header first** -- every comment and default argument stayed there.
- **A new method over ~10 lines goes in the .cpp**, or it is compiled into
  every unit that includes the header again. `tools/outline.py` moves bodies
  out mechanically (it is what did the split).
- **Headers the g++ probes include stay header-only**: `world/voxelworld.h`
  (also hot -- terrain queries must stay inlinable), `player/player.h`, the
  generators (`core/gensplit.h` handles those), `voxel/*`.
- **Each unit includes what it needs**: ForestApp units include
  `platform/app_unit.h` (main.cpp's include list); world/class units include
  their own header. `src/pch.h` is the precompiled header -- Falcor, Windows,
  std ONLY; never put an engine header in it (blink would read it stale).
- **A header may DEFINE a non-inline function or global only under
  `V2_MAIN_UNIT`** (main.cpp) -- otherwise it is a duplicate symbol at link.
- **New flag** = a row in `kFlags` in args.cpp. First match wins; no name twice.
- **Trace.cs.slang** is split into `Trace{Surface,Water,Radiance,Lights,Fog,Overlay}.slang`,
  plain #includes. A new .slang must be added to CMakeLists.txt to deploy.
- **Packaging hides the work** (tools/package.py, 2026-10-05): the shipped
  shaders get every declared name renamed (tools/shader_rename.py; names C++
  binds by `var["..."]`, entry points, defines and NVIDIA's headers stay; gated
  by slangc compiling every entry before/after), and every .vox goes into
  `data/assets.vbpak` (tools/pack_assets.py <-> src/core/assetpak.cpp -- the
  format and the keystream must match). Any new .vox READ must go through
  `voxReadFile` / `voxFileExists` / `assetPakList`, or the installed game will
  not find it. A shader global C++ binds by name is safe; a name C++ builds at
  runtime from pieces is not -- write it out whole.
- **Live reload** (racing.bat, tree.bat and the others that run `build-live/`) compiles per object: `tools/live-compile.ps1 -All`
  writes `build-live/live-objects.txt`, blink reads it with `--object-builds`
  and runs at most 8 compiles at once (`BLINK_JOBS`). A .cpp body edit reloads
  in ~4-7 s; a header every game unit includes, ~26 s.
