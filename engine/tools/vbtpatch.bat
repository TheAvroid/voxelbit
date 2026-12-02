@echo off
REM vbtpatch.bat -- build (if needed) and run tools\vbtpatch.exe: a block's .vbdem + .vbcov -> its packed .vbtile,
REM streamed a row at a time.   tools\vbtpatch.bat BLOCK.vbdem BLOCK.vbcov OUT.vbtile [--world-datum ASL]
setlocal
set "HERE=%~dp0"
if not exist "%HERE%vbtpatch.exe" goto :build
for %%A in ("%HERE%vbtpatch.cpp") do for %%B in ("%HERE%vbtpatch.exe") do if "%%~tA" GTR "%%~tB" goto :build
goto :run
:build
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
pushd "%HERE%"
cl /nologo /O2 /std:c++20 /EHsc /W3 /DNOMINMAX /I ..\src vbtpatch.cpp ..\src\world\tilepack.cpp /Fe:vbtpatch.exe /link Cabinet.lib
set "RC=%errorlevel%"
del vbtpatch.obj tilepack.obj 2>nul
popd
if not "%RC%"=="0" exit /b %RC%
if "%~1"=="" exit /b 0
:run
"%HERE%vbtpatch.exe" %*
