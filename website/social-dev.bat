@echo off
REM ---------------------------------------------------------------------------
REM social-dev.bat -- THE SOCIAL PAGE ON THIS PC, NO INTERNET NEEDED (user 2026-11-03: "can you make index.html inside of
REM the social folder work properly so I can edit it. make it to where I dont have to connect to the web to work on the
REM design and fucntionality").
REM
REM Double-click it: a small PHP server runs the website folder at http://127.0.0.1:8099 and the browser opens the
REM social page. Edit website\social\index.html (or api.php), save, and refresh the browser -- that is all. Close this
REM window to stop.
REM
REM It works from C:\voxelbit or from inside C:\voxelbit\website (user 11-03: moved here -- "the bat file isnt working").
REM Its accounts and messages are its own (C:\voxelbit\website-dev-data, never uploaded, never in git) -- nothing typed
REM here reaches voxelbit.net. The live stream is parked, so the page fetches nothing from the internet.
REM ---------------------------------------------------------------------------
setlocal
set "PHPDIR=%LOCALAPPDATA%\Microsoft\WinGet\Packages\PHP.PHP.NTS.8.4_Microsoft.Winget.Source_8wekyb3d8bbwe"
if not exist "%PHPDIR%\php.exe" (
  echo PHP is not installed. Install it once with:  winget install PHP.PHP.NTS.8.4
  pause
  exit /b 1
)

REM the website folder: beside this file, or this file's own folder
set "SITE=%~dp0website"
if not exist "%SITE%\social\index.html" set "SITE=%~dp0."
if not exist "%SITE%\social\index.html" (
  echo cannot find the website folder -- keep this file in C:\voxelbit or in C:\voxelbit\website
  pause
  exit /b 1
)
for %%I in ("%SITE%") do set "SITE=%%~fI"
REM (the data beside the website folder, never inside it: website\ is what gets uploaded)
for %%I in ("%SITE%\..") do set "VB_PRIVATE=%%~fI\website-dev-data"
if not exist "%VB_PRIVATE%" mkdir "%VB_PRIVATE%"

REM (THE VIDEOS SEEK: tools\dev-router.php answers byte ranges -- the built-in server alone sent whole files, so the
REM  landing page's scrub snapped back to 0, user 2026-11-07. Beside website\ in C:oxelbit	ools.)
set "ROUTER="
for %%I in ("%SITE%\..\tools\dev-router.php") do if exist "%%~fI" set "ROUTER="%%~fI""
echo voxelbit social, on this PC:  http://127.0.0.1:8099/social/
echo   site:  %SITE%
echo   data:  %VB_PRIVATE%
echo edit social\index.html, save, refresh the browser -- close this window to stop
echo.
REM (the browser a second later, once the server is up -- straight away it found nothing listening)
start "" /min powershell -NoProfile -WindowStyle Hidden -Command "Start-Sleep -Seconds 1; Start-Process 'http://127.0.0.1:8099/social/'"
"%PHPDIR%\php.exe" -n -d extension_dir="%PHPDIR%\ext" -d extension=pdo_sqlite -d extension=mbstring -d extension=openssl -d extension=curl -d display_errors=stderr -d error_reporting=E_ALL -S 127.0.0.1:8099 -t "%SITE%" %ROUTER%
echo.
echo the server stopped (above: why -- "Address already in use" means another copy is still running).
pause
