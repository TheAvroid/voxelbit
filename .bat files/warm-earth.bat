@echo off
REM warm-earth.bat -- COMPILE earth.bat's shaders into the cache, hidden, then quit (user 2026-11-17: "now its stalling at
REM 81 pecent" / "why does it stall on 99 percent repeatedly"). The game's trace shader takes ~3 minutes to compile on a
REM cold cache (engine\build\bin\Release\.shadercache), and every change to it costs that on the next launch -- at the
REM loading screen's last percent. Run this after a build that touched a shader and earth.bat starts warm. Same
REM arguments and environment as earth.bat; --warm-shaders reads the saved settings and quits after two frames.
setlocal
set "VBROOT=%~dp0.."
set "ENGINE=%VBROOT%\engine"
set "EXE=%ENGINE%\build\bin\Release\v1.exe"
set "VOXELBIT_DATA=%VBROOT%\."
set "VOXELBIT_HOME=%VBROOT%\."
set "MAPDEM=%VBROOT%\source\places\diablo\bake\dia80.vbdem"
set "SMKDEM=%VBROOT%\source\places\smokies\bake\smk50.vbdem"
set "V2_DECK_ALL=1"
set "V2_TREE_SLOTS=5767168"
set "V2_CANOPY=0"
set "V2_CANOPY_FAR=1.334"
set "V2_CANOPY_LOD=-2"
set "V2_ONLINE_FORCE=1"
set "V2_NO_REEDS=1"
set "V2_DRED=1"
set "PLACES=north cascades=%MAPDEM%;smokies=%SMKDEM%"
REM (--no-sl, 2026-12-06: no Streamline in a warm-up -- the game crashed in NVIDIA's DLSS-G dll seconds after a warm-up
REM that was starting frame generation was force-stopped at its launch: 12-03, 12-04, 12-06. tools autobuild.ps1 WarmTree.)
"%EXE%" --warm-shaders --no-sl --windowed --loading-window --load-trace --build-mode --start-kit --water waveworks ^
  --places "%PLACES%" --clip-dem "%MAPDEM%" --no-dome --granite --forest-spawn %*
endlocal
