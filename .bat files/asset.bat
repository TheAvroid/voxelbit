@echo off
REM ---------------------------------------------------------------------------
REM asset.bat -- THE GAME'S LIFE IN THE COVE, FIRST PERSON (--deck-cow), UNDER BLINK (user 2026-11-20: "can you load blink
REM into asset.bat"). ui.bat's live launcher with asset.bat's world: engine\build-live under blink, so an edit to
REM engine\src reloads in the running game; it builds the live tree when the source is newer, comes back where you were
REM after a crash (up to three times) and on Ctrl+F8. The cove, the animals cycled with , and . -- as before.
REM (the plain engine\build launcher it replaces is in git: .bat files/asset.bat before 2026-11-20)
REM One blink game at a time: it will not start while ui.bat (or another blink launch) is running.
REM Logs: engine\build-live\asseteditor.log, asseteditor-game.log. VOXELBIT_SHOW=1 a visible console;
REM VOXELBIT_NOBUILD=1 start the last live build as it is.
REM ---------------------------------------------------------------------------
setlocal
REM IT NEVER BUILT (user 2026-10-10, for live.bat: "a live.bat that doesnt build with blink") -- and
REM that is how a relaunch came up on an exe from before the session's edits: blink's reloads live only in
REM the running game, the autobuild skips build-live while it runs, and Ctrl+F8 restarted the same old
REM exe (user 2026-10-12: "the pencil didnt get through?"). NOW IT BUILDS WHEN STALE (user 2026-10-12,
REM "implement all 5"): only when a source is newer than the exe, so an unchanged tree still starts at
REM once. set VOXELBIT_NOBUILD=1 for the old never-build behaviour.
REM The hidden copy runs from %TEMP% (see VOXELBIT_SELF below), so it is told
REM where the repo is rather than working it out from where it sits.
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build-live"
set "EXE=%OUT%\bin\Release\v1.exe"
if "%BLINK%"=="" set "BLINK=C:\Users\mrwbh\blink-hotreload\bin\blink.exe"
set "LOG=%OUT%\asseteditor.log"
set "GAMELOG=%OUT%\asseteditor-game.log"

REM -- NO TERMINALS (user 2026-10-04: "when I launch the game with the new
REM    run.bat hide the terminals that open") ---------------------------------
REM This copy restarts the script HIDDEN and closes (a double-clicked .bat
REM still flashes for a moment -- Windows draws that window before any line
REM of it runs). The hidden copy writes everything to engine\build-live\run.log
REM -- the build, and blink's reload log -- and blink starts the game with NO
REM console of its own (--game-log), its output in engine\build-live\game.log.
REM A failure is written to run.log and nothing pops up; reloads say so on
REM screen (see engine\src\platform\livereload.h).
REM
REM The arguments ride in VOXELBIT_ARGS rather than on a command line, so no
REM path or quote has to survive cmd -> PowerShell -> cmd.
REM
REM   set VOXELBIT_SHOW=1 & run.bat     the old way: a visible console, no logs
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden
set "VOXELBIT_HIDDEN=1"
REM ...AND IT RUNS A COPY OF THIS FILE, NOT THIS FILE (user 2026-10-04: "the game
REM keeps opening when I close it down"). cmd reads a .bat a line at a time from
REM a byte offset, so editing run.bat while a launch was still in it (the hidden
REM copy lives as long as the game) made cmd resume mid-line in the new text when
REM the game closed -- "'which' is not recognized" -- and run the launch lines
REM AGAIN, reopening the OLD exe without a build. A private copy in %TEMP% cannot
REM change under it. Copies older than a day are swept here -- by CreationTime, and
REM never this launch's own copy: copy keeps run.bat's LastWriteTime, so once run.bat
REM was a day unedited the sweep deleted the copy it had just made and the launch
REM died silently (user 2026-10-06: "the run.bat isnt working").
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-ae-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-ae-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
set "VOXELBIT_ARGS=%*"
REM ...AND A SMALL "voxelbit is starting" NOTE while the hidden copy builds
REM (user 2026-10-04: "the run.bat doesnt work from the taskbar" -- it did, after
REM 40 silent seconds of building). tools\starting.ps1 closes itself when the
REM game starts or the build fails. set VOXELBIT_NONOTE=1 to go without it.
set "VOXELBIT_NOTE=%ROOT%\tools\starting.ps1"
if "%VOXELBIT_NONOTE%"=="1" set "VOXELBIT_NOTE="
REM ...AND ONE AT A TIME (user 2026-10-04: "the game keeps opening when I close it down"): the
REM silent build made a second click look necessary, and each click queued a game. A click while
REM blink runs (the game is up) or while a copy is building (run.starting, under 15 min old) does nothing.
set "VOXELBIT_MARK=%OUT%\run.starting"
REM ...AND NO BUILD AT ALL WHEN NOTHING CHANGED (user 2026-10-04: "we didnt need that before these
REM new real time editing changes"). The newest file under engine\src and engine\shaders (and
REM CMakeLists.txt, build.bat) against the built exe: older means the exe is current, so the
REM hidden copy skips build.bat (whose deploy steps re-copy Falcor's folders on every run) and the
REM compile-command regeneration, and no "starting" note is shown -- a launch is as quick as the
REM plain one was. VOXELBIT_STALE carries the answer; VOXELBIT_BUILD=1 forces the build.
REM ...AND VOXELBIT_NOBUILD=1 NEVER BUILDS (user 2026-10-10: "a live.bat that doesnt build with
REM blink" -- that is live.bat): the exe in engine\build-live\ is started under blink as it is,
REM stale or not, and Ctrl+F8 restarts it without a rebuild. Reloads still compile what you save.
set "VOXELBIT_ENGINE=%ROOT%\engine"
powershell -NoProfile -WindowStyle Hidden -Command "if ((Get-Process blink -ErrorAction SilentlyContinue) -or ((Test-Path $env:VOXELBIT_MARK) -and ((Get-Date) - (Get-Item $env:VOXELBIT_MARK).LastWriteTime).TotalMinutes -lt 15)) { exit }; $e = $env:VOXELBIT_ENGINE; $exe = Join-Path $e 'build-live\bin\Release\v1.exe'; $stale = '1'; if ((Test-Path $exe) -and $env:VOXELBIT_BUILD -ne '1') { $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if (-not ($src | Where-Object { $_.LastWriteTime -gt $t })) { $stale = '0' } }; if ($env:VOXELBIT_NOBUILD -eq '1') { $stale = '0' }; $env:VOXELBIT_STALE = $stale; Start-Process -WindowStyle Hidden -FilePath $env:VOXELBIT_SELF; if ($stale -eq '1' -and $env:VOXELBIT_NOTE -and (Test-Path $env:VOXELBIT_NOTE)) { Start-Process powershell -WindowStyle Hidden -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-WindowStyle','Hidden','-File',$env:VOXELBIT_NOTE }"
exit /b 0

:hidden
set "ARGS=%VOXELBIT_ARGS%"
if not exist "%OUT%" mkdir "%OUT%"
REM the "already starting" mark -- see VOXELBIT_MARK above; gone once the game runs or the build fails
echo starting> "%OUT%\run.starting"
REM Nothing pops up on a failure either (user 2026-10-04: "stop opening up note
REM pad"): the reason is in run.log, and that is all.
call :main > "%LOG%" 2>&1
del "%OUT%\run.starting" 2>nul
exit /b 0

:visible
set "ARGS=%*"
call :main
if errorlevel 1 pause
exit /b 0

:main
if not exist "%BLINK%" (
  echo live: blink not found at %BLINK%
  echo     Build it with C:\Users\mrwbh\blink-hotreload\build_blink.bat, or set BLINK.
  exit /b 1
)

if "%VOXELBIT_NOBUILD%"=="1" (
  if not exist "%EXE%" (
    echo live: no build to start -- %EXE% is missing. Run ui.bat once with VOXELBIT_NOBUILD=0 to build it.
    exit /b 1
  )
  echo live: VOXELBIT_NOBUILD -- starting the last build as it is, no build
  goto :built
)
if "%VOXELBIT_STALE%"=="0" if exist "%EXE%" (
  echo live: nothing changed since the last build -- starting it as it is
  goto :built
)
echo live: building the live dev build ^(engine\build-live^) ...
call "%ENGINE%\build.bat" live
if errorlevel 1 (
  echo.
  echo live: the build failed -- fix it and run this again.
  exit /b 1
)
:built

REM blink compiles from THIS environment, and cl.exe needs MSVC's INCLUDE/LIB.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if errorlevel 1 (
  echo live: could not enter the MSVC environment ^(vcvars64.bat^).
  exit /b 1
)

REM The same defaults as the plain launcher (tools\run-plain.bat).
set "PINES=%ROOT%\game\assets\foilage\pine9"
set "DECOR=%ROOT%\game\assets\decoration"
if not exist "%PINES%\pine_1.vox" set "PINES="
REM THE KEBLER PROTOTYPE (C:\voxelbit-kebler, 2026-10-10): its world is the Kebler
REM block, streamed -- and its data lives in the main tree's engine\assets\dem
set "VOXELBIT_DATA=C:\voxelbit"
REM ...and its takes and screenshots go to C:\voxelbit\recordings
set "VOXELBIT_HOME=C:\voxelbit"
REM NO AMBIENCE (user 2026-11-20: "remove all the sounds from the ui.bat. not the ui sounds.. but the ambience sounds"):
REM the beds and the soundscape's calls silent -- ForestApp::applyVolumes, engine/src/platform/app_window.cpp
REM (+ --rod-kit, 2026-11-20 -- user: "add the fishing rod to asset.bat... add the inventory wheel if its not already there":
REM  the rod and the spear join the axe and the rifle in the wheel, which the deck already leaves to the hand)
REM (THE TREES, ONE AT A TIME -- user 2026-11-28: "put the trees on asset.bat": every tree model on the deck, grown on demand;
REM  , and . step them; [L] has the two buttons -- life assets / tree assets. Was --deck-cow, the animals first)
set "V2_DECK_ALL=1"
REM THE LIVE WATCHER (user 2026-12-03: "make asset.bat use the live watch"): as earth.bat and water.bat -- a request file
REM C:\voxelbit\live-watch\shot.req makes the game write that frame to live-watch\live.png (and where, live.txt); cmd.req runs
REM a console line -- world\app_sun.cpp
set "V2_SHOT_WATCH=C:\voxelbit\live-watch"
REM [F] FELLS THE DECK'S TREE (user 2026-12-07) -- with physics.bat's physics: PhysX, the raw fell, nothing scripted
REM (engine/src/ui/app_room.cpp ForestApp::deckFell). Set any of them before launching to override
if not defined V2_JOLT set "V2_JOLT=0"
if not defined V2_FELL_PHYSICS set "V2_FELL_PHYSICS=1"
if not defined V2_FELL_RAW set "V2_FELL_RAW=1"
if not defined V2_RAW_PHYSICS set "V2_RAW_PHYSICS=1"
set "WORLD=--no-clip --no-dome --deck-vr-trees --start-kit --rod-kit --build-mode --no-wind --time 11 --exposure 0.5"
echo(%ARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
REM --build-mode: [B] places the cabin (game\assets\build\cabin.vox) -- here too since 2026-10-29 ("also put the new
REM cabin in the developer.bat with lake tahoe as well"); player.bat never
REM (THE MAPS, as earth.bat lists them -- the [Y] teleport page shows them; a pick relaunches on that map)
set "PLACES=north cascades=%ROOT%\source\places\diablo\bake\dia80.vbdem;smokies=%ROOT%\source\places\smokies\bake\smk50.vbdem"
set GAMEARGS=--loading-window --load-trace %WORLD% %ARGS%
REM (no pines or decor: no terrain to stand them on)

REM What blink runs when a file under engine\src changes: the compile of the
REM object file(s) that file went into, with the build's own flags. It never
REM links -- the running exe is locked -- and the next run.bat relinks.
REM
REM EVERY OBJECT (2026-10-04): the engine is ~60 translation units now -- one
REM per topic (src\platform\app_*.cpp, src\world\world_*.cpp, a .cpp beside
REM each big class's header). blink reads from the PDB which files each was
REM compiled from and rebuilds only the affected one(s), 8 at a time. The list
REM is a FILE (build-live\live-objects.txt, blink --object-builds): sixty
REM object/command pairs do not fit on a cmd line.
REM
REM THE COMPILER DIRECTLY, NOT NINJA (user 2026-10-04: "can we make this
REM faster?") -- see engine\tools\live-compile.ps1, which asks ninja once, here,
REM for the exact commands. Regenerated on every start, so a changed flag in
REM CMakeLists.txt is picked up by the next run.bat; if anything goes wrong,
REM blink falls back to running ninja on main and gen only -- a reload of any
REM other object then waits for the next start.
set "NINJA=%ENGINE%\external\falcor\tools\.packman\ninja\ninja.exe"
REM ...READING A MIRROR (2026-10-12): blink copies engine\src and engine\shaders here before every build
REM (--mirror below) and the compile commands read it (live-compile.ps1 -Mirror) -- so a save is never
REM refused because a compiler is holding the file.
set "MIRROR=%OUT%\live-mirror"
set "OBJ_MAIN=external_app\CMakeFiles\v1.dir\Release\src\platform\main.cpp.obj"
set "OBJ_GEN=external_app\CMakeFiles\v1.dir\Release\src\platform\gen.cpp.obj"
set "LCFAIL=0"
REM ...and regenerated whenever the build files, or this script that writes
REM them, are newer than the list -- or the /Z7 precompiled header the live
REM compiles use is missing (see live-compile.ps1). A stale list once made
REM EVERY reload of a session fail (2026-10-05). blink checks the same thing
REM again before each build (--refresh below), for a CMake run mid-session.
set "LCSTALE=1"
if "%VOXELBIT_STALE%"=="0" if exist "%OUT%\live-objects.txt" if exist "%OUT%\live-pch\cmake_pch.pch" (
  powershell -NoProfile -Command "$o = Get-Item $env:OUT\live-objects.txt; $p = Get-Item $env:OUT\live-pch\cmake_pch.pch; $zi = Get-Item $env:OUT\external_app\CMakeFiles\v1.dir\Release\cmake_pch.cxx.pch -ErrorAction SilentlyContinue; if ($zi -and $zi.LastWriteTime -gt $p.LastWriteTime) { exit 1 }; if (@(Get-Item $env:OUT\build-Release.ninja, $env:OUT\CMakeFiles\impl-Release.ninja, $env:ENGINE\tools\live-compile.ps1 -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -gt $o.LastWriteTime }).Count -eq 0) { exit 0 } else { exit 1 }"
  if not errorlevel 1 set "LCSTALE=0"
)
if "%LCSTALE%"=="0" goto :lcdone
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All -Mirror "%MIRROR%"
if errorlevel 1 set "LCFAIL=1"
:lcdone
if "%LCFAIL%"=="1" (
  set BLINKBUILD=--build "%NINJA% -C %OUT% -f build-Release.ninja %OBJ_MAIN% %OBJ_GEN%"
) else (
  set BLINKBUILD=--object-builds "%OUT%\live-objects.txt"
)

REM Hidden: no console for the game either -- see the note at the top.
set "BLINKHIDE="
if "%VOXELBIT_HIDDEN%"=="1" set BLINKHIDE=--game-log "%GAMELOG%"

REM -- STAYING LIVE (2026-10-08, "how can you improve the blink architecture so
REM    that it can stay live as much as possible?") ---------------------------
REM   --layout-root   blink refuses a reload that changes what the running game
REM                   keeps in memory -- a member added to anything ForestApp
REM                   holds, a resized global -- instead of linking it and the
REM                   game crashing frames later (the cow count, 10-04). The HUD
REM                   says "needs a restart" and why. See blink's layout_check.
REM   --refresh       the compile commands, regenerated before a build if the
REM                   build files changed mid-session.
REM   A crash IN reloaded code undoes that reload instead of ending the game
REM   (the engine's frame guard asks blink -- platform/livereload.h).
REM   --mirror        the compilers read build-live\live-mirror, never engine\src (see MIRROR above)
REM   --status        every reload's verdict as JSON: build-live\blink-status.json (the newest) and
REM                   blink-status.json.log (the session) -- what linked, what was refused and why,
REM                   whether a restart is pending, and which game and exe it was
set BLINKSTATUS=--status "%OUT%\blink-status.json"
set BLINKSAFE=--mirror "%ENGINE%\src" "%MIRROR%\src" --mirror "%ENGINE%\shaders" "%MIRROR%\shaders" --layout-root v2::ForestApp --refresh "powershell -NoProfile -ExecutionPolicy Bypass -File %ENGINE%\tools\live-compile.ps1 -Ninja %NINJA% -Out %OUT% -All -Mirror %MIRROR%" --refresh-input "%OUT%\build-Release.ninja" --refresh-input "%OUT%\CMakeFiles\impl-Release.ninja" --refresh-input "%ENGINE%\tools\live-compile.ps1" --refresh-input "%OUT%\external_app\CMakeFiles\v1.dir\Release\cmake_pch.cxx.pch" --refresh-output "%OUT%\live-objects.txt"
if "%LCFAIL%"=="1" set "BLINKSAFE="

REM -- A RESTART KEEPS YOUR PLACE -------------------------------------------
REM The game writes where you are (build-live\resume.txt) every couple of
REM seconds, as game arguments (--cam-x --cam-z --yaw --pitch --time [--fly]).
REM It exits 75 for "restart where I am" (Ctrl+F8, or /restart): this rebuilds
REM and starts it again with those appended -- the same spot, facing the same
REM way, the same time of day (see v2::liveResumeWrite). And a CRASH (a negative NTSTATUS, or
REM abort's 3) while you were playing -- resume.txt under 30 s old -- brings
REM it back the same way, at most three times a session. A quit (0) or a kill
REM from Task Manager (1) ends it, as always.
set "RESUMEFILE=%OUT%\resume.txt"
set "RESUMEARG="
set "RELAUNCHES=0"

:launch
title voxelbit asset -- live reload
echo.
del "%OUT%\run.starting" 2>nul
echo live: starting the game under blink. Edit engine\src and save; reloads print here.
echo.
"%BLINK%" --watch "%ENGINE%\src" %BLINKHIDE% %BLINKBUILD% %BLINKSAFE% %BLINKSTATUS% "%EXE%" %GAMEARGS% %RESUMEARG%
set "GAMECODE=%errorlevel%"
echo live: the game exited with code %GAMECODE%
if "%GAMECODE%"=="75" goto :restartinplace
if %GAMECODE% GEQ 0 if not "%GAMECODE%"=="3" exit /b 0
if %RELAUNCHES% GEQ 3 (
  echo live: it crashed a fourth time this session -- not bringing it back again.
  exit /b 0
)
powershell -NoProfile -Command "if ((Test-Path $env:RESUMEFILE) -and ((Get-Date) - (Get-Item $env:RESUMEFILE).LastWriteTime).TotalSeconds -lt 30) { exit 0 } else { exit 1 }"
if errorlevel 1 (
  echo live: it crashed before you were playing -- not relaunching.
  exit /b 0
)
set /a RELAUNCHES+=1
echo live: it CRASHED -- bringing it back where you were ^(%RELAUNCHES% of 3^). See bin\Release\v2-crash.log.
REM ...ON AN EXE WITH THE SESSION'S EDITS IN IT (see :buildifstale)
call :buildifstale
if errorlevel 1 exit /b 1
goto :resumeargs

:restartinplace
echo live: restart asked for -- back where you were
call :buildifstale
if errorlevel 1 exit /b 1

:resumeargs
REM The last line the game wrote, as it is: later flags win, so these override
REM any --cam-x/--yaw/--time given to run.bat itself.
set "RESUMEARG="
if exist "%RESUMEFILE%" for /f "usebackq delims=" %%L in ("%RESUMEFILE%") do set "RESUMEARG=%%L"
echo live: resuming with %RESUMEARG%
goto :launch

REM -- A RESTART COMES BACK WITH EVERY EDIT IN IT (2026-10-12) ---------------
REM blink's reloads live in the running game only; the exe on disk is whatever
REM was last BUILT. So before a restart or a crash relaunch, an exe older than
REM any file under engine\src or engine\shaders (or CMakeLists.txt, build.bat) is
REM rebuilt -- build.bat live, then the compile commands -- and a current one
REM starts at once. Exit 1 = the build failed (the reason is above, in run.log).
:buildifstale
if "%VOXELBIT_NOBUILD%"=="1" (
  echo live: VOXELBIT_NOBUILD -- starting the last build as it is
  exit /b 0
)
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = Join-Path $e 'build-live\bin\Release\v1.exe'; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if not errorlevel 1 (
  echo live: the exe already has every edit -- no build
  exit /b 0
)
echo live: sources changed since the exe was built -- rebuilding it first
echo starting> "%OUT%\run.starting"
if defined VOXELBIT_NOTE if exist "%VOXELBIT_NOTE%" start "" powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%VOXELBIT_NOTE%"
call "%ENGINE%\build.bat" live
if errorlevel 1 (
  echo live: the build failed -- fix it and run ui.bat again.
  del "%OUT%\run.starting" 2>nul
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All -Mirror "%MIRROR%"
exit /b 0

REM THE WINDOW GOES WITH THE GAME (user 2026-10-04: "make the voxelbit live
REM reload terminal close automatically when I exit the game"). A crash still
REM leaves engine\build-live\bin\Release\v2-crash.log; only a failed BUILD,
REM above, holds the window open -- and only when VOXELBIT_SHOW=1 made one.
