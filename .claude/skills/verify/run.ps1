<#
.SYNOPSIS
The checks of the verify skill (SKILL.md beside this file).

.DESCRIPTION
  run.ps1 quick     the game data check, the build, and the three regression routes
  run.ps1 units     the unit tests that need no disc
  run.ps1 shot      pictures of a route

All runs of the game are hidden, silent and at BelowNormal priority. The script stops only what it
starts. It works in the checkout that it is in. A new worktree gets the routes and their baselines
as copies from the main checkout, and its build uses the disc image there.

  .\.claude\skills\verify\run.ps1 quick
  .\.claude\skills\verify\run.ps1 shot -Route katina -From 3000
  .\.claude\skills\verify\run.ps1 shot -Route fortuna -From 6000 -To 6300 -Every 30 -Scale 4
  .\.claude\skills\verify\run.ps1 shot -From 6000 -Set graphics.aspect=16:9,graphics.draw_distance=8
  .\.claude\skills\verify\run.ps1 shot -From 6000 -Amd     # on the AMD graphics of this PC

The pictures are game imagery. They stay in build\verify, which git ignores.
#>
param(
    [Parameter(Mandatory, Position = 0)][ValidateSet('quick', 'units', 'shot')][string]$What,
    [string]$Route = 'fortuna',
    [int]$From = 3000,
    [int]$To = 0,            # 0: only the frame -From
    [int]$Every = 60,
    [int]$Scale = 1,
    [string[]]$Set,          # settings, as section.key=value
    [string]$Tag = 'shot',   # the folder in build\verify
    [switch]$Amd,
    [int]$TimeoutMin = 10
)
$ErrorActionPreference = 'Continue'   # git, ninja and the game write progress to stderr
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
Set-Location $root
$main = Split-Path (Resolve-Path (git rev-parse --git-common-dir)).Path   # the main checkout: disc image and routes
$defaultRoutes = 'fortuna', 'katina', 'title-short'
(Get-Process -Id $PID).PriorityClass = 'BelowNormal'   # what it starts inherits this

$Set = @($Set | Where-Object { $_ } | ForEach-Object { $_ -split ',' })   # powershell -File gives a list as one string

$script:results = @()
function Add-Result([string]$name, [bool]$pass, [string]$detail) {
    $script:results += [pscustomobject]@{ Check = $name; Result = $(if ($pass) { 'PASS' } else { 'FAIL' }); Detail = $detail }
}
function Exit-WithResults {
    $script:results | Format-Table -AutoSize -Wrap | Out-String -Width 160 | Write-Host
    if (-not $script:results -or ($script:results | Where-Object Result -ne 'PASS')) { exit 1 }
    exit 0
}

# Wait while another session measures speed, and while the PC has 4 heavy processes or more.
function Wait-ForRoom {
    $quiet = Join-Path $main 'build\quiet-window.txt'
    $said = $false
    while (((Test-Path $quiet) -and ((Get-Date) - (Get-Item $quiet).LastWriteTime).TotalMinutes -lt 75) -or
           @(Get-Process sfassault, ninja -ErrorAction SilentlyContinue).Count -ge 4) {
        if (-not $said) { Write-Host 'Waiting: a quiet window, or 4 heavy processes already run.'; $said = $true }
        Start-Sleep 5
    }
}

function Copy-Route([string]$name) {
    foreach ($kind in 'routes', 'regress') {
        $to = "saves\$kind\$name"; $src = Join-Path $main $to
        if ((Test-Path $to) -or -not (Test-Path $src)) { continue }
        [void](New-Item -ItemType Directory -Force (Split-Path $to))
        Copy-Item -Recurse $src $to
        Write-Host "copied $to from the main checkout"
    }
}

function Invoke-Build {
    $exe = Join-Path $root 'build\sfassault.exe'
    if (Get-Process sfassault -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe }) {
        Add-Result 'build' $false 'the game runs from this folder: close it first, or use a worktree'; return $false
    }
    $iso = Get-ChildItem (Join-Path $main 'rom') -File | Where-Object Extension -in '.iso', '.ciso', '.gcm' | Select-Object -First 1
    if (-not $iso) { Add-Result 'build' $false "no disc image in $main\rom"; return $false }
    [void](New-Item -ItemType Directory -Force build\verify)
    $t0 = Get-Date
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\build.ps1 -Iso $iso.FullName *> build\verify\build.txt
    $ok = $LASTEXITCODE -eq 0
    if (-not $ok) { Get-Content build\verify\build.txt -Tail 25 | Write-Host }
    Add-Result 'build' $ok ('{0:N0} s, log in build\verify\build.txt' -f ((Get-Date) - $t0).TotalSeconds)
    return $ok
}

if ($What -eq 'quick') {
    # New files too: the check without arguments reads only files that git tracks.
    $files = @(git ls-files -co --exclude-standard | Where-Object { (Test-Path -LiteralPath $_ -PathType Leaf) })
    $list = @(git ls-files -o --exclude-standard)
    $out = python tools\check_no_game_data.py 2>&1; $ok = $LASTEXITCODE -eq 0
    if ($ok -and $list) { $out = python tools\check_no_game_data.py @list 2>&1; $ok = $LASTEXITCODE -eq 0 }
    if (-not $ok) { $out | Write-Host }
    Add-Result 'no game data' $ok "$($files.Count) files"
    $out = python gcn-recomp\tools\check_generic.py 2>&1; $ok = $LASTEXITCODE -eq 0
    if (-not $ok) { $out | Write-Host }
    Add-Result 'gcn-recomp is generic' $ok "$($out | Select-Object -Last 1)"

    Wait-ForRoom
    if (-not (Invoke-Build)) { Exit-WithResults }

    # Each route is a process of its own. They run together, and each takes about one core.
    $jobs = foreach ($r in $defaultRoutes) {
        Copy-Route $r
        Wait-ForRoom
        Start-Process powershell -WindowStyle Hidden -PassThru -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-Command',
            "& .\tools\regress.ps1 -Route $r *> build\verify\regress-$r.txt"
        Start-Sleep 2
    }
    $jobs | Wait-Process
    foreach ($r in $defaultRoutes) {
        $line = (Select-String "^$r +(\w+) +(.*)" "build\verify\regress-$r.txt" | Select-Object -Last 1).Matches
        if (-not $line) { Get-Content "build\verify\regress-$r.txt" -Tail 8 | Write-Host; Add-Result "route $r" $false 'no result'; continue }
        # A new baseline compares nothing, so it is not a pass.
        Add-Result "route $r" ($line[0].Groups[1].Value -eq 'SAME') $line[0].Value
    }
    Exit-WithResults
}

if ($What -eq 'units') {
    Wait-ForRoom
    if (-not (Invoke-Build)) { Exit-WithResults }
    $cc = (Select-String '^CMAKE_C_COMPILER:\w+=(.*)$' build\CMakeCache.txt | Select-Object -First 1).Matches.Groups[1].Value
    $env:Path = "$(Split-Path $cc);$env:Path"   # the test programs need the compiler's libraries
    $tests = 'gcn_psq_test', 'gcn_texture_pack_test', 'gcn_texture_cache_test', 'gcn_mods_test', 'sfassault_packs_test'
    # They are not in the default build. An old program tests old code.
    ninja -C build @tests *> build\verify\units.txt
    if ($LASTEXITCODE) { Get-Content build\verify\units.txt -Tail 20 | Write-Host; Add-Result 'build of the tests' $false ''; Exit-WithResults }
    foreach ($t in $tests) {
        $out = & ".\build\$t.exe" 2>&1; $code = $LASTEXITCODE
        if ($code) { $out | Select-Object -Last 15 | Write-Host }
        Add-Result $t ($code -eq 0) "$($out | Select-Object -Last 1)"
    }
    foreach ($t in @(, @('regs_test.py', 'gcn-recomp\tests\regs_test.py', $cc)) + @(, @('test_models.py', 'tools\test_models.py'))) {
        $a = $t[1..($t.Count - 1)]
        $out = python @a 2>&1; $code = $LASTEXITCODE
        if ($code) { $out | Select-Object -Last 15 | Write-Host }
        Add-Result $t[0] ($code -eq 0) "$($out | Select-Object -Last 1)"
    }
    Exit-WithResults
}

# ---- shot ----
if (-not (Test-Path build\sfassault.exe)) { Write-Host 'No build: run "run.ps1 quick" first.'; exit 1 }
Copy-Route $Route
if (-not (Test-Path "saves\routes\$Route\inputs.txt")) { Write-Host "No route $Route in saves\routes."; exit 1 }
if ($To -lt $From) { $To = $From; $Every = $From }
if ($Every -lt 1) { $Every = 1 }
$out = "build\verify\$Tag"
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
[void](New-Item -ItemType Directory -Force $out)
if ($Amd) {
    $dll = Join-Path $main 'build\amd-gl-267-tools\amdgl.dll'
    if (-not (Test-Path $dll)) { Write-Host "No $dll. SKILL.md says what it is."; exit 1 }
    $env:SDL_OPENGL_LIBRARY = $dll
}
$env:SDL_AUDIODRIVER = 'dummy'
$env:GCN_DUMP_RANGE = "$From-$To"
$env:GCN_EXIT_AT_FRAME = "$($To + 30)"
# A replay takes the draw distance only from this variable, not from --set. 1 is Original.
$draw = @($Set) -match '^graphics\.draw_distance=' | Select-Object -Last 1
if ($draw) { $env:SFASSAULT_DRAW_DISTANCE = $draw -replace '^.*=', '' }
elseif (-not $env:SFASSAULT_DRAW_DISTANCE) { $env:SFASSAULT_DRAW_DISTANCE = '1' }
Wait-ForRoom
$a = @("--replay=saves\routes\$Route", '--hidden', '--fast', '--no-input-log', "--scale=$Scale", "--settings=$out\settings.txt",
       '--set=graphics.system_font=rounded_substitute', "--dump-dir=$out", "--dump-every=$Every") + @($Set | ForEach-Object { "--set=$_" })
$p = Start-Process build\sfassault.exe -ArgumentList $a -WorkingDirectory $root -PassThru -NoNewWindow -RedirectStandardOutput "$out\stdout.txt" -RedirectStandardError "$out\stderr.txt"
$null = $p.Handle   # keeps the exit code
if (-not $p.WaitForExit($TimeoutMin * 60000)) { Stop-Process -Id $p.Id -Force; Add-Result 'run' $false "stopped after $TimeoutMin min" }
else { Add-Result 'run' ($p.ExitCode -eq 0) "exit code $($p.ExitCode)" }
$pictures = @(Get-ChildItem $out -Filter 'frame_*.png')
Add-Result 'pictures' ($pictures.Count -gt 0) "$($pictures.Count) in $(Join-Path $root $out)"
$bad = Select-String -Path "$out\stderr.txt" -Pattern 'FATAL|replay has parted' | Select-Object -First 3
Add-Result 'log' (-not $bad) "$($bad.Line -join ' | ')"
if ($Amd) { Add-Result 'on AMD' ([bool](Select-String -Path "$out\stderr.txt" -SimpleMatch '[amdhook] on' -Quiet)) '' }
Exit-WithResults
