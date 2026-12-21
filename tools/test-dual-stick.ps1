<#
Test: new players start on the game's Dual Stick controller setting (issue #209).

Runs the game live, hidden, silent, unpaced and at BelowNormal priority, one process at a time,
each in a temporary working folder, so its saves\ folder, its memory card and its settings.txt
are the test's own (never the project's). Checks what the game logs:

  1. A first start (no settings, no memory card): the new player's profile and Guest start on
     Dual Stick, a scripted versus match reaches the on-foot hint, and the hint's controller
     setting is Dual Stick (so the "Modern needs Dual Stick" text does not show).
  2. A second start on those files: no first start, Guest is Dual Stick, settings.txt is the same.
  3. A memory card and no settings file: the controls stay as they were, nothing changes.
  4. A memory card and a settings file with no control lines: nothing changes.
  5. SFASSAULT_PRESET=original on the files of 1: the setting goes, so the next start is the
     game's own (Single Stick).

    .\tools\test-dual-stick.ps1
    .\tools\test-dual-stick.ps1 -Exe C:\path\to\sfassault.exe -Keep    # keep the temporary folder

It needs the disc image, as every run of the game does. The versus script is the one of
tools\netplay-scripts\vs-katina.txt, both players from one process.
#>
param(
    [string] $Exe = 'build\sfassault.exe',
    [int] $ExitAt = 9000,       # submitted frames of the first-start match
    [int] $TimeoutMin = 20,
    [switch] $Keep
)
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
$exePath = (Resolve-Path (Join-Path $project $Exe)).Path
$work = Join-Path ([IO.Path]::GetTempPath()) ('dualstick-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $work | Out-Null

# The versus match of tools\netplay-scripts\vs-katina.txt: the host line, then the joiner's.
$script = $null
foreach ($line in Get-Content (Join-Path $project 'tools\netplay-scripts\vs-katina.txt')) {
    if ($line -match '^\s*host:\s*(.*)$') { $script = $Matches[1].Trim() }
    elseif ($line -match '^\s*join:\s*(.*)$') { $script += ',' + $Matches[1].Trim() }
}
if (-not $script) { throw 'no script in tools\netplay-scripts\vs-katina.txt' }
# The script's press of SR at frame 2540 steps the new profile's Controller Setting by one, a
# step made for the game's Single Stick default. With Dual Stick the default it would step
# away from it, so the test leaves that press out.
$script = $script -replace '(^|,)2540:SR:7(?=,|$)', ''
$script = $script.TrimStart(',')

$padVars = 'SDL_JOYSTICK_HIDAPI', 'SDL_JOYSTICK_RAWINPUT', 'SDL_XINPUT_ENABLED', 'SDL_JOYSTICK_WGI', 'SDL_DIRECTINPUT_ENABLED'
$results = @()
$runNo = 0
function Check([string]$test, [bool]$ok, [string]$what) {
    $script:results += [pscustomobject]@{ Test = $test; Result = $(if ($ok) { 'PASS' } else { 'FAIL' }); Check = $what }
}

# One run: a working folder, the game's arguments, the frame to stop at and the input script.
# Returns what the game wrote to stderr.
function Run-Game([string]$dir, [string]$settings, [int]$stopAt, [string]$pads, [hashtable]$extraEnv = @{}) {
    New-Item -ItemType Directory -Force $dir | Out-Null
    $saved = @{}
    $vars = @('SDL_AUDIODRIVER', 'GCN_INPUT', 'GCN_EXIT_AT_FRAME', 'SFASSAULT_PRESET') + $padVars
    foreach ($v in $vars) { $saved[$v] = [Environment]::GetEnvironmentVariable($v) }
    $env:SDL_AUDIODRIVER = 'dummy'
    foreach ($v in $padVars) { [Environment]::SetEnvironmentVariable($v, '0') }
    $env:GCN_EXIT_AT_FRAME = "$stopAt"
    if ($pads) { $env:GCN_INPUT = $pads } else { Remove-Item Env:GCN_INPUT -ErrorAction SilentlyContinue }
    Remove-Item Env:SFASSAULT_PRESET -ErrorAction SilentlyContinue
    foreach ($k in $extraEnv.Keys) { Set-Item "Env:$k" $extraEnv[$k] }
    $err = Join-Path $dir 'stderr.txt'
    $gameArgs = @('--hidden', '--fast', "--settings=$settings", "--input-log=$dir\inputs")
    $p = Start-Process -FilePath $exePath -ArgumentList $gameArgs -WorkingDirectory $dir -PassThru -WindowStyle Hidden `
        -RedirectStandardError $err -RedirectStandardOutput (Join-Path $dir 'stdout.txt')
    $null = $p.Handle
    try { $p.PriorityClass = 'BelowNormal' } catch {}
    foreach ($v in $vars) { [Environment]::SetEnvironmentVariable($v, $saved[$v]) }
    if (-not $p.WaitForExit($TimeoutMin * 60 * 1000)) {
        Write-Host "pid $($p.Id) still running after $TimeoutMin min: stopping it"
        Stop-Process -Id $p.Id -Force
    }
    Start-Sleep -Milliseconds 500
    $script:runNo++
    if (-not (Test-Path $err)) { return '' }
    Copy-Item $err (Join-Path $dir ('stderr-{0}.txt' -f $script:runNo))   # each run's log is kept
    return (Get-Content $err -Raw)
}

function Count([string]$text, [string]$pattern) { return ([regex]::Matches($text, $pattern)).Count }
function Hash([string]$path) { if (Test-Path $path) { return (Get-FileHash $path).Hash } else { return 'none' } }

# ---- 1. A first start ----
$d1 = Join-Path $work 'first'
$s1 = Join-Path $d1 'settings.txt'
Write-Host '1. first start: no settings, no memory card, a scripted versus match...'
$log = Run-Game $d1 $s1 $ExitAt $script
Check '1 first start' ($log -match '\[settings\] first start') 'it is a first start'
Check '1 first start' ($log -match 'first start: Modern controls') 'Modern controls are applied'
Check '1 first start' ((Count $log 'starts on Dual Stick') -ge 2) 'the log says a new profile and Guest start on Dual Stick'
Check '1 first start' (Test-Path (Join-Path $d1 'saves\memcard_a.raw')) 'the game made its memory card in the temporary saves folder'
Check '1 first start' ([bool]((Get-Content $s1 -ErrorAction SilentlyContinue) -match 'controls\.dual_stick_default\s*=\s*on')) 'settings.txt holds controls.dual_stick_default = on'
Check '1 first start' ($log -match 'modern controls hint at frame \d+ \(Dual Stick\)') 'on foot the hint is the Modern one, and the controller setting is Dual Stick'
Check '1 first start' ($log -notmatch 'modern controls hint at frame \d+ \((Single Stick|R Button Run|unknown)\)') 'the "Modern needs Dual Stick" hint does not show'
$inputLog = Get-ChildItem (Join-Path $d1 'inputs') -Filter inputs.txt -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
Check '1 first start' ([bool]($inputLog -and ((Get-Content $inputLog.FullName) -match '^setting 0 controls\.dual_stick_default on'))) 'the input log holds the setting from frame 0, so a replay boots as the recording did'
$card1 = Join-Path $d1 'saves\memcard_a.raw'
$set1 = Hash $s1

# ---- 2. A second start on those files ----
Write-Host '2. second start on the same files...'
$log = Run-Game $d1 $s1 300 ''
Check '2 second start' ($log -notmatch '\[settings\] first start') 'no first start'
Check '2 second start' ((Count $log 'starts on Dual Stick') -ge 1) 'Guest starts on Dual Stick'
Check '2 second start' ((Hash $s1) -eq $set1) 'settings.txt is the same, byte for byte'

# ---- 3. A memory card and no settings file ----
Write-Host '3. a memory card, no settings file...'
$d3 = Join-Path $work 'card-only'
New-Item -ItemType Directory -Force (Join-Path $d3 'saves') | Out-Null
Copy-Item $card1 (Join-Path $d3 'saves\memcard_a.raw')
$cardHash = Hash (Join-Path $d3 'saves\memcard_a.raw')
$s3 = Join-Path $d3 'settings.txt'
$log = Run-Game $d3 $s3 300 ''
Check '3 card only' ($log -match 'no settings\.txt, but a memory card') 'the controls stay as they were'
Check '3 card only' ($log -notmatch 'starts on Dual Stick') 'no profile or Guest takes Dual Stick'
Check '3 card only' (-not (Test-Path $s3) -or -not [bool]((Get-Content $s3) -match 'dual_stick_default')) 'no controls.dual_stick_default in a settings file'
Check '3 card only' ((Hash (Join-Path $d3 'saves\memcard_a.raw')) -eq $cardHash) 'the memory card is the same, byte for byte'

# ---- 4. A memory card and a settings file with no control lines ----
Write-Host '4. a memory card and a settings file with no control lines...'
$d4 = Join-Path $work 'old-settings'
New-Item -ItemType Directory -Force (Join-Path $d4 'saves') | Out-Null
Copy-Item $card1 (Join-Path $d4 'saves\memcard_a.raw')
$s4 = Join-Path $d4 'settings.txt'
Set-Content -Encoding ascii $s4 'graphics.vsync = off'
$set4 = Hash $s4
$log = Run-Game $d4 $s4 300 ''
Check '4 old settings' ($log -notmatch '\[settings\] first start') 'no first start'
Check '4 old settings' ($log -notmatch 'starts on Dual Stick') 'no profile or Guest takes Dual Stick'
Check '4 old settings' ((Hash $s4) -eq $set4) 'settings.txt is the same, byte for byte'

# ---- 5. The Original preset ----
Write-Host '5. Original preset on the files of test 1...'
# The game saves settings.txt a moment after a change, so the run lasts a while after the press.
$log = Run-Game $d1 $s1 2000 '' @{ SFASSAULT_PRESET = 'original' }
Check '5 Original' ($log -match 'SFASSAULT_PRESET=original pressed') 'the preset was pressed'
Check '5 Original' (-not [bool]((Get-Content $s1 -ErrorAction SilentlyContinue) -match 'dual_stick_default')) 'controls.dual_stick_default is gone from settings.txt'
$log = Run-Game $d1 $s1 300 ''
Check '5 Original' ($log -notmatch 'starts on Dual Stick') 'the next start leaves Guest on the game''s own Single Stick'

$results | Format-Table -AutoSize -Wrap
$failed = @($results | Where-Object { $_.Result -eq 'FAIL' }).Count
if ($Keep) { Write-Host "kept: $work" } else { Remove-Item -Recurse -Force $work }
if ($failed) { Write-Host "FAILED: $failed check(s)"; exit 1 }
Write-Host 'PASSED'
