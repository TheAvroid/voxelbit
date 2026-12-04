@echo off
rem Build BitClient and copy the jar into the MultiMC instance (do this with the game CLOSED).
setlocal
set "JAVA_HOME=C:\Program Files\Java\jdk-25.0.3"
set "MODS=C:\voxelbit\bitclient\MultiMC\instances\BitClient\.minecraft\mods"
cd /d "%~dp0"
call "%~dp0gradlew.bat" build --no-daemon --console=plain -q
if errorlevel 1 (echo BUILD FAILED & exit /b 1)
copy /y "%~dp0build\libs\bitclient-26.3-local.jar" "%MODS%\bitclient-26.3-local.jar" >nul
if errorlevel 1 (echo COPY FAILED - is the game still running? & exit /b 1)
"%JAVA_HOME%\bin\java.exe" "%~dp0hotswap\HotSwap.java" "%~dp0build\classes\java\main" "%~dp0build\hotswap-state.properties" 5005 --baseline
echo Installed. Next launch runs this build.
