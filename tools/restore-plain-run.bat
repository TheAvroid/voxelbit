@echo off
REM ---------------------------------------------------------------------------
REM restore-plain-run.bat -- undo the 2026-10-04 swap:
REM   run.bat              -> live.bat  (the live-reload launcher, its old name)
REM   tools\run-plain.bat  -> run.bat   (the plain launcher: runs engine\build\
REM                                      as it is, no build, no blink)
REM Close the game first: a .bat that is running must not be overwritten.
REM Afterwards, repoint the taskbar pin if you want it on live.bat.
REM ---------------------------------------------------------------------------
setlocal
set "ROOT=%~dp0.."
tasklist /FI "IMAGENAME eq blink.exe" 2>nul | %SystemRoot%\System32\find.exe /I "blink.exe" >nul && (
  echo The game is running under run.bat -- close it, then run this again.
  pause
  exit /b 1
)
REM live.bat now also exists as run.bat's no-build wrapper (2026-10-10), so the
REM test is whether run.bat is still the live launcher, not whether live.bat exists.
%SystemRoot%\System32\findstr.exe /c:"IS THE LIVE LAUNCHER" "%ROOT%\run.bat" >nul || (
  echo run.bat is not the live launcher -- looks restored already. Nothing changed.
  pause
  exit /b 1
)
copy /y "%ROOT%\run.bat" "%ROOT%\live.bat" >nul || goto :fail
copy /y "%~dp0run-plain.bat" "%ROOT%\run.bat" >nul || goto :fail
echo Restored: run.bat is the plain launcher again, live.bat is the live one.
pause
exit /b 0
:fail
echo Restore failed -- nothing was overwritten that you cannot get from git.
pause
exit /b 1
