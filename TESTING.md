# Testing voxelbit on this PC

This guide is for a player, or an AI assistant helping a player, when voxelbit crashes or misbehaves on this PC.
It covers only the installed game. Nothing here needs the game's source code.

## The short version

If the game crashes, run the self-test from this folder (close the launcher first):

```powershell
.\voxelbit.exe --diagnose
```

It starts the game nine times by itself: once as installed, then each time with one part of the graphics switched
off (the ground, the water, the objects, shadows, lamps, and so on). Each run either plays for 30 seconds or crashes.
After a crash it waits 30 seconds for the graphics driver to recover. It takes 15 to 40 minutes. Leave the PC alone
until it prints `self-test done`.

The results are written to `selftest.txt` in this folder and sent to the developer automatically. You don't need to
send anything else. Each crash during the self-test also sends its own crash report.

## Where things are

Everything is in this folder (normally `%LOCALAPPDATA%\voxelbit`):

| File | What it is |
|---|---|
| `crash.log` | Every crash: where it happened, the GPU's state, a stack. New entries are sent automatically. |
| `game.log` | The last run's log (`game.prev.log` is the run before). The end of it is sent with each crash. |
| `crash-<pid>-<n>.dmp` | Minidumps. Not sent automatically; the developer may ask for one. |
| `selftest.txt` | The last self-test's results. |
| `.vbinstall.json` | The launcher's record of the installed version and the game's command line. Read it, don't edit it. |

Saved position: `%LOCALAPPDATA%\voxelbit-lastpos.txt` (written about every 10 seconds of play).

## Launch options for testing

To test one thing by hand, start `voxelbit.exe` from this folder with the launcher's own command line (the `"args"`
in `.vbinstall.json`, with `{app}` replaced by this folder), plus one or more of these:

| Option | Effect |
|---|---|
| `--no-fsr-fg` | AMD frame generation off |
| `--no-fsr` | FSR upscaling off (and frame generation with it) |
| `--depth 1` | Light bounces cut to one |
| `--no-gi --no-sky-nee` | Indirect light and sky light off |
| `--grass 0` | No grass |
| `--windowed --width 1280 --height 720` | A small window instead of fullscreen |
| `--cam-x X --cam-z Z` | Start at that spot instead of where you left off |

## Please don't

- Change, replace or delete files in this folder. The launcher checks every file and downloads changed ones again,
  so edits don't stick and only slow the next start.
- Delete `voxelbit-lastpos.txt` or other saves unless the developer asks.
- Post the `.dmp` files publicly: they hold a snapshot of the game's memory.

## Reporting back

Say what you ran and what happened: crashed on start, crashed after N seconds, or played normally. The crash reports
and the self-test summary reach the developer on their own, so a short description is enough.
