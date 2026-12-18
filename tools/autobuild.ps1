# autobuild.ps1 -- Claude Code Stop hook (~/.claude/settings.json, async): keeps the launchers'
# builds current after each batch of edits, i.e. when Claude's turn ends (user 2026-10-11: "make
# sure all the .bats gets updated automatically after each edit" -> "just rebuild the .bats after
# each batch"). Still accepts a PostToolUse payload (Edit/Write path filter, Bash by staleness).
#
# player.bat runs engine\build\bin\Release\v1.exe and developer.bat (under blink since 2026-10-11,
# was live.bat) runs engine\build-live -- neither builds. So after an edit under engine\src, engine\shaders,
# CMakeLists.txt or build.bat, this rebuilds every tree whose last autobuild is older than the
# newest source file:
#   engine\build       build.bat
#   engine\build-live  build.bat live + tools\live-compile.ps1 -All (fresh .rsp files, reading build-live\live-mirror
#                      -- developer.bat's blink copies the sources there before each reload; 2026-10-12)
#
# DEBOUNCED: waits until the source has been quiet for 8 s, so a burst of edits is one build.
# ONE BUILDER: a lock file; the holder loops until nothing is stale, so edits that land during
# a build are picked up by the same run.
# NEVER IN THE WAY: a tree whose v1.exe is running is skipped (it holds the exe and DLLs -- and
# the live tree under blink reloads itself); anyone else's ninja is waited out; no windows.
# WARM SHADERS: after a tree is rebuilt, its exe is run hidden with --warm-shaders and each
# launcher's own arguments (and the player's saved settings), three frames, then quits -- so
# bin\Release\.shadercache already holds what the next real launch compiles. Without it that
# launch sat 30-40 s on its first frame at the loading bar's end (user 2026-10-11: "the loading
# screen gets stuck on something at the end of the loader"). Never while any v1.exe runs.
# Log: engine\build\autobuild.log. Exit 2 on a failed build (asyncRewake tells Claude).
$ErrorActionPreference = 'Continue'
$eng = 'C:\voxelbit\engine'
$log = "$eng\build\autobuild.log"
function Log([string]$m) { Add-Content -Path $log -Value ("{0:MM-dd HH:mm:ss} {1}" -f (Get-Date), $m) }

# -- which edits count ---------------------------------------------------------------------
$raw = [Console]::In.ReadToEnd()
$j = $null
try { $j = $raw | ConvertFrom-Json } catch {}
$tool = if ($j) { [string]$j.tool_name } else { '' }
$event = if ($j) { [string]$j.hook_event_name } else { '' }
# A STOP HOOK IS THE NORMAL CASE (user 2026-10-11: "just rebuild the .bats after each batch"):
# Claude's turn ended, so whatever it edited is the batch -- straight to the staleness test.
if ($event -ne 'Stop' -and $tool -ne 'Bash') {
    $f = ''
    if ($j -and $j.tool_input -and $j.tool_input.file_path) { $f = [string]$j.tool_input.file_path }
    $f = $f -replace '/', '\'
    if ($f -notmatch '^(?i)c:\\voxelbit\\engine\\(src\\|shaders\\|CMakeLists\.txt$|build\.bat$)') { exit 0 }
}
# (a Bash call can edit files too -- python patches -- so it falls through to the staleness test)

$trees = @(
    @{ Name = 'build';      Exe = "$eng\build\bin\Release\v1.exe";      Arg = '';     Live = $false; Warm = @() },                 # (no --player warm: player.bat + run.bat removed 2026-11-22 -- earth.bat ships; its warm-up is warm-earth.bat, below)
    @{ Name = 'build-live'; Exe = "$eng\build-live\bin\Release\v1.exe"; Arg = 'live'; Live = $true;  Warm = @('') }              # developer.bat (blink)
)
# (THE LIVE TREE RETIRED, user 2026-11-11: engine\build-live deleted -- developer.bat is gone from the launchers. A tree
#  whose folder is missing is not rebuilt from nothing every turn; build it once by hand to bring blink back)
$trees = @($trees | Where-Object { -not $_.Live -or (Test-Path "$eng\build-live") })
# (tahoe80.vbdem was deleted 11-11 -- the warm-up runs on run.bat's map)
$world = "--clip-dem $eng\assets\dem\tahoe80CC.vbdem --no-dome --granite --random-spawn"   # the launchers' WORLD
function NewestSourceTicks {
    $t = 0L
    foreach ($i in @(Get-ChildItem "$eng\src", "$eng\shaders" -Recurse -File -ErrorAction SilentlyContinue) +
                   @(Get-Item "$eng\CMakeLists.txt", "$eng\build.bat" -ErrorAction SilentlyContinue)) {
        if ($i.LastWriteTimeUtc.Ticks -gt $t) { $t = $i.LastWriteTimeUtc.Ticks }
    }
    return $t
}
function StampOf($tr) {
    $s = Join-Path (Split-Path (Split-Path (Split-Path $tr.Exe))) '.autobuild-stamp'
    return $s
}
function BuiltTicks($tr) {
    $s = StampOf $tr
    if (Test-Path $s) { return [long](Get-Content $s -Raw) }
    return 0L
}
function Stale($src) { return @($trees | Where-Object { (BuiltTicks $_) -lt $src }) }
function WarmStamp($tr) { return ((StampOf $tr) -replace 'autobuild-stamp$', 'autobuild-warm') }
function WarmTicks($tr) {
    $w = WarmStamp $tr
    if (Test-Path $w) { return [long](Get-Content $w -Raw) }
    return 0L
}
function ColdTrees { return @($trees | Where-Object { (BuiltTicks $_) -gt 0 -and (WarmTicks $_) -lt (BuiltTicks $_) }) }
# A GAME LAUNCHED MID WARM-UP STOPS IT (user 2026-11-20, a DXGI_ERROR_DEVICE_REMOVED crash: earth.bat launched while the
# warm-ups ran -- the --player one on Tahoe, then build-live's -- and their ~6 GB of video memory took the game's budget
# from 11 GB to 5; the GPU fell over). Waits like WaitForExit, but every 2 s looks for a v1.exe WITHOUT --warm-shaders
# (the player's game): if one is there, every v1.exe WITH --warm-shaders is stopped, each by its exact PID. $true: it
# finished on its own; $false: stopped for the game (or timed out)
# NO GAME EXE WHILE THE LAUNCHER IS OPEN (user 2026-12-18: "can you stop any exes from running when im not in the game" + "so
# when im on the launcher, no exe"): the voxelbit window (.bat files\browser.bat -- voxelbit-window.exe) open, no warm-up
# starts, and one running is stopped as for the game; the tree stays cold and is warmed by a later batch, the window closed
function LauncherOpen { return [bool](Get-Process voxelbit-window -ErrorAction SilentlyContinue) }
function WaitWarm($p, $ms, $what) {
    $t0 = Get-Date
    while (-not $p.WaitForExit(2000)) {
        $vs = @(Get-CimInstance Win32_Process -Filter "Name='v1.exe'" -ErrorAction SilentlyContinue)
        if (LauncherOpen) {
            foreach ($w in @($vs | Where-Object { $_.CommandLine -match '--warm-shaders' })) { Stop-Process -Id $w.ProcessId -Force -ErrorAction SilentlyContinue }
            Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
            Log "$what -- STOPPED: the voxelbit window was opened (no game exe while it is open)"
            return $false
        }
        $game = @($vs | Where-Object { $_.CommandLine -notmatch '--warm-shaders' })
        if ($game.Count -gt 0) {
            foreach ($w in @($vs | Where-Object { $_.CommandLine -match '--warm-shaders' })) { Stop-Process -Id $w.ProcessId -Force -ErrorAction SilentlyContinue }
            Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
            Log "$what -- STOPPED: the game was launched (PID $($game[0].ProcessId)); it warms its own shaders"
            return $false
        }
        if (((Get-Date) - $t0).TotalMilliseconds -gt $ms) {
            foreach ($w in @($vs | Where-Object { $_.CommandLine -match '--warm-shaders' })) { Stop-Process -Id $w.ProcessId -Force -ErrorAction SilentlyContinue }
            Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
            Log "$what TIMED OUT"
            return $false
        }
    }
    return $true
}
function WarmTree($tr) {
    foreach ($extra in $tr.Warm) {
        if (Get-Process v1 -ErrorAction SilentlyContinue) { Log "$($tr.Name): a v1.exe is running -- shaders not warmed (next batch)"; return }
        if (LauncherOpen) { Log "$($tr.Name): the voxelbit window is open -- shaders not warmed (next batch)"; return }
        $w0 = Get-Date
        $wo = "$eng\build\autobuild.warm.txt"
        # (--no-sl, 2026-12-06: no Streamline in a warm-up. The game crashed in NVIDIA's DLSS-G dll -- 190_E658703.dll,
        #  first present -- seconds after WaitWarm force-stopped a warm-up that was starting frame generation, on 12-03 14:05,
        #  12-04 10:58 and 12-06 18:21 (test.bat). A warm-up only compiles shaders; frame generation is no use to it.)
        $p = Start-Process -FilePath $tr.Exe -ArgumentList "--warm-shaders --no-sl $world $extra" -WorkingDirectory (Split-Path $tr.Exe) -NoNewWindow -PassThru -RedirectStandardOutput $wo -RedirectStandardError "$wo.err"
        $null = $p.Handle
        if (-not (WaitWarm $p 300000 "$($tr.Name): warm-up $extra")) { return }
        $okw = Select-String -Path $wo -Pattern 'shaders warm' -Quiet
        $label = if ($extra) { " ($extra)" } else { '' }
        if (-not $okw) { Log "$($tr.Name): warm-up$label did NOT reach frame 3 (exit $($p.ExitCode))"; return }
        Log "$($tr.Name): shaders warmed$label in $([int]((Get-Date) - $w0).TotalSeconds) s"
    }
    # ...AND earth.bat's (user 2026-11-17: "why does it stall on 99 percent repeatedly"): earth.bat compiles its own trace
    # variant (no --player, the North Cascades, build mode), ~3 minutes cold, which the warm-ups above never touched -- so
    # every shader change stalled its next launch at the loading screen's end. ".bat files\warm-earth.bat" runs it hidden.
    $we = 'C:\voxelbit\.bat files\warm-earth.bat'
    if ($tr.Name -eq 'build' -and (Test-Path $we)) {
        if (Get-Process v1 -ErrorAction SilentlyContinue) { Log "$($tr.Name): a v1.exe is running -- earth.bat not warmed (next batch)"; return }
        if (LauncherOpen) { Log "$($tr.Name): the voxelbit window is open -- earth.bat not warmed (next batch)"; return }
        $w0 = Get-Date
        $wo = "$eng\build\autobuild.warm-earth.txt"
        $p = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c', "`"$we`"" -NoNewWindow -PassThru -RedirectStandardOutput $wo -RedirectStandardError "$wo.err"
        $null = $p.Handle
        if (-not (WaitWarm $p 600000 "$($tr.Name): earth.bat warm-up")) { return }
        if (-not (Select-String -Path $wo -Pattern 'shaders warm' -Quiet)) { Log "$($tr.Name): earth.bat warm-up did NOT reach frame 3"; return }
        Log "$($tr.Name): shaders warmed (earth.bat) in $([int]((Get-Date) - $w0).TotalSeconds) s"
    }
    Set-Content -Path (WarmStamp $tr) -Value ([string](BuiltTicks $tr)) -NoNewline
}

# WHILE THE GAME RUNS, COMPILE -- ONLY THE LINK WAITS (user 2026-10-14: "Im trying to launch my game and it has to wait
# for something"): a tree whose exe is running used to be skipped whole, so every edit made while the player played was
# compiled by run.bat at the next launch, hidden, before the window -- 30 s after a header edit (45 files). Its object
# files are compiled now (the exe and its DLLs untouched), at IDLE priority on half the cores so the game does not hitch;
# the stamp is NOT set, so the launch still builds -- and finds only the link to do.
function CompileOnly($tr) {
    $bdir = Split-Path (Split-Path (Split-Path $tr.Exe))
    $nj = "$eng\external\falcor\tools\.packman\ninja\ninja.exe"
    $objs = @(& $nj -C $bdir -f build-Release.ninja -t targets all 2>$null |
              ForEach-Object { if ($_ -match '^(external_app[\\/]CMakeFiles[\\/]v1\.dir[\\/]Release[\\/][^:]*\.obj):') { $Matches[1] } })
    if (-not $objs.Count) { Log "$($tr.Name): its v1.exe is running -- skipped (no object list)"; return }
    $vc = "${env:ProgramFiles}\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
    if (-not (Test-Path $vc)) { Log "$($tr.Name): its v1.exe is running -- skipped (no vcvars64)"; return }
    $w0 = Get-Date
    while ((Get-CimInstance Win32_Process -Filter "Name='ninja.exe'" -ErrorAction SilentlyContinue) -and ((Get-Date) - $w0).TotalMinutes -lt 10) { Start-Sleep -Seconds 3 }
    $j = [Math]::Max(1, [int]([Environment]::ProcessorCount / 2))
    $bat = "$eng\build\autobuild.compile.bat"
    Set-Content -Path $bat -Encoding ascii -Value @(
        '@echo off',
        "call `"$vc`" >nul 2>nul",
        "cd /d `"$bdir`"",
        "`"$nj`" -j $j -f build-Release.ninja $($objs -join ' ')",
        'exit /b %errorlevel%')
    $out = "$eng\build\autobuild.compile.txt"
    $b0 = Get-Date
    $p = Start-Process -FilePath "$env:SystemRoot\System32\cmd.exe" -ArgumentList '/c', "`"$bat`"" -WorkingDirectory $bdir -NoNewWindow -PassThru -RedirectStandardOutput $out -RedirectStandardError "$out.err"
    $null = $p.Handle
    try { $p.PriorityClass = 'Idle' } catch {}
    # (ninja and the compilers it starts inherit the priority class from cmd)
    $p.WaitForExit()
    $secs = [int]((Get-Date) - $b0).TotalSeconds
    if ($p.ExitCode -eq 0) { Log "$($tr.Name): its v1.exe is running -- compiled in $secs s (idle, -j $j); the link waits for the launch" }
    else {
        $err = (Select-String -Path $out -Pattern ': error|error:|FAILED' -ErrorAction SilentlyContinue | Select-Object -First 3 | ForEach-Object { $_.Line.Trim() }) -join ' | '
        Log "$($tr.Name): its v1.exe is running -- compile FAILED (exit $($p.ExitCode), $secs s) $err"
    }
}

$src = NewestSourceTicks
if ((Stale $src).Count -eq 0 -and (ColdTrees).Count -eq 0) { exit 0 }

# -- one builder at a time -----------------------------------------------------------------
$lock = "$eng\build\autobuild.lock"
function TakeLock {
    try {
        $fs = [System.IO.File]::Open($lock, 'CreateNew', 'Write', 'None')
        $b = [System.Text.Encoding]::ASCII.GetBytes([string]$PID); $fs.Write($b, 0, $b.Length); $fs.Close()
        return $true
    } catch { return $false }
}
if (-not (TakeLock)) {
    $holder = 0; try { $holder = [int](Get-Content $lock -Raw) } catch {}
    $age = ((Get-Date) - (Get-Item $lock -ErrorAction SilentlyContinue).LastWriteTime).TotalMinutes
    if ($holder -and (Get-Process -Id $holder -ErrorAction SilentlyContinue) -and $age -lt 30) { exit 0 }   # the holder will see this edit
    Remove-Item $lock -Force -ErrorAction SilentlyContinue
    if (-not (TakeLock)) { exit 0 }
}

$failed = @()
$compiledAt = @{}
try {
    for ($round = 0; $round -lt 10; ++$round) {
        # debounce: the newest source file must be 8 s old (give up waiting after 5 min)
        $t0 = Get-Date
        while (((Get-Date).ToUniversalTime().Ticks - (NewestSourceTicks)) -lt 8e7 -and ((Get-Date) - $t0).TotalMinutes -lt 5) { Start-Sleep -Seconds 2 }
        $src = NewestSourceTicks
        $todo = Stale $src
        if ($todo.Count -eq 0) { break }
        $failed = @()
        foreach ($tr in $todo) {
            $procs = @(Get-CimInstance Win32_Process -Filter "Name='v1.exe' or Name='blink.exe' or Name='ninja.exe'" -ErrorAction SilentlyContinue)
            if ($procs | Where-Object { $_.Name -eq 'v1.exe' -and $_.ExecutablePath -eq $tr.Exe }) {
                if ($tr.Live) { Log "$($tr.Name): its v1.exe is running -- skipped" }
                elseif ($compiledAt[$tr.Name] -ne $src) { CompileOnly $tr; $compiledAt[$tr.Name] = $src }   # (once a source state)
                continue
            }
            if ($tr.Live -and ($procs | Where-Object { $_.Name -eq 'blink.exe' })) { Log "$($tr.Name): blink is running (it reloads edits itself) -- skipped"; continue }
            # ...AND WHILE asseteditor.bat IS STILL BUILDING ITS OWN START (2026-11-18: both ran live-compile.ps1 at once and one was
            # refused the /Z7 PCH -- "Permission denied"): its mark under 15 minutes old means the launcher owns build-live
            # ...and run.starting, the mark asset.bat / water.bat / ui.bat write now (2026-11-28: water.bat's start built
            # build-live while this did too -- the second link hit LNK1104 and the tree was left with no v1.exe for a minute)
            $liveDir = Split-Path (Split-Path (Split-Path $tr.Exe))
            $busy = @('asseteditor.starting', 'run.starting') | ForEach-Object { Join-Path $liveDir $_ } |
                Where-Object { (Test-Path $_) -and ((Get-Date) - (Get-Item $_).LastWriteTime).TotalMinutes -lt 15 }
            if ($tr.Live -and $busy) { Log "$($tr.Name): a blink launcher is starting (it builds this tree itself) -- skipped"; continue }
            $w0 = Get-Date
            while ((Get-CimInstance Win32_Process -Filter "Name='ninja.exe'" -ErrorAction SilentlyContinue) -and ((Get-Date) - $w0).TotalMinutes -lt 10) { Start-Sleep -Seconds 3 }

            $out = "$eng\build\autobuild.last.txt"
            $al = @('/c', "$eng\build.bat"); if ($tr.Arg) { $al += $tr.Arg }
            $b0 = Get-Date
            $p = Start-Process -FilePath "$env:SystemRoot\System32\cmd.exe" -ArgumentList $al -WorkingDirectory $eng -NoNewWindow -PassThru -RedirectStandardOutput $out -RedirectStandardError "$out.err"
            $null = $p.Handle; $p.WaitForExit()
            $ok = $p.ExitCode -eq 0
            if ($ok -and $tr.Live) {
                $lc = Start-Process -FilePath 'powershell.exe' -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "$eng\tools\live-compile.ps1", '-Ninja', "`"$eng\external\falcor\tools\.packman\ninja\ninja.exe`"", '-Out', "`"$eng\build-live`"", '-All', '-Mirror', "`"$eng\build-live\live-mirror`"" -WorkingDirectory 'C:\voxelbit' -NoNewWindow -PassThru -RedirectStandardOutput "$out.lc" -RedirectStandardError "$out.lc.err"
                $null = $lc.Handle; $lc.WaitForExit()
                if ($lc.ExitCode -ne 0) { $ok = $false; Log "$($tr.Name): live-compile.ps1 exit $($lc.ExitCode)" }
            }
            $secs = [int]((Get-Date) - $b0).TotalSeconds
            if ($ok) {
                Set-Content -Path (StampOf $tr) -Value ([string]$src) -NoNewline
                Log "$($tr.Name): built in $secs s"
            } else {
                $err = (Select-String -Path $out -Pattern ': error|error:|FAILED' -ErrorAction SilentlyContinue | Select-Object -First 3 | ForEach-Object { $_.Line.Trim() }) -join ' | '
                Log "$($tr.Name): BUILD FAILED (exit $($p.ExitCode), $secs s) $err"
                $failed += "$($tr.Name): $err"
            }
        }
        if ($failed.Count) { break }   # a broken build waits for the next edit rather than looping
    }
    if (-not $failed.Count) { foreach ($tr in (ColdTrees)) { WarmTree $tr } }
} finally {
    Remove-Item $lock -Force -ErrorAction SilentlyContinue
}
if ($failed.Count) {
    [Console]::Error.WriteLine("autobuild: " + ($failed -join '  ||  ') + "  (log: $log)")
    exit 2
}
exit 0
