@echo off
REM Build rockybridge.dll and rocky2vb.exe against the installed Rocky SDK.
REM
REM Rocky itself is built by its own scripts, from its repo root:
REM     cd /d C:\Users\mrwbh\rocky
REM     build\configure.bat     (vcpkg: GDAL, PROJ, ... -- long the first time)
REM     build\build.bat         (installs to C:\Users\mrwbh\install)
REM
REM This reuses the dependencies that build left in C:\Users\mrwbh\build\vcpkg_installed
REM rather than building them a second time.
setlocal
set "HERE=%~dp0"
set "ROCKY_INSTALL=C:\Users\mrwbh\install"
set "VCPKG_INST=C:\Users\mrwbh\build\vcpkg_installed"
cmake -S "%HERE%." -B "%HERE%build" -A x64 ^
      -DCMAKE_TOOLCHAIN_FILE=C:\vcpkg\scripts\buildsystems\vcpkg.cmake ^
      -DVCPKG_TARGET_TRIPLET=x64-windows-release ^
      -DVCPKG_INSTALLED_DIR="%VCPKG_INST%" ^
      -DVCPKG_MANIFEST_MODE=OFF ^
      -DCMAKE_CONFIGURATION_TYPES=RelWithDebInfo ^
      -DCMAKE_PREFIX_PATH="%ROCKY_INSTALL%" || exit /b 1
cmake --build "%HERE%build" --config RelWithDebInfo --parallel || exit /b 1
echo built %HERE%build\RelWithDebInfo\rocky2vb.exe
