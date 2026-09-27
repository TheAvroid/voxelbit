@echo off
REM Run rocky2vb with Rocky's DLLs, GDAL_DATA and PROJ_DATA in place.
REM
REM   tools\rockybridge\rocky2vb.bat assets\maps\earth.map.json 46.572358 7.895185 4000 0.5 assets\dem\rocky
setlocal
set "HERE=%~dp0"
set "DEPS=C:\Users\mrwbh\build\vcpkg_installed\x64-windows-release"
set "PATH=%HERE%build\RelWithDebInfo;C:\Users\mrwbh\install\bin;%DEPS%\bin;%PATH%"
set "GDAL_DATA=%DEPS%\share\gdal"
set "PROJ_DATA=%DEPS%\share\proj"
"%HERE%build\RelWithDebInfo\rocky2vb.exe" %*
