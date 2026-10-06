@echo off
rem ---------------------------------------------------------------------------
rem build_flow.bat -- NVIDIA Flow 2.2 (external\physx\flow), once, for the wind.
rem
rem Flow's own build.bat downloads its tools (packman: dxc, premake, slang) and
rem generates _compiler\vs2022\nvflow.sln, then fails here: it asks for the
rem Visual Studio 2022 toolset (v143) and this machine has 2026 (v145). So its
rem build.bat is run for the download and the solution, and the solution is
rem built here with v145. _CL_ (applied AFTER the project's flags, unlike CL)
rem turns off warnings-as-errors: the new compiler warns C4756 (overflow in
rem constant arithmetic) in two harmless places.
rem
rem Output: external\physx\flow\_build\windows-x86_64\release\nvflow.dll and
rem nvflowext.dll -- CMake finds them and copies them beside v1.exe.
rem NOTE: only the VULKAN backend works in this release; its CPU backend is a
rem stub (no CPU shader code is generated -- a null call on the first step).
rem ---------------------------------------------------------------------------
setlocal
set FLOW=%~dp0external\physx\flow
if not exist "%FLOW%\_compiler\vs2022\nvflow.sln" (
    call "%FLOW%\build.bat"
)
set _CL_=/WX-
set MSB="C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe"
%MSB% "%FLOW%\_compiler\vs2022\nvflow.sln" /p:Configuration=release /p:PlatformToolset=v145 /m /v:minimal
if errorlevel 1 (
    echo build_flow: FAILED
    exit /b 1
)
echo build_flow: %FLOW%\_build\windows-x86_64\release
