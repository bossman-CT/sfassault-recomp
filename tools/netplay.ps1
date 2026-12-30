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
    .\tools\netplay.ps1 -Script vs-katina -ExitAt 9000 -JoinArgs '--scale=4' -JoinEnv 'TZ=JST-9'

    .\tools\netplay.ps1 -Stage corneria -Fps 120 -PlayFrames 6000 -Fast

-Stage plays a 2-player match on any versus stage, with every stage unlocked: the menus, then
random presses and stick moves for both players (the same ones for the same -Seed). The first
such run makes the unlocked memory card in build\netplay\unlocked, on a fresh card of its own. Each
run gives its host a copy: the session reads its unlocks and plays on an empty card. The run fails
when the host's log does not say that all versus unlocks are there. The PC's own card
in saves\ plays no part. -PlayFrames sets the length of play at 60 fps.

-HostPlay and -JoinPlay give one side of a -Stage run its own presses in place of the random ones, as a
GCN_INPUT script with no port, in which each frame counts from the start of play. In -HostEnv and -JoinEnv,
{n} is the frame n frames after that. The joiner's player is on local port 2; -JoinPad 1 puts them on port 1,
as in a real session, where the mouse and the gyro test variable are.

-Script names a pair of scripts in tools\netplay-scripts\<name>.txt: a "host:" line and a
"join:" line, each a GCN_INPUT script. -HostInput and -JoinInput give scripts directly
instead. Output goes to build\netplay\<tag>\: each side's stderr, state-hash log and input log.
#>
param(
    [string] $Script = '',
    [ValidateSet('', 'katina', 'inner-sargasso', 'outer-sargasso', 'fichina', 'sauria', 'corneria', 'space-station',
        'aparoid', 'zoness', 'titania', 'great-fox', 'simple1')]
    [string] $Stage = '',
    [int] $PlayFrames = 3600,
    [int] $Seed = 1,
    [int] $Fps = 0,           # game.frame_rate for both sides (the host's counts); 0: the default
    [string] $HostSet = '',   # settings for one side only: 'section.key=value;section.key=value', a choice by its name
    [string] $JoinSet = '',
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
    [string] $HostEnv = '',   # variables for one side only: 'TZ=JST-9;GCN_X=1'. TZ makes a PC in another time zone
    [string] $JoinEnv = '',
    [string] $HostPlay = '',  # with -Stage: this side's own presses, '<frame from the start of play>:<what>:<frames>,...'
    [string] $JoinPlay = '',
    [ValidateSet(1, 2)] [int] $JoinPad = 2,   # the joiner's local controller port
    [int] $Port = 0,
    [switch] $Fast,           # both unpaced: lockstep still holds, the match just runs faster
    [string] $DumpEvery = '', # frame dumps from the host, every so many frames
    [int] $DesyncAt = 0,      # a test of the desync check: the joiner changes a byte of RAM at this frame
    [string] $Key = '',       # the session's secret, as the key in a join text (--netplay-code-test prints one)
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
# The menus to a stage and a match of random play. The frames are those of a session's empty card:
# the game asks first whether to create a game file (Yes), and both players are guests. Stages are
# this many presses to the right of the first one, with every stage unlocked.
if ($Stage) {
    $right = @{ 'katina' = 0; 'inner-sargasso' = 1; 'outer-sargasso' = 2; 'fichina' = 3; 'sauria' = 4; 'corneria' = 5
        'space-station' = 6; 'aparoid' = 7; 'zoness' = 8; 'titania' = 9; 'great-fox' = 10; 'simple1' = 11 }[$Stage]
    $times = if ($Fps -eq 120) { 2 } else { 1 }   # the menus run at the frame rate too
    $press = { param($f, $what, $n) "$($f * $times):${what}:$($n * $times)" }
    $h = @(& $press 202 'A' 5; & $press 300 'START' 8; & $press 500 'START' 5; & $press 700 'START' 8; & $press 1000 'A' 5
        & $press 1240 'START' 8; & $press 1340 'SD' 7; & $press 1410 'A' 5; & $press 1650 'A' 5; & $press 1800 'A' 5)
    for ($k = 0; $k -lt $right; $k++) { $h += & $press (2010 + 80 * $k) 'SR' 5 }
    $t = 2110 + 80 * $right   # the press that takes the stage
    foreach ($d in 0, 152, 409, 549, 699) { $h += & $press ($t + $d) 'A' 5 }
    $h += & $press ($t + 899) 'START' 5
    $j = @(foreach ($d in 449, 599, 749) { "2/$(& $press ($t + $d) 'A' 5)" })
    $from = ($t + 1700) * $times
    $ExitAt = $from + $PlayFrames * $times
    $rng = New-Object Random $Seed
    foreach ($side in 0, 1) {
        $presses = for ($f = $from; $f -lt $ExitAt; $f += $rng.Next(15, 60) * $times) {
            $move = 'SU', 'SU', 'SU', 'SD', 'SL', 'SR', 'SL40', 'SR40' | Select-Object -Index $rng.Next(8)
            $do = '', '+A', '+A', '+A', '+B', '+X', '+R', '+L', '+Z', '+Y', '+CL', '+CR' | Select-Object -Index $rng.Next(12)
            "$(if ($side) { '2/' })${f}:$move${do}:$($rng.Next(5, 50) * $times)"
        }
        $own = if ($side) { $JoinPlay } else { $HostPlay }
        if ($own) {
            $presses = foreach ($press in $own -split ',') {
                $f, $rest = $press -split ':', 2
                "$(if ($side) { '2/' })$($from + [int]$f):$rest"
            }
        }
        if ($side) { $j += $presses } else { $h += $presses }
    }
    if ($JoinPad -eq 1) { $j = $j -replace '^2/', '' }
    $after = { param($m) "$($from + [int]$m.Groups[1].Value)" }
    $HostEnv = [regex]::Replace($HostEnv, '\{(\d+)\}', $after)
    $JoinEnv = [regex]::Replace($JoinEnv, '\{(\d+)\}', $after)
    Write-Host "play starts at frame $from"
    $HostInput = $h -join ','
    $JoinInput = $j -join ','
    if ($Fps) { $HostSet = "graphics.frame_rate=$Fps;$HostSet" }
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

# The host's unlocked card: a fresh one, the menus that make a save on it, and the unlocks (docs/dev/save-data.md).
if ($Stage) {
    $card = 'build\netplay\unlocked'
    if (-not (Test-Path "$card\memcard_a.raw")) {
        # In a folder of this run's own, then moved in one step: two runs can start together.
        $new = "$outAbs\card-new"
        if (Test-Path $new) { Remove-Item -Recurse -Force $new }
        New-Item -ItemType Directory -Force $new | Out-Null
        Write-Host "making $card"
        Set-Content -Encoding ascii "$out\card-settings.txt" '# empty'
        $make = (Get-Content 'tools\netplay-scripts\vs-katina.txt' | Where-Object { $_ -match '^host:' }) -replace '^host:\s*', ''
        $env:GCN_INPUT = $make
        $env:SFASSAULT_UNLOCK = '600:all'
        $env:GCN_EXIT_AT_FRAME = '3300'
        $p = Start-Process -FilePath $exe -PassThru -WindowStyle Hidden -RedirectStandardError "$out\card-stderr.txt" `
            -ArgumentList '--hidden', '--fast', '--no-input-log', "`"--settings=$out\card-settings.txt`"", "`"--save-dir=$new`""
        $null = $p.Handle
        try { $p.PriorityClass = 'BelowNormal' } catch {}
        if (-not $p.WaitForExit(120000)) { Stop-Process -Id $p.Id -Force; $p.WaitForExit() }
        Remove-Item Env:SFASSAULT_UNLOCK
        $env:GCN_EXIT_AT_FRAME = "$ExitAt"
        if ($p.ExitCode -ne 0 -or -not (Test-Path "$new\memcard_a.raw")) { throw "could not make $card (see $out\card-stderr.txt)" }
        # Move fails when the folder exists: then another run was first, and its card is as good.
        try { [IO.Directory]::Move($new, (Join-Path (Get-Location) $card)) }
        catch { if (-not (Test-Path "$card\memcard_a.raw")) { throw } }
    }
    New-Item -ItemType Directory -Force "$out\host-card" | Out-Null
    Copy-Item "$card\memcard_a.raw" "$out\host-card\memcard_a.raw" -Force
    $HostArgs = "--save-dir=$out\host-card $HostArgs"
}
$procs = @()
foreach ($side in 'host', 'join') {
    $env:GCN_INPUT = if ($side -eq 'host') { $HostInput } else { $JoinInput }
    $env:GCN_STATE_HASH = "${Every}:$outAbs\$side-hash.txt"
    $own = @{}
    foreach ($pair in ($(if ($side -eq 'host') { $HostEnv } else { $JoinEnv }) -split ';' | Where-Object { $_ })) {
        $name, $value = $pair -split '=', 2
        $own[$name] = [Environment]::GetEnvironmentVariable($name)
        [Environment]::SetEnvironmentVariable($name, $value)
    }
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
        if ($Key) { $a += "--netplay-key=$Key" }
        if ($Delay) { $a += "--netplay-delay=$Delay" }
    }
    else { $a += @("--netplay-join=127.0.0.1:$Port$(if ($Key) { "/$Key" })", "--netplay-pad=$JoinPad") }
    if ($Fast) { $a += '--fast' }
    if ($side -eq 'host' -and $DumpEvery) {
        New-Item -ItemType Directory -Force "$out\frames" | Out-Null
        $a += @("--dump-dir=$out\frames", "--dump-every=$DumpEvery")
    }
    $a += ($(if ($side -eq 'host') { $HostSet } else { $JoinSet }) -split ';' | Where-Object { $_ } | ForEach-Object { "`"--set=$_`"" })
    $extra = if ($side -eq 'host') { $HostArgs } else { $JoinArgs }
    $a += ($extra -split ' ' | Where-Object { $_ })
    $p = Start-Process -FilePath $exe -ArgumentList $a -PassThru -WindowStyle Hidden `
        -RedirectStandardError "$out\$side-stderr.txt" -RedirectStandardOutput "$out\$side-stdout.txt"
    foreach ($name in $own.Keys) { [Environment]::SetEnvironmentVariable($name, $own[$name]) }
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
    # A setting the game refused would make the test say more than it did.
    Select-String -Path "$out\$side-stderr.txt" -Pattern '^\[settings\] .*(cannot be|there is no setting)' -ErrorAction SilentlyContinue |
        ForEach-Object { Write-Host "  $($_.Line)"; $ok = $false }
    Select-String -Path "$out\$side-stderr.txt" -Pattern '^\[netplay\] ping' -ErrorAction SilentlyContinue |
        Select-Object -First 1 | ForEach-Object { Write-Host "  $($_.Line)" }
    Select-String -Path "$out\$side-stderr.txt" -Pattern '^\[netplay\]|fatal|desync' -ErrorAction SilentlyContinue |
        Select-Object -Last 6 | ForEach-Object { Write-Host "  $($_.Line)" }
}
if ($Stage) {
    $said = Select-String -Path "$out\host-stderr.txt" -Pattern 'memory card has (\d+) of the (\d+) versus unlocks' | Select-Object -First 1
    if (-not $said -or $said.Matches[0].Groups[1].Value -ne $said.Matches[0].Groups[2].Value) {
        Write-Host "the host does not have every versus unlock, so the stage can be a wrong one: $(if ($said) { $said.Line } else { 'its log does not say' })"
        Write-Host "  delete $card, and the next run makes it again"
        $ok = $false
    }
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
