@echo off
REM vbtiles.bat -- build (if needed) and run tools\vbtiles.exe: a block's .vbdem + .vbcov -> its packed .vbtile,
REM streamed a row at a time.   tools\vbtiles.bat BLOCK.vbdem BLOCK.vbcov OUT.vbtile [--world-datum ASL]
setlocal
set "HERE=%~dp0"
if not exist "%HERE%vbtiles.exe" goto :build
for %%A in ("%HERE%vbtiles.cpp") do for %%B in ("%HERE%vbtiles.exe") do if "%%~tA" GTR "%%~tB" goto :build
goto :run
:build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
pushd "%HERE%"
cl /nologo /O2 /std:c++20 /EHsc /W3 /DNOMINMAX /I ..\src vbtiles.cpp ..\src\world\tilepack.cpp /Fe:vbtiles.exe /link Cabinet.lib
set "RC=%errorlevel%"
del vbtiles.obj tilepack.obj 2>nul
popd
if not "%RC%"=="0" exit /b %RC%
if "%~1"=="" exit /b 0
:run
"%HERE%vbtiles.exe" %*
