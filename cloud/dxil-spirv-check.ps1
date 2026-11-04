# dxil-spirv-check.ps1 -- run every .dxil in a folder through dxil-spirv (the DXIL -> SPIR-V
# translator inside vkd3d-proton) and list the ones it cannot convert. The Linux/Proton blocker for
# cloud play is exactly such a shader (dxil-spirv issue #320). Dump the game's shaders first:
#   FALCOR_DUMP_SHADERS=1 + V2_SHADER_CACHE_DIR=<empty folder>, run from the dump folder.
param([Parameter(Mandatory)][string]$Dir, [int]$TimeoutSec = 60)

$exe = 'C:\voxelbit\cloud\dxil-spirv\build\dxil-spirv.exe'
$bad = 0
foreach ($f in Get-ChildItem $Dir -Filter *.dxil | Sort-Object Length -Descending) {
    $p = Start-Process $exe -ArgumentList "`"$($f.FullName)`" --bindless --ssbo-uav --ssbo-srv --output `"$($f.FullName).spv`"" `
        -NoNewWindow -PassThru -RedirectStandardError "$($f.FullName).err" -RedirectStandardOutput "$($f.FullName).out"
    $h = $p.Handle   # keeps the exit code readable after the process ends
    if (-not $p.WaitForExit($TimeoutSec * 1000)) { $p.Kill(); $code = 'TIMEOUT' }
    else { $code = '0x{0:X8}' -f $p.ExitCode }
    $ok = $code -eq '0x00000000'
    if (-not $ok) { $bad++ }
    '{0,-6} {1,-10} {2,9:N0} B  {3}' -f ($(if ($ok) { 'ok' } else { 'FAIL' })), $code, $f.Length, $f.Name
}
"$bad failing"
