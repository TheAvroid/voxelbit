@echo off
REM ---------------------------------------------------------------------------
REM player.bat -- THE PLAYERS' VERSION (user 2026-10-11: "give me a player.bat that is
REM the players version of the game with certain controls stripped"). developer.bat with
REM --player: the same streamed world and the same exe (engine\build\bin\Release\v1.exe,
REM as engine\build.bat last built it), but the developer's keys do nothing and are
REM left out of the controls list:
REM   F  flight           T  the console        X + wheel  the day speed
REM   O  the arcade
REM   L  the water / wind / life / world panel     \  the water swap
REM   I  the asset editor  [ ]  the bounces        - =  the exposure
REM   Ctrl+G  the world refresh
REM Y is a PLAYER'S key since 2026-10-19: the DLSS mode and (2026-10-20) frame generation.
REM Every WORLD layer and the life are on (a player cannot open [L]); your own [L]
REM switches in the settings file are left exactly as they were.
REM The game's log goes to engine\build\player.log. Arguments pass through.
REM ---------------------------------------------------------------------------
setlocal
REM (THE LAUNCHERS LIVE IN C:\voxelbit\.bat files\ since 2026-11-11 -- its space broke unquoted paths: VBROOT is the
REM  game folder itself, C:\voxelbit, resolved once; every path is built from it)
for %%I in ("%~dp0..") do set "VBROOT=%%~fI"
if "%VOXELBIT_HIDDEN%"=="1" goto :run
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_RUNARGS=%*"
REM (relaunched through a HEADLESS console host, 2026-10-28: "opening player.bat is still opening up a terminal box" --
REM  the PowerShell relaunch held the double-click's box open the second PowerShell takes to start; start returns at once)
start "" "%SystemRoot%\System32\conhost.exe" --headless "%ComSpec%" /c "%~f0"
exit /b 0

:run
set "VOXELBIT_DATA=%VBROOT%\."
set "VOXELBIT_HOME=%VBROOT%\."
REM (THE FOUR PLACES since 2026-11-17, user: "make sure the current game is updated and published" -> "All 4 places":
REM  earth.bat's maps, as the published game -- booted on North Cascades, the rest in the Esc compass's list; WaveWorks
REM  water; no reeds (the exe sets that itself for a --places launch). Was the rugged island, tahoe80OA)
set "PLACES=north cascades=%VBROOT%\source\places\diablo\bake\dia50.vbdem;smokies=%VBROOT%\source\places\smokies\bake\smk50.vbdem;rocky mountains=%VBROOT%\source\places\rmnp\bake\rmn50.vbdem;yosemite=%VBROOT%\source\places\yosemite\bake\yos50.vbdem"
set "WORLD=--clip-dem %VBROOT%\source\places\diablo\bake\dia50.vbdem --no-dome --granite --forest-spawn"
echo(%VOXELBIT_RUNARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
pushd "%VBROOT%\engine\build\bin\Release"
"%VBROOT%\engine\build\bin\Release\v1.exe" --player --water waveworks --places "%PLACES%" --loading-window %WORLD% %VOXELBIT_RUNARGS% > "%VBROOT%\engine\build\player.log" 2>&1
popd
