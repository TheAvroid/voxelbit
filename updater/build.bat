@echo off
REM ---------------------------------------------------------------------------
REM updater/build.bat -- compile voxelbit.exe, the launcher (updater.cpp): the download that installs and updates the game.
REM
REM Not part of the CMake build, for launcher\build.bat's reason: one translation unit that links against nothing but
REM Windows. /MT so it carries its own C runtime -- it runs on a PC that has nothing installed yet. The icon is the
REM game's. It has no window: it shows the game's own loading screen (engine\src\platform\splash.h, hence the /I), its
REM video, first frame and voxel tick carried inside it (engine\assets\loading\).
REM
REM After a change that players should get: raise VB_LAUNCHER_VERSION in updater.cpp, build, and publish
REM (py -3 tools\publish_update.py --launcher-only, or with the game).
REM ---------------------------------------------------------------------------
setlocal enabledelayedexpansion

set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
  for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * ^
      -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 ^
      -property installationPath 2^>nul`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
)
if not exist "!VCVARS!" (
  for %%R in ("%ProgramFiles%\Microsoft Visual Studio" "%ProgramFiles(x86)%\Microsoft Visual Studio") do (
    for %%V in (2022 2019 18 17) do (
      for %%E in (Enterprise Professional Community BuildTools) do (
        if not defined FOUNDVC if exist "%%~R\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" (
          set "VCVARS=%%~R\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat"
          set "FOUNDVC=1"
        )
      )
    )
  )
)
if not exist "!VCVARS!" (
  echo updater: no MSVC x64 toolchain found.
  exit /b 1
)
call "!VCVARS!" >nul 2>nul
if errorlevel 1 ( echo updater: vcvars64 failed. & exit /b 1 )

cd /d "%~dp0"
if not exist pubkey.h ( echo updater: no pubkey.h -- run  py -3 tools\publish_update.py --keygen  first. & exit /b 1 )

> launcher.rc echo 1 ICON "..\\game\\logo.ico"
>> launcher.rc echo VIDEO RCDATA "..\\engine\\assets\\loading\\bg_video.mp4"
>> launcher.rc echo POSTER RCDATA "..\\engine\\assets\\loading\\poster.jpg"
>> launcher.rc echo TICK RCDATA "..\\engine\\assets\\loading\\tick.wav"
>> launcher.rc echo FONT RCDATA "..\\game\\assets\\fonts\\Jost-Medium.ttf"
>> launcher.rc echo LOOP RCDATA "..\\engine\\assets\\loading\\bg_video_loop.txt"
REM (the game's own voxel row, its pictures: each file of engine\assets\loading\bar\ as BAR_<name>_<ext> -- updater.cpp loadingDir)
for %%F in ("..\engine\assets\loading\bar\*.*") do (
  set "BN=%%~nF" & set "BX=%%~xF" & set "BX=!BX:.=!"
  >> launcher.rc echo BAR_!BN!_!BX! RCDATA "..\\engine\\assets\\loading\\bar\\%%~nxF"
)
rc /nologo /fo launcher.res launcher.rc
if errorlevel 1 ( echo updater: the resources did not compile. & exit /b 1 )

cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /utf-8 /DUNICODE /D_UNICODE /I ..\engine\src ^
   updater.cpp launcher.res ^
   /link /SUBSYSTEM:WINDOWS /OUT:voxelbit.exe
if errorlevel 1 ( echo updater: build failed. & exit /b 1 )

del /q updater.obj launcher.rc launcher.res 2>nul
echo updater: built %~dp0voxelbit.exe
endlocal
