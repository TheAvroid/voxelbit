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
# Exit 1 (and run.bat falls back to ninja) if any command cannot be had.
#
# Usage: live-compile.ps1 -Ninja <ninja.exe> -Out <build-live> -All
#        live-compile.ps1 -Ninja <ninja.exe> -Out <build-live> -Objects "<obj>;<obj>"
# ---------------------------------------------------------------------------
param(
    [Parameter(Mandatory = $true)] [string]$Ninja,
    [Parameter(Mandatory = $true)] [string]$Out,
    [string]$Objects = '',
    [switch]$All
)
$ErrorActionPreference = 'Stop'

function Write-Compile([string]$obj, [string]$c, [string]$name) {
    $c = $c.Replace(' /showIncludes', '')
    $i = $c.IndexOf(' ')
    Set-Content -Encoding ascii (Join-Path $Out "live-compile-$name.rsp") $c.Substring($i + 1)
    Set-Content -Encoding ascii (Join-Path $Out "live-compile-$name.bat") @("@cd /d $Out", ($c.Substring(0, $i) + " @live-compile-$name.rsp"))
}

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
        $list.Add((Join-Path $Out $obj) + "`t" + "call " + (Join-Path $Out "live-compile-$name.bat"))
    }
    Set-Content -Encoding ascii (Join-Path $Out 'live-objects.txt') $list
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
