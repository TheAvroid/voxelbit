# Handoff for Claude on the Linux live USB — voxelbit, ROUND 6: FRAME GENERATION UNDER PROTON (2026-10-17 evening)

## WHEN THE USER SAYS "run round 6"
It means: test DLSS FRAME GENERATION under Proton -- the "Round 6: run this" section below, start to finish
(load memory, run `play-linux.sh --sl`, read sl.log + game.log, write round6/REPORT-round6.txt, update memory).
**Why it matters now (user rule 10-17): cloud streaming is UNCAPPED fps -- "i do not want a fixed 60 fps. it needs
to be uncapped".** So frame gen is needed on the cloud machines; if it fails under Proton, Linux hosts (Vast,
CloudRift, RunPod) lose to Windows hosts (TensorDock, SimplePod). Round 6 decides that.
- The `sl.log` already on disk (opened 17.10.2026 at 15-41-24, paths under `C:\WINDOWS\System32`) is a WINDOWS run --
  do not read it as the Linux result. Check the "opened on" line at the top is from your run.
- Streamline turns frame gen off when the window is unfocused ("DLSS-G disabled: window not focused") -- keep the
  game window focused while it runs, or "presenting 1 of a possible 2" means nothing.

## FIRST: load the real memory (it does not sync to this USB)
Mount Windows if needed (`udisksctl mount -b /dev/nvme0n1p3`), then READ
`/media/pop-os/*/Users/mrwbh/.claude/projects/c--Users-mrwbh-pbrt-v4/memory/MEMORY.md`, then `cloud-play-plan.md`
and `vulkan-backend.md` there. Full Proton history: `/media/pop-os/*/voxelbit/cloud/usb/PROTON-FINDINGS.txt` (ROUND 5 + ROUND 6 PREP at the end).

## Where things stand
- Round 4 PASSED: `--vulkan --player` under GE-Proton = full Tahoe forest, DLSS Ray Reconstruction, PhysX, ~200 fps at 1280x720.
  The user then PLAYED it on Linux (~70-80 fps full res) with `play-linux.sh`.
- Round 5 (you, earlier tonight): `play-linux.sh --sl` (frame generation through Streamline on Vulkan) HUNG after the first
  frame -- sl.dlss_g etc. load, "sl frame generation 2x" printed, then nothing. Round 3's backtrace of the same hang: main
  thread in vkWaitSemaphores, GPU idle, the nv.sl.dlss_g thread idle. Only clue in the log: Streamline could not load
  `Release/NvLowLatencyVk.dll` ("NOT correctly signed" -- the file did not exist).

## What the Windows session changed for round 6 (built into engine/build/bin/Release, NOT committed)
1. **NvLowLatencyVk.dll now sits beside v1.exe** (NVIDIA-signed copy from the Streamline SDK; CMakeLists copies it).
   Why it was missing: on Windows Streamline runs NVIDIA's auto-updated 2.14.16 plugins from
   C:/ProgramData/NVIDIA/NGX/models -- under Wine there are none, so it runs our 2.12 plugins from Release/ and looks
   for NvLowLatencyVk.dll (= Reflex on Vulkan) in Release/. That DLL reaches the driver only through
   `nvapi_QueryInterface` -> dxvk-nvapi under Proton.
2. **Streamline's verbose log is ON by default under Wine when `--sl` is given** -> `engine/build/bin/Release/sl-log/sl.log`
   on the Windows drive (survives reboot). Before tonight it was never written (the folder did not exist).
3. **play-linux.sh (and the kit's play.sh) export `DXVK_NVAPI_VKREFLEX=1`** (dxvk-nvapi's Vulkan Reflex switch).
CAVEAT: on Windows the updated sl.common does not find NvLowLatencyVk either and Vulkan frame gen still works -- so the
missing DLL may not be the whole story. The SL log decides.

## Round 6: run this
```
bash "$(ls -d /media/pop-os/*/voxelbit | head -1)/cloud/usb/play-linux.sh" --sl
```
(sudo password: empty, press Enter.) Play ~1 minute in the forest; kill it after 5 minutes if it hangs.
Then read:
- `.../voxelbit/engine/build/bin/Release/sl-log/sl.log` -- grep -i for: LowLatency, reflex, dlssg, dlss_g, error, warn
- `~/vb-proton/game.log` (the game's own lines: "sl ... frame generation", the `fg` line with "presenting N of a possible 2")

**Success** = it keeps running and the `fg` line says "presenting 2 of a possible 2" (or the fps doubles).
**If it still hangs:** did NvLowLatencyVk load? Did "Low latency API for VK failed to initialize" appear (dxvk-nvapi
lacking Vulkan Reflex)? Try `DXVK_NVAPI_LOG_LEVEL=info` for dxvk-nvapi's own log. Save findings, not guesses.

## Write down what you find (lost on reboot otherwise)
- Copy sl.log + game.log into `/media/pop-os/*/voxelbit/cloud/usb/round6/` and write `REPORT-round6.txt` there.
- Add a dated "10-17 ROUND 6" paragraph at the top of the notes in `cloud-play-plan.md` (memory folder above), and a
  section in `PROTON-FINDINGS.txt`. Edit only the one cloud-play line in MEMORY.md if the status changes.
- Engine fixes are made on Windows afterwards -- write the exact TODO for the Windows session.

## Known traps
- Every launch needs `--player` (play-linux.sh has it) or the world is empty -- the prefix has no settings file and the
  defaults are "every world layer off". A Windows `--background` test also skips settings -> trees vanish after load.
- COSMIC: the Odyssey G95NC boots at half res -> `cosmic-randr mode DP-1 7680 2160 --refresh 119.997 --scale 1.75`;
  descale_xwayland=true keeps the game sharp (else Xwayland renders 2x).
- `/dev/nvidia-uvm` is made by the script (sudo). Streamline WITHOUT --sl stays off under Wine by design.
- The user's rules still hold (see the bottom of this file): plain short answers with a status emoji, never commit/push.

---

# (Older) ROUND 4 handoff, kept for reference

## ROUND 4 — what changed since round 3, and what this round must answer
Round 3 (your own earlier session) proved `--vulkan --no-sl` RENDERS the Tahoe forest under Proton; Streamline
on hung in vkWaitSemaphores. On Windows since then (engine rebuilt, `engine/build/bin/Release/v1.exe`):
- Under Wine the game now starts WITHOUT Streamline by default (`--sl` forces it on) -- so plain `--vulkan` is the cloud configuration.
- Under Wine the game writes its own console lines to a file (`V2_STDOUT_FILE`, or `v2-stdout.log` beside the exe) -- proton-test.sh sets it per pass (`$OUT/v2-<pass>.log`) and reads device / DLSS / PhysX / fps from it.
- proton-test.sh runs ONE pass by default (`vulkan`), on the real Tahoe map + forest camera, with `--stats`.
- **EMPTY WORLD FIX:** the Wine prefix has no settings file, and the game's defaults are "every world layer off" (the user saw bare ground + sky in round 3). proton-test.sh now launches with `--player`, which forces trees, grass, water, life and wind on -- the same as player.bat and every future cloud session. ANY game launch you make by hand on Linux needs `--player` too, or the world is empty.
**This round must confirm:** DLSS Ray Reconstruction "ready" under Proton, PhysX up, and the fps (`--stats` lines), plus a forest screenshot. Run it exactly as below; write `REPORT-round4.txt`. Optional extra: `bash proton-test.sh --dev-root ... --passes vulkan-sl` re-tests Streamline (expect the hang; kill after 5 min).

---


You are running inside **Pop!_OS 24.04 (NVIDIA ISO), live session** on the user's own PC (RTX 4070, Windows 11 on the 2 TB NVMe). Nothing on this system survives a reboot except what gets written to the **Windows C: drive**, which is mounted under `/media/pop-os/<UUID>/` (open it in Files, or use `udisksctl mount -b /dev/nvme0n1pX`). Windows was shut down with RESTART, so the NTFS mount is read-write.

## The goal

voxelbit (a Windows ray-traced voxel game on NVIDIA Falcor) has to run on **Linux GPU rentals (Vast.ai)** for a cloud-gaming service. Under Proton, the D3D12 build failed twice in **dxil-spirv**, vkd3d-proton's DXIL-to-SPIR-V translator:
- **Round 1:** infinite recursion on the trace shader (dxil-spirv issue #320).
- **Round 2:** invalid SPIR-V, after which NVIDIA's 595 driver segfaulted in `libnvidia-glvkspirv.so`.

**Since then (on Windows, 10-17) the engine got a working VULKAN backend:** `v1.exe --vulkan`. Slang compiles straight to SPIR-V, so dxil-spirv is never involved. On Windows it renders the same picture as D3D12, with DLSS Ray Reconstruction (Ultra Performance), DLSS frame generation and BLAS compaction (5.4 GB VRAM). **Round 3 checks whether `--vulkan` runs under Proton.** That decides whether Vast is viable.

## Run it

```
cp -r /media/pop-os/*/voxelbit/cloud/usb/voxelbit-test ~ && cd ~/voxelbit-test
bash proton-test.sh --dev-root "$(ls -d /media/pop-os/*/voxelbit | head -1)"
cp ~/vb-proton/results-*.tar.gz /media/pop-os/*/voxelbit/cloud/usb/
```

- `--dev-root` symlinks the Proton prefix's `C:\voxelbit` to the mounted Windows `voxelbit` folder. The game then runs `engine/build/bin/Release/v1.exe` (built 2026-10-16 20:55, with all the Vulkan work) at exactly its Windows paths. No installer is involved: the one on voxelbit.net is the old Oct 8 build, so don't use it.
- **Passes, in order:** `vulkan` (`--vulkan`), `vulkan-nosl` (`--vulkan --no-sl`, no Streamline / frame generation), then `d3d12-nosl` and `d3d12` for comparison. Each one is `--tahoe --no-sound --windowed --loading-window --width 1280 --height 720 --shot X --shot-frame 300`.
- **The script already does:**
  - creates `/dev/nvidia-uvm` (modprobe, then mknod from `/proc/devices`) — Vulkan fails without it on this live USB;
  - sets `PROTON_NVIDIA_NVCUDA=1` (Proton's stub nvcuda crashed Falcor);
  - keeps Falcor's shader cache on the Linux side;
  - copies only each pass's own logs, and a per-pass `steam-*.log`.
- The password prompt (if any) is empty: press Enter. The first pass compiles shaders and can take 10+ minutes.

## What to look at

- `REPORT.txt`: per pass, the device line (`v2 -- Falcor 8.0, Vulkan, on NVIDIA GeForce RTX 4070`), dlss / sl / physx lines, and **"a ray-traced frame came out"** (the screenshot).
- **Success** means `vulkan` or `vulkan-nosl` writes its screenshot. Look at the PNG: it should show Tahoe forest and sky.
- **If a Vulkan pass dies:**
  - Read `game-vulkan.log` and `vulkan-v1.exe.*.log`.
  - The engine writes `v2-crash.log` beside the exe (on the C: mount) with a stack.
  - For a Vulkan API problem, rerun one pass with `VK_LOADER_DEBUG=error,warn`. You can also set `PROTON_LOG=1` (already on, steam log in the results).
- Known Windows-side facts that may matter:
  - **Streamline as the Vulkan loader:** for frame generation, `streamline.h` (`slvk::hookImports`) rewrites gfx.dll's LoadLibrary imports so that "vulkan-1.dll" returns `sl.interposer.dll`. If `vulkan` fails but `vulkan-nosl` works, that interposer under Wine is the suspect.
  - **Ground uploads:** on Vulkan, the ground clipmap goes up through a compute copy (`shaders/ClipUpload.cs.slang`).
  - **Neural shading** (cooperative vectors) is off on Vulkan.
- **Frame generation in a hidden or minimised window presents nothing.** On Windows, "presenting 1 of a possible 2" in a headless run is expected and not a failure.

## Write down what you find (it is lost on reboot otherwise)

1. Copy the results tarball to `/media/pop-os/*/voxelbit/cloud/usb/` (the last command above).
2. Write a short `REPORT-round4.txt` next to it: what ran, what failed, the exact error, and what you tried.
3. Update the user's Claude memory on the Windows drive, which the Windows session reads:
   `/media/pop-os/*/Users/mrwbh/.claude/projects/c--Users-mrwbh-pbrt-v4/memory/`
   - `cloud-play-plan.md`: add a dated "10-17 PROTON ROUND 4" paragraph at the top of the notes (newest first, like the round 1/2 ones).
   - `vulkan-backend.md`: the Vulkan backend's own notes. Add the Linux outcome.
   - Do NOT rewrite `MEMORY.md`, beyond editing the one cloud-play line if the status changes.

## The user's rules (they apply here too)

- Talk to the user in plain terms. Keep answers short. Start with a status emoji (🟢 done and verified, 🟡 partial or waiting, 🔴 broken).
- **Never git commit or push.** Don't touch the Windows repo except to read it. Engine fixes get made on Windows afterwards.
- Never delete anything on the C: drive that you didn't create.
- Before the user reboots back to Windows, remind them: Restart → Del → Boot → Secure Boot → **OS Type: Windows UEFI mode** → F10.
