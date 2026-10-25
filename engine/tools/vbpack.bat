@echo off
REM vbpack.bat -- build (if needed) and run tools\vbpack.exe: a raw .vbtile / .vbrocks / .vboutcrops packed a tile
REM at a time (src\world\tilepack.h).   tools\vbpack.bat IN OUT
setlocal
set "HERE=%~dp0"
if not exist "%HERE%vbpack.exe" goto :build
for %%A in ("%HERE%vbpack.cpp") do for %%B in ("%HERE%vbpack.exe") do if "%%~tA" GTR "%%~tB" goto :build
for %%A in ("%HERE%..\src\world\tilepack.cpp") do for %%B in ("%HERE%vbpack.exe") do if "%%~tA" GTR "%%~tB" goto :build
goto :run
:build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
pushd "%HERE%"
cl /nologo /O2 /std:c++20 /EHsc /W3 /DNOMINMAX /I ..\src vbpack.cpp ..\src\world\tilepack.cpp /Fe:vbpack.exe /link Cabinet.lib
set "RC=%errorlevel%"
del vbpack.obj tilepack.obj 2>nul
popd
if not "%RC%"=="0" exit /b %RC%
if "%~1"=="" exit /b 0
:run
"%HERE%vbpack.exe" %*
