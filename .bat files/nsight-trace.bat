@echo off
REM NSIGHT GPU TRACE OF A FOREST FRAME (user 2026-11-22: "should we implement SER?" -> measure first). Double-click with
REM the game closed. Nsight Graphics starts the game on North Cascades (trees, grass, water on), waits 70 s for the
REM forest to stream in, traces 3 frames (Ada, Top-Level Triage, multi-pass counters, real-time shader profiler) and
REM writes the trace + exported metrics to C:\voxelbit\source\nsight-traces. The game closes on its own after ~3000 frames.
REM (Run from here, not from Claude's shell: ngfx's Qt aborted there -- "no Qt platform plugin could be initialized".)
setlocal
set "NG=C:\Program Files\NVIDIA Corporation\Nsight Graphics 2026.3.1\host\windows-desktop-nomad-x64\ngfx.exe"
set "OUT=C:\voxelbit\source\nsight-traces"
set "REL=C:\voxelbit\engine\build\bin\Release"
if not exist "%OUT%" mkdir "%OUT%"
REM (no --platform: Qt takes "--platform X" as ITS OWN option and looked for a Qt plugin named "windows (x86_64)" -- the
REM  "no Qt platform plugin could be initialized" box. Windows is the default target anyway)
"%NG%" --activity "GPU Trace Profiler" --exe "%REL%\v1.exe" --dir "%REL%" ^
  --args "--background --clip-dem C:/voxelbit/source/places/diablo/bake/dia80.vbdem --cmd-at 5 \"world water trees grass\" --shot-frame 3000 --shot %OUT%\end.png" ^
  --env "VOXELBIT_DATA=C:/voxelbit/.; VOXELBIT_HOME=C:/voxelbit/.; V2_DECK_ALL=1; V2_TREE_SLOTS=5767168; V2_CANOPY=0; V2_CANOPY_FAR=1.334; V2_CANOPY_LOD=-2; V2_NO_REEDS=1;" ^
  --start-after-ms 70000 --limit-to-frames 3 --max-duration-ms 2000 ^
  --architecture Ada --metric-set-name "Top-Level Triage" --multi-pass-metrics --real-time-shader-profiler ^
  --auto-export --output-dir "%OUT%" --no-timeout > "%OUT%\ngfx.log" 2>&1
echo Nsight finished (exit %errorlevel%) -- results in %OUT%
pause
