@echo off
REM ---------------------------------------------------------------------------
REM fps.bat -- (Tallac, tools\live_lidar_test.py --place tallac -> tallac.vox, was on here 2026-11-10 and taken off the
REM same day -- user: "remove the map from fps.bat"; kept on disk.) Back to
REM THE WHITE PLATFORM WITH THE COLOURED BOXES, fps4 (user 2026-11-10: "just remove the level and bring back
REM the platform with the colored boxes"; tools\fps_map4.py). Kept on disk, unused: track.vox + the drivable car
REM (tools\track_map.py, player\app_car.cpp), castle.vox (tools\vox_to_level.py), fps5, fps6.
REM Run as THE LEVEL (V2_LEVEL_VOX + --level): the assault rifle in the hand, the pistol one scroll up; the bot fight on.
REM (fps6 "Crossyard", the CoD-process greybox of 2026-11-10, was rejected -- "looks terrible" -- and is kept on disk.)
REM The plain build (engine\build) as vr.bat -- built first if the source is newer. Hidden launch, one at a time; log
REM engine\build\fps.log, the game's own fps-game.log. Change the map: edit tools\fps_map2.py, run it, start again.
REM NOW (user 2026-11-12): fpsmaps -- tools\fps_maps.py: THE PLATFORM with nothing on it but THE BUS (tools\voxelize_bus.py;
REM right click it to drive, WASD, Q / E turn it on the spot). (The two NEON maps were on it too, removed the same day --
REM tools/fps_maps.py --neon puts them back; [,] and [.] step between maps.) THE BOT IS OFF (no --bot-fight). fps4 kept.
REM [TAB] = THE MAP EDITOR (2026-11-12, player\app_mapedit.cpp): fly, pick up / move / turn objects, 1-9 new ones; saved to fpsmaps.props.
REM A ZOMBIE (2026-11-13, --zombie, player\app_zombie.cpp): walks in from the far end, claws you; another after each kill.
REM /zombie spawns more in front of you, /zombie clear removes them.
REM THE BLOCKOUT MAP (2026-11-14, user: "use <Sketchfab 32cddbd8> put it on fps.bat"): Keskin's CC-BY greybox, voxelised x15
REM by toolsps_maps.py -- you ARRIVE in it; [,] / [.] step to the platform + bus and back.
REM ---------------------------------------------------------------------------
setlocal
REM (THE LAUNCHERS LIVE IN C:\voxelbit\.bat files\ since 2026-11-11 -- its space broke unquoted paths: VBROOT is the
REM  game folder itself, C:\voxelbit, resolved once; every path is built from it)
for %%I in ("%~dp0..") do set "VBROOT=%%~fI"
set "ROOT=%VBROOT%\"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build"
set "EXE=%OUT%\bin\Release\v1.exe"
set "LOG=%OUT%\fps.log"
set "GAMELOG=%OUT%\fps-game.log"
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden

set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-fps-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-fps-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
set "VOXELBIT_ARGS=%*"
set "VOXELBIT_MARK=%OUT%\fps.starting"
powershell -NoProfile -WindowStyle Hidden -Command "if ((Get-CimInstance Win32_Process | Where-Object { $_.Name -eq 'v1.exe' -and $_.CommandLine -match '--level( |$)' }) -or ((Test-Path $env:VOXELBIT_MARK) -and ((Get-Date) - (Get-Item $env:VOXELBIT_MARK).LastWriteTime).TotalMinutes -lt 15)) { exit }; Start-Process -WindowStyle Hidden -FilePath $env:VOXELBIT_SELF"
exit /b 0

:hidden
set "ARGS=%VOXELBIT_ARGS%"
if not exist "%OUT%" mkdir "%OUT%"
echo starting> "%OUT%\fps.starting"
call :main > "%LOG%" 2>&1
del "%OUT%\fps.starting" 2>nul
exit /b 0

:visible
set "ARGS=%*"
call :main
if errorlevel 1 pause
exit /b 0

:main
echo fps: %date% %time% -- the plain build, the main menu = voxelbit.net (sandbox: earth.bat / arcade: fps6)
if "%VOXELBIT_NOBUILD%"=="1" goto :built
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = $env:EXE; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if not errorlevel 1 goto :built
echo fps: the build is older than the source -- building engine\build first
call "%ENGINE%\build.bat"
if errorlevel 1 echo fps: the build did not finish ^(run.bat's game holding the exe?^) -- starting the last build
:built
if not exist "%EXE%" (
  echo fps: no exe at %EXE% -- the build failed, see this log
  exit /b 1
)
set "VOXELBIT_DATA=%ROOT%"
set "VOXELBIT_HOME=%ROOT%"
set "V2_LEVEL_VOX=game/assets/level/fpsmaps.vox"
REM THE MAIN MENU (user 2026-12-18: "add a main menu screen to fps.bat that looks like the home screen on voxelbit.net with
REM the apple spinning. add a nuketown button along side a prototype button which points to the current map"): the loading
REM screen shows the site's home page over the apple and the game loads behind it; the click picks the level
REM (engine\src\platform\mapchoice.h). "Label|level.vox|arrive map [x z]" a button. NUKETOWN is arcade.vox's nuketown, arriving
REM at its north end (its TDM's other end is that turned through the middle); PROTOTYPE is the map above, as before.
REM SANDBOX and ARCADE (user 2026-12-18: "on the main menu add a sandbox button and a arcade button"): SANDBOX is earth.bat's
REM world ("@earth": no level can become it, so the click closes this game and earth.bat is started below -- V2_MENU_NEXT);
REM ARCADE is fps6.vox, the fps maps' newest, with its bot nav (change the file name to point it at another level).
REM VOXELBIT_NOMENU=1: no menu, straight into the prototype as before.
set "NEXTFILE=%OUT%\fps.next"
del "%NEXTFILE%" 2>nul
set "V2_MENU_NEXT=%NEXTFILE%"
REM ONLY THOSE TWO (user 2026-12-18: "only have 2 pills, sandbox and arcade"), and THE MENU IS voxelbit.net ITSELF in the
REM game's Chromium with them in its home row (user: "literally just port the website to the main menu" -- splash.h menuWeb_;
REM V2_MENU_NOWEB=1 the drawn menu, V2_MENU_URL another address).
if not "%VOXELBIT_NOMENU%"=="1" set "V2_MENU_MAPS=Sandbox|@earth;Arcade|game/assets/level/fps6.vox"
REM ARCADE FROM THE VOXELBIT WINDOW (user 2026-12-18: "arcade open fps.bat" + "Dock it in the panel"): Home's Arcade (browser.bat)
REM starts this with VOXELBIT_ARCADE=1 -- Arcade already picked, so no menu: straight into the menu's Arcade level
if "%VOXELBIT_ARCADE%"=="1" set "V2_MENU_MAPS="
if "%VOXELBIT_ARCADE%"=="1" set "V2_LEVEL_VOX=game/assets/level/fps6.vox"
set "WORLD=--no-clip --no-dome --level --no-wind --forest-sound --time 13 --tdm"
del "%OUT%\fps.starting" 2>nul
echo fps: starting the map
pushd "%OUT%\bin\Release"
if "%VOXELBIT_HIDDEN%"=="1" (
  "%EXE%" --windowed --loading-window --load-trace %WORLD% %ARGS% > "%GAMELOG%" 2>&1
) else (
  "%EXE%" --windowed --loading-window --load-trace %WORLD% %ARGS%
)
set "GAMECODE=%errorlevel%"
popd
echo fps: the game exited with code %GAMECODE%
REM THE MENU'S SANDBOX: the game wrote "earth" and closed -- earth.bat started in its place, out of this launcher's own
REM settings (it sets its own, and goes hidden itself)
set "NEXT="
if exist "%NEXTFILE%" set /p NEXT=<"%NEXTFILE%"
del "%NEXTFILE%" 2>nul
if /i "%NEXT%"=="earth" (
  echo fps: the menu's Sandbox -- starting earth.bat
  set "VOXELBIT_HIDDEN="
  set "VOXELBIT_SELF="
  set "VOXELBIT_ARGS="
  set "VOXELBIT_MARK="
  set "V2_LEVEL_VOX="
  set "V2_LEVEL_ARRIVE="
  set "V2_MENU_MAPS="
  set "V2_MENU_NEXT="
  call "%ROOT%\.bat files\earth.bat"
)
exit /b 0
