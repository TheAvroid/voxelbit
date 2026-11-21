@echo off
REM ---------------------------------------------------------------------------
REM brycecanyon.bat -- earth.bat, STARTING IN BRYCE CANYON (user 2026-11-20: "and make me a brycecanyon.bat file").
REM   The 10 x 10 km round the Bryce Amphitheater (engine\tools\places.py 'bryce', source\places\bryce\chain10.sh ->
REM   source\places\bryce\bake\bry10): you arrive at Sunset Point looking east over the hoodoos. Everything else is
REM   earth.bat's -- the build check, the loading screen, the Esc menu's places (North Cascades, the Smokies, the Rockies),
REM   the log (engine\build\earth.log). It only hands earth.bat the map to start on; arguments pass through.
REM ---------------------------------------------------------------------------
setlocal
for %%I in ("%~dp0..") do set "VBROOT=%%~fI"
set "BRYDEM=%VBROOT%\source\places\bryce\bake\bry10.vbdem"
if not exist "%BRYDEM%" (
  echo Bryce Canyon is not baked yet -- see source\places\bryce\chain10.log
  pause
  exit /b 1
)
REM (the map's path unquoted: C:\voxelbit has no space in it, and earth.bat echoes its arguments through findstr)
call "%~dp0earth.bat" --clip-dem %BRYDEM% --no-dome --forest-spawn %*
exit /b 0
