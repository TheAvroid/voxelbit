# ---------------------------------------------------------------------------
# live-compile.ps1 -- the compile commands blink runs during a live.bat session.
#
# For each object file, asks ninja for the EXACT command it would compile it
# with and writes it out as build-live\live-compile-<name>.bat + .rsp, where
# <name> is the source's stem (main, gen). blink runs those directly instead of
# ninja: asked for an object, ninja first runs every step the target is
# ordered after -- re-copying Falcor's scripts and data, the git-version check,
# the deploy script -- about 3 s of every reload spent on nothing it uses.
#
# A RESPONSE FILE so cmd never parses the flags: they carry quotes and
# backslash-quotes that cmd would mangle. /showIncludes is dropped -- only
# ninja reads it, and blink knows each object's includes from the PDB.
#
# Exit 1 (and live.bat falls back to ninja) if any command cannot be had.
#
# Usage: live-compile.ps1 -Ninja <ninja.exe> -Out <build-live> -Objects "<obj>;<obj>"
# ---------------------------------------------------------------------------
param(
    [Parameter(Mandatory = $true)] [string]$Ninja,
    [Parameter(Mandatory = $true)] [string]$Out,
    [Parameter(Mandatory = $true)] [string]$Objects
)
$ErrorActionPreference = 'Stop'
foreach ($obj in ($Objects -split ';' | Where-Object { $_ })) {
    $c = & $Ninja -C $Out -f build-Release.ninja -t commands $obj | Select-Object -Last 1
    if (-not $c -or $c -notmatch 'cl\.exe') {
        Write-Host "live-compile: ninja has no compile command for $obj"
        exit 1
    }
    $c = $c.Replace(' /showIncludes', '')
    $i = $c.IndexOf(' ')
    # main.cpp.obj -> main
    $name = [IO.Path]::GetFileNameWithoutExtension([IO.Path]::GetFileNameWithoutExtension($obj))
    Set-Content -Encoding ascii (Join-Path $Out "live-compile-$name.rsp") $c.Substring($i + 1)
    Set-Content -Encoding ascii (Join-Path $Out "live-compile-$name.bat") @("@cd /d $Out", ($c.Substring(0, $i) + " @live-compile-$name.rsp"))
}
exit 0
