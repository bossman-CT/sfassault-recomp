<#
Two instances of the game on this PC, in a netplay session over localhost (issue #36 phase 2,
docs/dev/netplay.md).

Starts a host (player 1) and a joiner (player 2), hidden, silent, at BelowNormal priority and
with SDL's controller drivers off, so the PC's own controllers play no part. Each
reads only its own controller port (--netplay-pad): the host port 1, the joiner port 2. A
GCN_INPUT script per side stands in for the players. Both stop at the same submitted frame
(GCN_EXIT_AT_FRAME). Then the script compares the two state-hash logs and the two input logs.
Both bind to 127.0.0.1 only: a test never opens a socket to the network, so the firewall never asks.

-Delay 0 (the default) lets the host pick the input delay from the round trip it measures, as
an online session does; a number sets it (--netplay-delay).

    .\tools\netplay.ps1 -Script vs-katina -ExitAt 9000
    .\tools\netplay.ps1 -Script vs-katina -ExitAt 9000 -Drop 10 -Lag 30 -Jitter 20 -Delay 4
    .\tools\netplay.ps1 -Script vs-katina -ExitAt 9000 -JoinArgs '--scale=4'

-Script names a pair of scripts in tools\netplay-scripts\<name>.txt: a "host:" line and a
"join:" line, each a GCN_INPUT script. -HostInput and -JoinInput give scripts directly
instead. Output goes to build\netplay\<tag>\: each side's stderr, state-hash log and input log.
#>
param(
    [string] $Script = '',
    [string] $HostInput = '',
    [string] $JoinInput = '',
    [int] $ExitAt = 3600,
    [int] $Delay = 0,         # 0: chosen from the measured round trip
    [int] $Drop = 0,          # percent of outgoing packets each side drops
    [int] $Lag = 0,           # ms each packet is held back
    [int] $Jitter = 0,        # up to this many ms more, at random
    [int] $Every = 60,        # state-hash log interval (the session compares every 60 frames itself)
    [string] $HostArgs = '',
    [string] $JoinArgs = '',
    [int] $Port = 0,
    [switch] $Fast,           # both unpaced: lockstep still holds, the match just runs faster
    [string] $DumpEvery = '', # frame dumps from the host, every so many frames
    [int] $DesyncAt = 0,      # a test of the desync check: the joiner changes a byte of RAM at this frame
    [string] $PauseAt = '',   # a test of the shared pause: '<frame>:<seconds>', the host pauses there that long
    [string] $Tag = '',
    [int] $TimeoutMin = 30,
    [string] $Exe = 'build\sfassault.exe'   # a copy elsewhere lets a rebuild run meanwhile
)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot)

if ($Script) {
    $file = "tools\netplay-scripts\$Script.txt"
    if (-not (Test-Path $file)) { throw "no script $file" }
    foreach ($line in Get-Content $file) {
        if ($line -match '^\s*host:\s*(.*)$') { $HostInput = $Matches[1].Trim() }
        elseif ($line -match '^\s*join:\s*(.*)$') { $JoinInput = $Matches[1].Trim() }
    }
}
if (-not $Port) { $Port = Get-Random -Minimum 20000 -Maximum 60000 }
if (-not $Tag) { $Tag = ($(if ($Script) { $Script } else { 'session' })) + '-' + (Get-Date -Format 'yyyyMMdd-HHmmss') }
$out = "build\netplay\$Tag"
New-Item -ItemType Directory -Force $out | Out-Null
$outAbs = (Resolve-Path $out).Path

$exe = (Resolve-Path $Exe).Path
$saved = @{}
$padVars = 'SDL_JOYSTICK_HIDAPI', 'SDL_JOYSTICK_RAWINPUT', 'SDL_XINPUT_ENABLED', 'SDL_JOYSTICK_WGI', 'SDL_DIRECTINPUT_ENABLED'
foreach ($v in @('SDL_AUDIODRIVER', 'GCN_INPUT', 'GCN_STATE_HASH', 'GCN_EXIT_AT_FRAME', 'GCN_NETPLAY_DROP', 'GCN_NETPLAY_LAG', 'GCN_NETPLAY_DESYNC_AT', 'GCN_NETPLAY_PAUSE_AT') + $padVars) {
    $saved[$v] = [Environment]::GetEnvironmentVariable($v)
}
$env:SDL_AUDIODRIVER = 'dummy'
foreach ($v in $padVars) { [Environment]::SetEnvironmentVariable($v, '0') }
$env:GCN_EXIT_AT_FRAME = "$ExitAt"
if ($Drop) { $env:GCN_NETPLAY_DROP = "$Drop" } else { Remove-Item Env:GCN_NETPLAY_DROP -ErrorAction SilentlyContinue }
if ($Lag -or $Jitter) { $env:GCN_NETPLAY_LAG = "${Lag}:$Jitter" } else { Remove-Item Env:GCN_NETPLAY_LAG -ErrorAction SilentlyContinue }

$procs = @()
foreach ($side in 'host', 'join') {
    $env:GCN_INPUT = if ($side -eq 'host') { $HostInput } else { $JoinInput }
    $env:GCN_STATE_HASH = "${Every}:$outAbs\$side-hash.txt"
    if ($side -eq 'host' -and $PauseAt) { $env:GCN_NETPLAY_PAUSE_AT = $PauseAt } else { Remove-Item Env:GCN_NETPLAY_PAUSE_AT -ErrorAction SilentlyContinue }
    if ($side -eq 'join' -and $DesyncAt) { $env:GCN_NETPLAY_DESYNC_AT = "$DesyncAt" } else { Remove-Item Env:GCN_NETPLAY_DESYNC_AT -ErrorAction SilentlyContinue }
    $log = "$out\$side-inputs"
    if (Test-Path $log) { Remove-Item -Recurse -Force $log }
    if (Test-Path "$out\$side-hash.txt") { Remove-Item "$out\$side-hash.txt" }
    # Settings from an empty file, so this PC's settings.txt plays no part. Empty, not missing:
    # a missing file is a player's first start, which gives new players other controls (#173).
    Set-Content -Encoding ascii "$out\$side-settings.txt" '# empty: every setting at its default'
    $a = @('--hidden', "--input-log=$log", "--settings=$out\$side-settings.txt")
    if ($side -eq 'host') {
        $a += @("--netplay-host=$Port", '--netplay-pad=1')
        if ($Delay) { $a += "--netplay-delay=$Delay" }
    }
    else { $a += @("--netplay-join=127.0.0.1:$Port", '--netplay-pad=2') }
    if ($Fast) { $a += '--fast' }
    if ($side -eq 'host' -and $DumpEvery) {
        New-Item -ItemType Directory -Force "$out\frames" | Out-Null
        $a += @("--dump-dir=$out\frames", "--dump-every=$DumpEvery")
    }
    $extra = if ($side -eq 'host') { $HostArgs } else { $JoinArgs }
    $a += ($extra -split ' ' | Where-Object { $_ })
    $p = Start-Process -FilePath $exe -ArgumentList $a -PassThru -WindowStyle Hidden `
        -RedirectStandardError "$out\$side-stderr.txt" -RedirectStandardOutput "$out\$side-stdout.txt"
    $null = $p.Handle  # kept, so that ExitCode can be read after the process ends
    try { $p.PriorityClass = 'BelowNormal' } catch {}
    $procs += $p
    Write-Host "[$side] pid $($p.Id): $($a -join ' ')"
    if ($side -eq 'host') { Start-Sleep -Milliseconds 500 }
}
foreach ($v in $saved.Keys) { [Environment]::SetEnvironmentVariable($v, $saved[$v]) }

$start = Get-Date
while (((Get-Date) - $start).TotalMinutes -lt $TimeoutMin -and ($procs | Where-Object { -not $_.HasExited })) {
    Start-Sleep -Seconds 3
}
foreach ($p in $procs) { if (-not $p.HasExited) { Write-Host "pid $($p.Id) still running after $TimeoutMin min: stopping it"; Stop-Process -Id $p.Id -Force } }
$mins = [math]::Round(((Get-Date) - $start).TotalMinutes, 1)
Write-Host "after $mins min:"
$ok = $true
foreach ($i in 0, 1) {
    $side = 'host', 'join' | Select-Object -Index $i
    $code = $procs[$i].ExitCode
    Write-Host "[$side] exit code $code"
    if ($code -ne 0) { $ok = $false }
    Select-String -Path "$out\$side-stderr.txt" -Pattern '^\[netplay\] ping' -ErrorAction SilentlyContinue |
        Select-Object -First 1 | ForEach-Object { Write-Host "  $($_.Line)" }
    Select-String -Path "$out\$side-stderr.txt" -Pattern '^\[netplay\]|fatal|desync' -ErrorAction SilentlyContinue |
        Select-Object -Last 6 | ForEach-Object { Write-Host "  $($_.Line)" }
}

# The two input logs: identical but for the comment lines (the start stamp).
$h = Get-Content "$out\host-inputs\inputs.txt" | Where-Object { -not $_.StartsWith('#') }
$j = Get-Content "$out\join-inputs\inputs.txt" | Where-Object { -not $_.StartsWith('#') }
$n = [math]::Min($h.Count, $j.Count)
$firstDiff = -1
for ($k = 0; $k -lt $n; $k++) { if ($h[$k] -ne $j[$k]) { $firstDiff = $k; break } }
if ($firstDiff -ge 0) { Write-Host "input logs differ at line $firstDiff`n  host: $($h[$firstDiff])`n  join: $($j[$firstDiff])"; $ok = $false }
else { Write-Host "input logs: the same over $n lines (host $($h.Count), join $($j.Count))" }

python gcn-recomp\tools\state_hash_diff.py "$out\host-hash.txt" "$out\join-hash.txt"
if ($LASTEXITCODE -ne 0) { $ok = $false }
Write-Host "output: $out"
if ($ok) { Write-Host 'RESULT: in sync'; exit 0 } else { Write-Host 'RESULT: FAILED'; exit 1 }
