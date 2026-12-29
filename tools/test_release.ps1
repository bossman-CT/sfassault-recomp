<#
.SYNOPSIS
Test a release ZIP as a player uses it, before it is public.

.DESCRIPTION
  -Part new      extracts the ZIP to a new folder, runs Play.bat, starts the game, runs Play.bat again
  -Part update   builds the older release -From, puts a marker in its saves and settings, and updates
                 it to the ZIP with Play.bat -Update from a list on 127.0.0.1

    python tools\make_release_zip.py --version v1.2.3 --out build\release\pre
    .\tools\test_release.ps1 -Part new -Version v1.2.3
    .\tools\test_release.ps1 -Part update -Version v1.2.3 -From v1.2.2     # can run at the same time

Each part takes about 5 minutes, because it builds the whole game with its own tools. All runs of
the game are hidden and silent. The folders go to -Out and hold a build of the game: they must stay
on this PC. The script deletes them after a pass, unless -Keep is given.

The ZIP itself says if online play is on (SFASSAULT_ONLINE_DEFAULT in its CMakeLists.txt). Both parts
check that the build has that state. When it is on, they also run the network safety tests, the
menu test and one short match with the built game. That takes about 10 minutes more. All of it stays
on 127.0.0.1 with a fake router. The full online matrix is tools\netplay_matrix.py.

It publishes nothing. The project owner decides when a release goes out.
#>
param(
    [Parameter(Mandatory)][ValidateSet('new', 'update')][string]$Part,
    [Parameter(Mandatory)][ValidatePattern('^v\d+\.\d+\.\d+$')][string]$Version,
    [ValidatePattern('^v\d+\.\d+\.\d+$')][string]$From,
    [string]$Zip,           # default: build\release\pre\sfassault-recomp-<Version>.zip
    [string]$Iso,           # default: the image in the main checkout's rom\
    [string]$Out = (Join-Path $env:TEMP 'sfa release test'),   # a space in the path, as many players have
    [int]$Port = 8765,
    [switch]$Keep
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
Push-Location $repo; $main = Split-Path (Resolve-Path (git rev-parse --git-common-dir)).Path; Pop-Location
if (-not $Zip) { $Zip = Join-Path $repo "build\release\pre\sfassault-recomp-$Version.zip" }
$Zip = (Resolve-Path -LiteralPath $Zip).Path
if (-not $Iso) { $Iso = (Get-ChildItem (Join-Path $main 'rom') -File | Where-Object Extension -in '.iso', '.ciso', '.gcm' | Select-Object -First 1).FullName }
if (-not $Iso) { throw "no disc image in $main\rom: use -Iso" }
if ($Part -eq 'update' -and -not $From) { throw '-Part update needs -From, the older release' }
(Get-Process -Id $PID).PriorityClass = 'BelowNormal'   # what it starts inherits this

$base = Join-Path $Out $Part
if (Test-Path $base) { throw "$base exists already. Delete it first." }
[void](New-Item -ItemType Directory $base)
$log = Join-Path $Out "$Part.log"
Set-Content $log '' -Encoding UTF8
$root = "$base\sfassault-recomp"
$script:failed = 0
function Note([string]$text) { $l = "$(Get-Date -Format HH:mm:ss) $text"; Add-Content $log $l -Encoding UTF8; Write-Host $l }
function Check([bool]$ok, [string]$text) { if (-not $ok) { $script:failed++ }; Note "$(if ($ok) { 'PASS' } else { 'FAIL' }) $text" }
function Stop-Test { Note "$($script:failed) failed. The folder $base stays for a look; the log is $log"; exit 1 }

function Invoke-Play([string]$extra) {
    cmd /c "`"$root\Play.bat`" -Iso `"$Iso`" -NoLaunch $extra < nul >> `"$log`" 2>&1"
    $code = $LASTEXITCODE
    Check ($code -eq 0) "Play.bat $extra (exit code $code)"
    if ($code) { Stop-Test }
}
function Start-Hidden([string]$tag) {
    $env:SDL_AUDIODRIVER = 'dummy'; $env:GCN_EXIT_AT_FRAME = '3600'
    [void](New-Item -ItemType Directory -Force "$base\$tag")
    $p = Start-Process "$root\build\sfassault.exe" -WorkingDirectory $root -PassThru -WindowStyle Hidden `
        -RedirectStandardError "$base\$tag\err.txt" -RedirectStandardOutput "$base\$tag\out.txt" `
        -ArgumentList '--hidden', '--fast', '--no-input-log', "`"--dump-dir=$base\$tag`"", '--dump-every=900'
    $null = $p.Handle   # keeps the exit code
    if (-not $p.WaitForExit(240000)) { Stop-Process -Id $p.Id -Force; Check $false "the game (${tag}): no exit after 240 s"; return }
    $n = @(Get-ChildItem "$base\$tag" -Filter 'frame_*.png').Count
    Check ($p.ExitCode -eq 0 -and $n -gt 0) "the game (${tag}): exit code $($p.ExitCode), $n pictures"
}
function Expand-Release([string]$file) {
    & $env:SystemRoot\System32\tar.exe -xf $file -C $base
    if ($LASTEXITCODE) { throw "tar could not extract $file" }
}

# Runs a command in the folder of the release, with its output in a file of its own.
function Invoke-Test([string]$name, [string]$command) {
    $file = "$base\$($name -replace '\W+', '-').txt"
    $t0 = Get-Date
    Push-Location -LiteralPath $root
    try { cmd /c "$command < nul > `"$file`" 2>&1"; $code = $LASTEXITCODE } finally { Pop-Location }
    $last = Get-Content -LiteralPath $file -Tail 1
    if ($code) { Add-Content $log (Get-Content -LiteralPath $file -Tail 40) -Encoding UTF8 }
    Check ($code -eq 0) ('{0} (exit code {1}, {2:N0} s): {3}' -f $name, $code, ((Get-Date) - $t0).TotalSeconds, $last)
}
# The state that the ZIP's own default gives a normal version.
$cmakeLists = & $env:SystemRoot\System32\tar.exe -xOf $Zip sfassault-recomp/CMakeLists.txt
$default = $cmakeLists | Select-String '^set\(SFASSAULT_ONLINE_DEFAULT (ON|OFF)\)' | Select-Object -First 1
if (-not $default) { throw "CMakeLists.txt in $Zip does not say if online play is on (SFASSAULT_ONLINE_DEFAULT)" }
$wantOnline = $default.Matches[0].Groups[1].Value

Note "start $Part, $Version, $((Get-FileHash $Zip).Hash.ToLower()), online play $wantOnline"
if ($Part -eq 'new') {
    Expand-Release $Zip
    Invoke-Play ''
    Start-Hidden 'new'
    $t0 = Get-Date
    Invoke-Play ''
    $s = ((Get-Date) - $t0).TotalSeconds
    Check ($s -lt 60) ('the second start is quick ({0:N0} s)' -f $s)
} else {
    Push-Location $repo
    gh release download $From --pattern '*.zip' --dir $base
    $digest = gh release view $From --json assets --jq '.assets[0].digest'
    Pop-Location
    $old = (Get-ChildItem $base -Filter '*.zip' | Select-Object -First 1).FullName
    if ("sha256:$((Get-FileHash $old).Hash.ToLower())" -ne $digest) { throw "the hash of $From is not GitHub's" }
    Expand-Release $old
    Invoke-Play '-NoUpdateCheck'
    Start-Hidden 'old'
    [void](New-Item -ItemType Directory -Force "$root\saves")
    Set-Content "$root\saves\marker.txt" 'mine'
    Add-Content "$root\settings.txt" '# marker'
    $before = Get-ChildItem "$root\saves", "$root\settings.txt" -Recurse -File | Get-FileHash

    $srv = "$base\srv"; [void](New-Item -ItemType Directory $srv); Copy-Item -LiteralPath $Zip $srv
    $name = Split-Path $Zip -Leaf
    $rel = @{ tag_name = $Version; draft = $false; prerelease = $true; body = 'test'
              assets = @(@{ name = $name; browser_download_url = "http://127.0.0.1:$Port/$name"; digest = 'sha256:' + (Get-FileHash $Zip).Hash.ToLower() }) }
    [IO.File]::WriteAllText("$srv\releases", '[' + ($rel | ConvertTo-Json -Depth 5) + ']')
    $http = Start-Process python -PassThru -WindowStyle Hidden -RedirectStandardError "$base\http.txt" `
        -ArgumentList '-I', '-m', 'http.server', "$Port", '--bind', '127.0.0.1', '--directory', "`"$srv`""
    $env:SFASSAULT_UPDATE_API = "http://127.0.0.1:$Port/releases"
    try { Invoke-Play '-Update' } finally { Stop-Process -Id $http.Id -ErrorAction SilentlyContinue; Remove-Item Env:SFASSAULT_UPDATE_API }
    foreach ($b in $before) {
        $same = (Test-Path -LiteralPath $b.Path) -and (Get-FileHash -LiteralPath $b.Path).Hash -eq $b.Hash
        Check $same "the update keeps $($b.Path.Substring($root.Length + 1))"
    }
    Start-Hidden 'updated'
}
$line = Get-Content "$root\VERSION.txt" -TotalCount 1
Check ($line -match "^sfassault-recomp $([regex]::Escape($Version)) ") "VERSION.txt: $line"
Check (-not (Test-Path "$root\.update")) 'no .update folder is left'
$list = Get-Content "$root\FILES.txt"
$missing = @($list | Where-Object { -not (Test-Path -LiteralPath "$root\$_") })
Check ($list.Count -gt 0 -and -not $missing) "$($list.Count) files listed, $($missing.Count) missing"
$online = (Select-String '^GCN_NETPLAY_ONLINE:BOOL=(.*)$' "$root\build\CMakeCache.txt").Matches.Groups[1].Value
Check ($online -eq $wantOnline) "online play is $online, and the ZIP's default is $wantOnline"
Remove-Item Env:GCN_EXIT_AT_FRAME -ErrorAction SilentlyContinue   # Start-Hidden's; the tests set their own
$exe = "$root\build\sfassault.exe"
if ($wantOnline -eq 'ON') {
    # The menu test has a fixed port, so the two parts take turns.
    $turn = New-Object Threading.Mutex $false, 'sfassault-test-release-online'
    try { [void]$turn.WaitOne() } catch [Threading.AbandonedMutexException] {}
    try {
        Invoke-Test 'join codes' "`"$exe`" --netplay-code-test"
        Invoke-Test 'a stranger at the port' "`"$exe`" --netplay-squat-test"
        Invoke-Test 'damaged packets' "`"$exe`" --netplay-fuzz=1000000"
        Invoke-Test 'damaged router answers' "`"$exe`" --netplay-portmap-fuzz=300000"
        Invoke-Test 'fake router' "python gcn-recomp\tools\fake_router.py `"$exe`""
        Invoke-Test 'online menu' "python gcn-recomp\tools\netplay_menu_test.py `"$exe`" build\netplay\menu"
        Invoke-Test 'a match' 'python tools\netplay_matrix.py 60-corneria'
    } finally { $turn.ReleaseMutex() }
} else {
    # The program itself, not only the cache. The addresses keep the question on this PC if it is wrong.
    $env:GCN_PORTMAP_SSDP = '127.0.0.1:9'; $env:GCN_PORTMAP_GATEWAY = '127.0.0.1:9'
    cmd /c "`"$exe`" --netplay-portmap-test=7000 < nul > `"$base\online-off.txt`" 2>&1"
    Remove-Item Env:GCN_PORTMAP_SSDP, Env:GCN_PORTMAP_GATEWAY
    Check ([bool](Select-String -LiteralPath "$base\online-off.txt" -SimpleMatch 'plays netplay on this PC only' -Quiet)) 'the game refuses to ask a router'
}
if ($script:failed) { Stop-Test }
if (-not $Keep) { Remove-Item -Recurse -Force -LiteralPath $base }
Note "done $Part, all passed"
