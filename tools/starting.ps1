# starting.ps1 -- the "voxelbit is starting" note run.bat shows while it builds.
#
# (user 2026-10-04: "the run.bat doesnt work from the taskbar") It did work: the
# click at 19:26:40 had the game up at 19:27:18. But run.bat runs HIDDEN (user:
# "hide the terminals that open") and rebuilds the live build first -- 40 s, or
# minutes after a big change -- with nothing on screen, so it looked dead.
#
# A small borderless window, no console, no taskbar button. It closes itself:
#   * when the game starts (v1.exe appears -- its own loading window takes over);
#   * when the build fails, after saying so for a few seconds (the reason is in
#     engine\build-live\run.log -- nothing else opens; user: "stop opening up
#     note pad");
#   * after 15 minutes, whatever happened.
param([string]$Log = "$PSScriptRoot\..\engine\build-live\run.log")

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

$started = Get-Date
$f = New-Object System.Windows.Forms.Form
$f.FormBorderStyle = 'None'
$f.StartPosition = 'CenterScreen'
$f.Size = New-Object System.Drawing.Size(460, 110)
$f.BackColor = [System.Drawing.Color]::FromArgb(24, 26, 28)
$f.ShowInTaskbar = $false
$f.TopMost = $true

$title = New-Object System.Windows.Forms.Label
$title.Text = 'voxelbit is starting'
$title.ForeColor = [System.Drawing.Color]::FromArgb(236, 236, 230)
$title.Font = New-Object System.Drawing.Font('Segoe UI', 15, [System.Drawing.FontStyle]::Bold)
$title.AutoSize = $false
$title.Size = New-Object System.Drawing.Size(420, 34)
$title.Location = New-Object System.Drawing.Point(20, 18)
$f.Controls.Add($title)

$line = New-Object System.Windows.Forms.Label
$line.Text = 'building your latest changes...'
$line.ForeColor = [System.Drawing.Color]::FromArgb(160, 164, 160)
$line.Font = New-Object System.Drawing.Font('Segoe UI', 10)
$line.AutoSize = $false
$line.Size = New-Object System.Drawing.Size(420, 40)
$line.Location = New-Object System.Drawing.Point(20, 56)
$f.Controls.Add($line)

$script:failedAt = $null
$t = New-Object System.Windows.Forms.Timer
$t.Interval = 500
$t.Add_Tick({
    $now = Get-Date
    if ($script:failedAt) {
        if (($now - $script:failedAt).TotalSeconds -gt 8) { $f.Close() }
        return
    }
    # the game is up: its loading window takes it from here
    $game = Get-Process v1 -ErrorAction SilentlyContinue | Where-Object { $_.StartTime -ge $started.AddSeconds(-2) }
    if ($game) { $f.Close(); return }
    # only THIS launch's log: the last one may end in an old failure
    if ((Test-Path -LiteralPath $Log) -and (Get-Item -LiteralPath $Log).LastWriteTime -ge $started.AddSeconds(-2)) {
        $tail = Get-Content -LiteralPath $Log -Tail 30 -ErrorAction SilentlyContinue
        if ($tail -match 'the build failed|blink not found|could not enter the MSVC') {
            $title.Text = "voxelbit couldn't start"
            $line.Text = 'the build failed -- the reason is in engine\build-live\run.log'
            $script:failedAt = $now
            return
        }
        $elapsed = [int]($now - $started).TotalSeconds
        $line.Text = "building your latest changes... ${elapsed} s"
    }
    if (($now - $started).TotalMinutes -gt 15) { $f.Close() }
})
$f.Add_Shown({ $t.Start() })

# NOT FOR A SHORT BUILD (user 2026-10-04: "theres still the voxelbit is
# starting box. can you remove this or greatly speed it up?"). After a live
# session the start rebuilds only what was edited and relinks -- measured
# 10-12 s for one edited file (the objects blink already compiled cannot be
# reused: ninja's deps log marks them stale, and `ninja -t restat` made it
# relink Falcor and every plugin instead). So the box waits kQuietS and
# appears only for a LONG build (a widely included header, ~30 s+); a
# failure still shows at once.
$kQuietS = 15
while (((Get-Date) - $started).TotalSeconds -lt $kQuietS) {
    Start-Sleep -Milliseconds 250
    if (Get-Process v1 -ErrorAction SilentlyContinue | Where-Object { $_.StartTime -ge $started.AddSeconds(-2) }) { exit 0 }
    if ((Test-Path -LiteralPath $Log) -and (Get-Item -LiteralPath $Log).LastWriteTime -ge $started.AddSeconds(-2) -and
        ((Get-Content -LiteralPath $Log -Tail 30 -ErrorAction SilentlyContinue) -match 'the build failed|blink not found|could not enter the MSVC')) { break }
}
[void]$f.ShowDialog()
