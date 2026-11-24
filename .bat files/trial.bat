@echo off
REM ---------------------------------------------------------------------------------------------------------------------
REM trial.bat -- the PLAYERS' GAME AS A NEW CUSTOMER, WITH A 60 SECOND TRIAL (user 2026-11-24: "can you give me a trial.bat
REM that only does a 60 second trial, just for testing. keep the 30 minutes in the game though").
REM
REM   * the shipped game's own run line (tools/publish_update.py RUN_ARGS: --dev --player-saves --start-kit --build-mode ...)
REM     on earth.bat's map and places, windowed;
REM   * V2_LICENSE_FORCE=new -- a stranger on this PC: no key read, the trial starts from nothing every run, and nothing is
REM     written (no trial file, no saves);
REM   * V2_TRIAL_SECONDS=60 -- the buy panel after 60 s of play. The game's own 30 minutes (license.h kTrialSeconds) are
REM     untouched -- only this launcher sets the variable.
REM
REM THE BUY PANEL IS THE REAL ONE: its button opens voxelbit.net's LIVE Stripe checkout ($10). Closing that page costs
REM nothing; paying would be a real charge.
REM The game's output goes to engine\build\trial.log. No console window (it starts itself hidden, as earth.bat does).
REM ---------------------------------------------------------------------------------------------------------------------
setlocal
for %%I in ("%~dp0..") do set "VBROOT=%%~fI"
if "%VOXELBIT_HIDDEN%"=="1" goto :run
set "VOXELBIT_HIDDEN=1"
powershell -NoProfile -WindowStyle Hidden -Command "Start-Process -FilePath '%~f0' -WindowStyle Hidden"
exit /b 0

:run
set "ENGINE=%VBROOT%\engine"
set "EXE=%ENGINE%\build\bin\Release\v1.exe"
set "LOG=%ENGINE%\build\trial.log"
set "VOXELBIT_DATA=%VBROOT%\."
set "VOXELBIT_HOME=%VBROOT%\."
set "MAPDEM=%VBROOT%\source\places\diablo\bake\dia100.vbdem"
set "SMKDEM=%VBROOT%\source\places\smokies\bake\smk50.vbdem"
set "V2_LICENSE_FORCE=new"
set "V2_TRIAL_SECONDS=60"
echo trial: %date% %time% -- a new customer, 60 s trial, %MAPDEM% > "%LOG%"
if not exist "%EXE%" (
  echo trial: no exe at %EXE% -- build engine\build first ^(earth.bat does^) >> "%LOG%"
  exit /b 1
)
pushd "%ENGINE%\build\bin\Release"
"%EXE%" --dev --player-saves --start-kit --build-mode --loading-window --windowed --water waveworks ^
  --places "north cascades=%MAPDEM%;smokies=%SMKDEM%" --clip-dem "%MAPDEM%" --no-dome --granite --forest-spawn >> "%LOG%" 2>&1
popd
exit /b 0
