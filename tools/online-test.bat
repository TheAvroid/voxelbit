@echo off
REM PLAYERS ONLINE, TESTED FROM THIS PC (user 2026-10-29: "can I test this for myself"). run.bat exactly as it is, with
REM V2_ONLINE_FORCE=1: the dev build then tells voxelbit.net/online.php it is playing, as the installed game does
REM (license.h, onlineTick) -- the site's count goes to 1 about when the world is up, and back to 0 within 2.5 minutes
REM of quitting. online.php has to be on the site first.
set V2_ONLINE_FORCE=1
call "%~dp0..\run.bat" %*
