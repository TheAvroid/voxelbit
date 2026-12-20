@echo off
REM A NEW PLAYER, ON THIS PC'S LATEST BUILD (user 2026-10-25: "I want another test .bat"). Runs
REM engine\build\bin\Release\v1.exe as player.bat does, as the shipped game: V2_LICENSE_FORCE=new is a new customer --
REM your saved key, your saves and your last position are neither read nor written, the PC id is a fresh one -- so it
REM starts as a first session at home 2 and the buy panel holds the world once it is up (license.h, gLicenseNewCustomer).
REM Buy opens the LIVE Stripe checkout: a real card is really charged.
REM (HIDDEN, as player.bat is: it starts itself again with no window and this one closes at once)
setlocal
if "%VOXELBIT_HIDDEN%"=="1" goto :run
set "VOXELBIT_HIDDEN=1"
powershell -NoProfile -WindowStyle Hidden -Command "Start-Process -FilePath $env:ComSpec -ArgumentList '/c','\"%~f0\" %*' -WindowStyle Hidden"
exit /b 0

:run
set "ROOT=%~dp0.."
set "VOXELBIT_DATA=%ROOT%"
set "VOXELBIT_HOME=%ROOT%"
set V2_LICENSE_FORCE=new
pushd "%ROOT%\engine\build\bin\Release"
start "" "%ROOT%\engine\build\bin\Release\v1.exe" --player --loading-window --clip-dem "%ROOT%\engine\assets\dem\tahoe40.vbdem" --no-dome --granite --forest-spawn
popd
