# ---------------------------------------------------------------------------
# live-compile.ps1 -- the compile commands blink runs during a run.bat session.
#
# For each object file, asks ninja for the EXACT command it would compile it
# with and writes it out as build-live\live-compile-<name>.bat + .rsp. blink
# runs those directly instead of ninja: asked for an object, ninja first runs
# every step the target is ordered after -- re-copying Falcor's scripts and
# data, the git-version check, the deploy script -- about 3 s of every reload
# spent on nothing it uses.
#
# A RESPONSE FILE so cmd never parses the flags: they carry quotes and
# backslash-quotes that cmd would mangle. /showIncludes is dropped -- only
# ninja reads it, and blink knows each object's includes from the PDB.
#
# -All (2026-10-04): EVERY engine object, read from the ninja file. The engine
# was two translation units (main, gen) and is ~60 since the compile-unit
# split, so naming them here would go stale with the next .cpp. Writes
# build-live\live-objects.txt as well -- one "<obj><TAB>call <bat>" per line,
# which is what blink --object-builds reads (60 pairs do not fit on a cmd
# line). <name> is the source's path under src\, e.g. platform_main.
#
# /Z7, NOT /Zi, FOR EVERY LIVE COMPILE (2026-10-08, "no more reload crashes").
# blink now refuses a reload that changes the layout of anything the running
# game holds (blink's layout_check), and it reads the new layouts from the
# object itself -- which only /Z7 puts there (/Zi sends them to the shared
# vc140.pdb). /Z7 cannot use the build's /Zi precompiled header (C2855), so a
# /Z7 copy of it is built here, into build-live\live-pch\, whenever the build's
# own is newer (pch.h or a flag changed): ~4 s, only then. Measured on
# app_hud.cpp: 4.5 s /Z7 vs ~6 s /Zi -- no mspdbsrv round trips.
# /wd4723: with /Z7 the optimizer's "potential divide by 0" fires on
# app_locate.cpp's constant (kHopSettleS) where /Zi's does not, and /WX made
# that an error.
#
# Exit 1 (and run.bat falls back to ninja) if any command cannot be had.
#
# Usage: live-compile.ps1 -Ninja <ninja.exe> -Out <build-live> -All
#        live-compile.ps1 -Ninja <ninja.exe> -Out <build-live> -Objects "<obj>;<obj>"
# ---------------------------------------------------------------------------
param(
    [Parameter(Mandatory = $true)] [string]$Ninja,
    [Parameter(Mandatory = $true)] [string]$Out,
    [string]$Objects = '',
    [switch]$All,
    # Where the generated files go (default: -Out). For trying this out while a
    # game is running on the real ones.
    [string]$Dest = '',
    # THE COMPILERS READ A MIRROR (2026-10-12, "saves aren't refused while it
    # compiles"): engine\src and engine\shaders as blink copies them before every
    # build (blink --mirror), e.g. build-live\live-mirror. cl holds what it reads
    # open without FILE_SHARE_DELETE, so a rename-over save of a file being
    # compiled failed with EPERM for the whole compile. The source and the src\
    # include path point here instead; blink maps the mirror's names in the new
    # objects back to engine\src. (Not /pathmap: it also moves where cl OPENS
    # files under the mapped prefix -- the outputs, every include.) Opt in: a
    # blink that does not copy the mirror must not get commands that read it.
    [string]$Mirror = ''
)
$ErrorActionPreference = 'Stop'
if (-not $Dest) { $Dest = $Out }
$Engine = Split-Path -Parent ([IO.Path]::GetFullPath($Out))

$PchDir = Join-Path $Dest 'live-pch'
$LivePch = Join-Path $PchDir 'cmake_pch.pch'
$LivePchObj = Join-Path $PchDir 'cmake_pch.obj'
$PchObj = 'external_app\CMakeFiles\v1.dir\Release\cmake_pch.cxx.obj'

# A ninja compile command made into a live one: /Z7 against the live PCH, no
# PDB of its own, and C4723 off (see the note at the top).
function Convert-Live([string]$c) {
    $c = $c.Replace(' /showIncludes', '').Replace(' /Zi ', ' /Z7 ')
    $c = $c -replace ' /Fd\S+', ''
    $c = $c -replace ' /Fp\S+', " /Fp$LivePch"
    # BEFORE the -c, so the source stays the command's last word -- blink makes a
    # new .cpp's command from a neighbour's by swapping that word (it was appended,
    # and a new source file fell back to building every object)
    $c = $c.Replace(' -c ', ' /wd4723 -c ')
    if ($Mirror) {
        $src = Join-Path $Engine 'src'
        $c = $c.Replace(" -I$src ", " -I$(Join-Path $Mirror 'src') ").Replace(" -c $src\", " -c $(Join-Path $Mirror 'src')\")
        # "shaders/..." through the engine root reads the mirror's copy first
        $c = $c.Replace(" -I$Engine ", " -I$Mirror -I$Engine ")
    }
    return $c
}

function Write-Compile([string]$obj, [string]$c, [string]$name) {
    $c = Convert-Live $c
    $i = $c.IndexOf(' ')
    Set-Content -Encoding ascii (Join-Path $Dest "live-compile-$name.rsp") $c.Substring($i + 1)
    Set-Content -Encoding ascii (Join-Path $Dest "live-compile-$name.bat") @("@cd /d $Out", ($c.Substring(0, $i) + " @`"$(Join-Path $Dest "live-compile-$name.rsp")`""))
}

# The /Z7 precompiled header, rebuilt when the build's /Zi one is newer. Needs
# MSVC's environment (run.bat's vcvars64) like every live compile.
function Update-LivePch {
    $zi = Join-Path $Out 'external_app\CMakeFiles\v1.dir\Release\cmake_pch.cxx.pch'
    if ((Test-Path $LivePch) -and (Test-Path $LivePchObj) -and (Test-Path $zi) -and
        (Get-Item $LivePch).LastWriteTime -gt (Get-Item $zi).LastWriteTime) { return $true }
    $c = & $Ninja -C $Out -f build-Release.ninja -t commands $PchObj | Select-Object -Last 1
    if (-not $c -or $c -notmatch 'cl\.exe') {
        Write-Host "live-compile: ninja has no command for the precompiled header"
        return $false
    }
    New-Item -ItemType Directory -Force $PchDir | Out-Null
    $c = (Convert-Live $c) -replace ' /Fo\S+', " /Fo$LivePchObj"
    $i = $c.IndexOf(' ')
    Set-Content -Encoding ascii (Join-Path $Dest 'live-compile-pch.rsp') $c.Substring($i + 1)
    Set-Content -Encoding ascii (Join-Path $Dest 'live-compile-pch.bat') @("@cd /d $Out", ($c.Substring(0, $i) + " @`"$(Join-Path $Dest 'live-compile-pch.rsp')`""))
    $t0 = Get-Date
    $log = Join-Path $Dest 'live-compile-pch.log'
    $p = Start-Process cmd -ArgumentList '/d', '/c', "`"$(Join-Path $Dest 'live-compile-pch.bat')`"" -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput $log -RedirectStandardError "$log.err"
    if ($p.ExitCode -ne 0 -or -not (Test-Path $LivePch)) {
        Write-Host "live-compile: the /Z7 precompiled header failed to build (see $log)"
        return $false
    }
    Write-Host ("live-compile: /Z7 precompiled header built in {0:N1} s" -f ((Get-Date) - $t0).TotalSeconds)
    return $true
}

# MSVC'S ENVIRONMENT, IF THE CALLER DID NOT BRING ONE (2026-10-17). run.bat and developer.bat start this
# under vcvars64; the autobuild Stop hook does not -- and it got away with that only while the /Z7 header
# above was fresh. The first header change after that (app.h) made it rebuild, and every build-live
# then failed on "Cannot open include file: 'cstddef'". So the environment is taken from vcvars64 here.
if (-not $env:INCLUDE -or -not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vsw = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = if (Test-Path $vsw) { & $vsw -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath } else { $null }
    $vcvars = if ($vs) { Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat' } else { $null }
    if ($vcvars -and (Test-Path $vcvars)) {
        cmd /c "`"$vcvars`" >nul 2>nul && set" | ForEach-Object {
            if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process') }
        }
        Write-Host "live-compile: MSVC environment taken from $vcvars"
    } else {
        Write-Host "live-compile: no MSVC environment and no vcvars64.bat found"
    }
}

if (-not (Update-LivePch)) { exit 1 }

if ($All) {
    # The engine's own C++ objects, from the build statements CMake wrote.
    $impl = Join-Path $Out 'CMakeFiles\impl-Release.ninja'
    $objs = @(Select-String -Path $impl -Pattern '^build (external_app\\CMakeFiles\\v1\.dir\\Release\\src\\[^:]+?\.cpp\.obj):' |
              ForEach-Object { $_.Matches[0].Groups[1].Value } | Sort-Object -Unique)
    if ($objs.Count -lt 2) {
        Write-Host "live-compile: found $($objs.Count) engine objects in $impl"
        exit 1
    }
    # One ninja call for all of them; each command is matched back by its /Fo.
    $cmds = & $Ninja -C $Out -f build-Release.ninja -t commands @objs
    $list = New-Object System.Collections.Generic.List[string]
    foreach ($obj in $objs) {
        $c = $cmds | Where-Object { $_ -match 'cl\.exe' -and $_.Contains("/Fo$obj ") } | Select-Object -Last 1
        if (-not $c) {
            Write-Host "live-compile: ninja has no compile command for $obj"
            exit 1
        }
        # external_app\CMakeFiles\v1.dir\Release\src\world\world_far.cpp.obj -> world_world_far
        $rel = $obj.Substring($obj.IndexOf('\src\') + 5)
        $name = ($rel -replace '\.cpp\.obj$', '') -replace '[\\/]', '_'
        Write-Compile $obj $c $name
        $list.Add((Join-Path $Out $obj) + "`t" + "call " + (Join-Path $Dest "live-compile-$name.bat"))
    }
    Set-Content -Encoding ascii (Join-Path $Dest 'live-objects.txt') $list
    Write-Host "live-compile: $($objs.Count) objects"
    exit 0
}

foreach ($obj in ($Objects -split ';' | Where-Object { $_ })) {
    $c = & $Ninja -C $Out -f build-Release.ninja -t commands $obj | Select-Object -Last 1
    if (-not $c -or $c -notmatch 'cl\.exe') {
        Write-Host "live-compile: ninja has no compile command for $obj"
        exit 1
    }
    # main.cpp.obj -> main
    $name = [IO.Path]::GetFileNameWithoutExtension([IO.Path]::GetFileNameWithoutExtension($obj))
    Write-Compile $obj $c $name
}
exit 0
