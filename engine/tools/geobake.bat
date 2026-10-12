@echo off
REM geobake.bat -- build (if needed) and run tools\geobake.exe with GDAL's DLLs
REM and data in place (the vcpkg tree rockybridge already uses).
REM   tools\geobake.bat --dem-dir ... --naip-dir ... --e0 300000 --n1 4320000 --w 30000 --h 30000 --out ...
setlocal
set "HERE=%~dp0"
set "DEPS=C:\Users\mrwbh\build\vcpkg_installed\x64-windows-release"
set "PATH=%DEPS%\bin;%PATH%"
set "GDAL_DATA=%DEPS%\share\gdal"
set "PROJ_DATA=%DEPS%\share\proj"
if not exist "%HERE%geobake.exe" goto :build
for %%A in ("%HERE%geobake.cpp") do for %%B in ("%HERE%geobake.exe") do if "%%~tA" GTR "%%~tB" goto :build
goto :run
:build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
pushd "%HERE%"
cl /nologo /O2 /std:c++20 /EHsc /W3 /DNOMINMAX /I "%DEPS%\include" geobake.cpp /Fe:geobake.exe /link /LIBPATH:"%DEPS%\lib" gdal.lib
set "RC=%errorlevel%"
del geobake.obj 2>nul
popd
if not "%RC%"=="0" exit /b %RC%
if "%~1"=="" exit /b 0
:run
"%HERE%geobake.exe" %*
