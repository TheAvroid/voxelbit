@echo off
rem BitClient live reload: recompile, then push changed classes into the running game.
rem Game must be launched with -agentlib:jdwp=...address=127.0.0.1:5005 (set in the MultiMC instance).
rem   hotswap.bat              swap changes into the running game
rem   hotswap.bat --baseline   record the current build as "what the game is running" (after a fresh jar install)
setlocal
set "JAVA_HOME=C:\Program Files\Java\jdk-25.0.3"
cd /d "%~dp0"
call "%~dp0gradlew.bat" compileJava --no-daemon --console=plain -q
if errorlevel 1 (echo COMPILE FAILED - nothing swapped & exit /b 1)
"%JAVA_HOME%\bin\java.exe" "%~dp0hotswap\HotSwap.java" "%~dp0build\classes\java\main" "%~dp0build\hotswap-state.properties" 5005 %*
