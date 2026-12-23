<#
.SYNOPSIS
Play SF Assault Recomp: get the build tools, check your disc, build, then start the game.

.DESCRIPTION
The built game can never be distributed: it contains the game's recompiled code. So each
player builds it on their own PC from their own disc image. This script does all of it:

  1. It asks for your disc image and checks it: Star Fox Assault, USA (GF7E01), revision 0,
     SHA-1 065341b8575adea00fd0a75e389f135d32840423.
  2. It downloads the build tools into tools\toolchain\: LLVM-MinGW, CMake, Ninja and
     Python. Each download has a pinned version and SHA-256. Nothing is installed, and
     PATH and the registry do not change. No administrator rights are necessary.
  3. It builds with tools\build.ps1, the same build as build.bat. Everything the build
     writes stays in the project folder (-Portable).
  4. It starts the game.

Before all of this, it checks GitHub for a newer release, and installs it when you say
yes (see "Updates" below).

Run it again at any time. It skips the steps that are already done. When the game is
built, it starts the game in a few seconds.

Double-click Play.bat in the project folder, or from PowerShell:

  .\tools\play.ps1                    # everything, then start the game
  .\tools\play.ps1 -Iso D:\sfa.iso    # use this disc image
  .\tools\play.ps1 -ChangeDisc        # pick the disc image again
  .\tools\play.ps1 -NoLaunch          # get the tools and build, but do not start the game
  .\tools\play.ps1 -Update            # install a newer release without the question
  .\tools\play.ps1 -NoUpdateCheck     # do not look for a newer release this time

The game's own Help > Update > Update now runs "Play.bat -Update -WaitPid <game>": the
script waits until that game process has closed, then updates.

.NOTES
Updates. One request goes to the GitHub API, without a token and without any data from your
PC, to ask for the newest release. If it is newer than VERSION.txt in this folder, the
script shows the release notes and asks "Install <version> now? [Y/n]". It does nothing
without a yes. After a yes it:

  1. downloads sfassault-recomp-<version>.zip from this project's GitHub release, and
     checks its SHA-256 against the digest that the API gives. If they differ, it deletes
     the file and stops;
  2. extracts it into .update\ and starts the new launcher from there, so the running
     script never changes under itself;
  3. the new launcher gets the build tools and checks the disc, then copies the new files
     over the old ones. It keeps a backup of every file that it replaces or deletes. It
     deletes only files that the old release's FILES.txt lists and that the new release
     does not have. It never touches saves\, settings.txt, controls.txt, launcher.txt,
     rom\, tools\toolchain\ and build\;
  4. builds the game. If the build fails, it restores the backup, builds the old version
     again and starts that. If the build passes, it deletes the backup.

If anything fails, the old version still starts. No internet: the check stops after 5
seconds without a message. A Git checkout, or a folder without VERSION.txt, never updates
itself: the script only says that a newer release exists.

An online test version (its VERSION.txt says online-test-<n>) never becomes a normal version by
itself, and a normal version never becomes an online test version. A test version offers only a
newer test version, and says when a newer normal version exists. Test versions have tags such as
online-test-1. Every launcher and every game since v0.2.0 takes only tags such as v0.3.1 as
releases, so it passes over them.

To turn the check off, run with -NoUpdateCheck, or put this line in launcher.txt:

  check_updates = false

Test hooks (for developers): the environment variable SFASSAULT_UPDATE_API replaces the
URL of the releases list, and then the download may come from any host.
SFASSAULT_PLAY_ARGS holds extra command-line arguments for the game.
#>
param([string]$Iso, [switch]$ChangeDisc, [switch]$NoLaunch, [switch]$Update, [switch]$NoUpdateCheck,
      [string]$InstallUpdate,  # -InstallUpdate: only for the launcher's own use
      [int]$WaitPid)           # -WaitPid: the game that started this script, to wait for
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'  # Invoke-WebRequest is very slow with its progress bar.
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root
# build.ps1 is in tools\. $PSScriptRoot is .update\ while an update is installing.
$toolsPath = Join-Path $root 'tools'

$script:pendingUpdate = $false  # True from the moment the new files are in place until the build passes.
function Say([string]$text, [string]$color = 'Gray') { Write-Host $text -ForegroundColor $color }
function Fail([string]$text) {
    Say ''; Say $text 'Red'
    if ($script:pendingUpdate) { Undo-Update }
    exit 1
}

# The tools, pinned. Each SHA-256 comes from the official release page: the GitHub release
# asset digests for LLVM-MinGW and Ninja, cmake-4.4.4-SHA-256.txt for CMake, and
# python.org's release page for Python. These are the versions in README.md, "Building".
$toolchain = @(
    @{ Name = 'LLVM-MinGW'; Version = '20261020'; Size = '182 MB'
       Url = 'https://github.com/mstorsjo/llvm-mingw/releases/download/20261020/llvm-mingw-20261020-ucrt-x86_64.zip'
       Sha256 = 'fd5462b7f5d93b2ff981fcd3f9c7e427e47f3203c64ea91c27bcc444eebd74cd'
       Bin = 'llvm-mingw-20261020-ucrt-x86_64\bin'; Exe = 'x86_64-w64-mingw32-clang.exe' }
    @{ Name = 'CMake'; Version = '4.4.4'; Size = '52 MB'
       Url = 'https://github.com/Kitware/CMake/releases/download/v4.4.4/cmake-4.4.4-windows-x86_64.zip'
       Sha256 = 'bace36e94b31c68ab6fa295f26dfa11219e0701cf7c94b0284a7d1cb13dac536'
       Bin = 'cmake-4.4.4-windows-x86_64\bin'; Exe = 'cmake.exe' }
    @{ Name = 'Ninja'; Version = '1.13.2'; Size = '0.3 MB'
       Url = 'https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip'
       Sha256 = '07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65'
       Bin = '.'; Exe = 'ninja.exe' }
    @{ Name = 'Python'; Version = '3.13.15'; Size = '11 MB'
       Url = 'https://www.python.org/ftp/python/3.13.15/python-3.13.15-embed-amd64.zip'
       Sha256 = 'd1f04d990aee1253d8569e8e5104e30fa9f5fa830899f14843448872d936a2cf'
       Bin = '.'; Exe = 'python.exe' }
)
$toolDir = Join-Path $root 'tools\toolchain'
$discFile = Join-Path $root 'rom\disc-path.txt'

Say 'SF Assault Recomp' 'Cyan'
Say ''

# The game started this script and is closing: wait for it, so the build can replace its files.
if ($WaitPid -gt 0 -and (Get-Process -Id $WaitPid -ErrorAction SilentlyContinue)) {
    Say 'Waiting for the game to close...'
    Wait-Process -Id $WaitPid -Timeout 60 -ErrorAction SilentlyContinue
}

# ---- 0. Updates ----
# Windows' own tar.exe (Windows 10 1803 and later) extracts a ZIP much faster than
# Expand-Archive. Git's tar.exe can't read ZIP files, so use the full path.
$tar = Join-Path $env:SystemRoot 'System32\tar.exe'
$curl = Join-Path $env:SystemRoot 'System32\curl.exe'
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

$repoApi = 'https://api.github.com/repos/bossman-CT/sfassault-recomp/releases?per_page=20'
$repoDownload = 'https://github.com/bossman-CT/sfassault-recomp/releases/download/'
$testMode = [bool]$env:SFASSAULT_UPDATE_API  # test hook: see .NOTES
if ($testMode) { $repoApi = $env:SFASSAULT_UPDATE_API }
$updDir = Join-Path $root '.update'
$updState = Join-Path $updDir 'state.txt'      # 'installing' or 'installed', while a backup exists
$updBackup = Join-Path $updDir 'backup'        # backup\files\<path>: the old files; backup\added.txt: new files
$updAdded = Join-Path $updBackup 'added.txt'
$updProblem = $false

# The update never writes or deletes these, even if the new ZIP has them.
$protectedDirs = @('saves/', 'rom/', 'build/', 'textures/', 'mods/', 'tools/toolchain/', '.update/', '.git/')
$protectedFiles = @('settings.txt', 'settings.txt.tmp', 'controls.txt', 'launcher.txt')
function Test-Protected([string]$rel) {
    $r = $rel.Replace('\', '/').TrimStart('/')
    if ($r -match '(^|/)\.\.(/|$)' -or $r.Contains(':')) { return $true }  # not a path inside this folder
    foreach ($p in $protectedDirs) { if ($r.StartsWith($p, [StringComparison]::OrdinalIgnoreCase)) { return $true } }
    foreach ($f in $protectedFiles) { if ($r -ieq $f) { return $true } }
    return $false
}

function Get-FullPath([string]$rel) { Join-Path $root $rel.Replace('/', '\') }

# Remove the folders that a deleted or undone file leaves empty, up to the project folder.
function Remove-EmptyParents([string]$rel) {
    $parent = $rel.Replace('\', '/')
    while ($parent.Contains('/')) {
        $parent = $parent.Substring(0, $parent.LastIndexOf('/'))
        if (Test-Protected "$parent/") { return }
        $dir = Get-FullPath $parent
        if (-not (Test-Path -LiteralPath $dir -PathType Container)) { continue }
        if (Get-ChildItem -LiteralPath $dir -Force | Select-Object -First 1) { return }
        Remove-Item -LiteralPath $dir -Force
    }
}

function Read-LauncherConfig {
    $cfg = @{}
    $f = Join-Path $root 'launcher.txt'
    if (Test-Path -LiteralPath $f) {
        foreach ($line in Get-Content -LiteralPath $f) {
            if ($line -match '^\s*([A-Za-z_]+)\s*=\s*([^#;]*?)\s*([#;].*)?$') { $cfg[$Matches[1].ToLower()] = $Matches[2].ToLower() }
        }
    }
    return $cfg
}

# 'v0.1.2' gives 0.1.2. A build after a release has a longer name, 'v0.1.2-3-gabc1234':
# it counts as 0.1.2. Any other name gives $null.
function ConvertTo-ReleaseVersion([string]$name, [bool]$exact) {
    $pattern = if ($exact) { '^v(\d+)\.(\d+)\.(\d+)$' } else { '^v(\d+)\.(\d+)\.(\d+)(-\d+-g[0-9a-f]+)?$' }
    if ($name -match $pattern) { return [version]"$($Matches[1]).$($Matches[2]).$($Matches[3])" }
    return $null
}

# 'online-test-2' gives 2: an online test version. Any other name gives $null.
function ConvertTo-TestNumber([string]$name) {
    if ($name -match '^online-test-(\d{1,6})$') { return [int]$Matches[1] }
    return $null
}

# The version of this folder: VERSION.txt from the release ZIP, or for a Git checkout the
# newest tag that the checkout has.
function Get-LocalVersionName([bool]$checkout) {
    $f = Join-Path $root 'VERSION.txt'
    if (-not $checkout) {
        if (Test-Path -LiteralPath $f) {
            $line = Get-Content -LiteralPath $f -TotalCount 1
            if ($line -match '^sfassault-recomp\s+(\S+)') { return $Matches[1] }
        }
        return $null
    }
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { return $null }
    try {
        $tag = (& git -C $root describe --tags --match 'v[0-9]*' --abbrev=0 2>$null | Select-Object -First 1)
        if ($LASTEXITCODE -eq 0) { return $tag }
    } catch { }
    return $null
}

# Get a web page or a file. It never throws: the result says whether it worked.
function Get-WebFile([string]$url, [string]$file, [bool]$quick) {
    try {
        if (Test-Path $curl) {
            $a = @('-fL', '--connect-timeout', '5')
            if (-not $testMode) { $a += @('--proto', '=https', '--proto-redir', '=https') }
            if ($quick) { $a += @('-s', '--max-time', '5') } else { $a += @('--retry', '2', '--speed-limit', '1000', '--speed-time', '30', '--progress-bar') }
            & $curl @a -o $file $url | Out-Host
            if ($LASTEXITCODE -ne 0) { throw "curl exit code $LASTEXITCODE" }
        } else {
            Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $file -TimeoutSec $(if ($quick) { 5 } else { 600 })
        }
        return $true
    } catch {
        Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue
        return $false
    }
}

# The newest normal release and the newest online test version, as the API returns them ($null
# for one that the list does not have), or $null without an answer. All releases can be
# pre-releases, so this reads the list: /releases/latest never returns a pre-release.
function Find-NewestReleases {
    [void](New-Item -ItemType Directory -Force $updDir)
    $file = Join-Path $updDir 'releases.json'
    if (-not (Get-WebFile $repoApi $file $true)) { return $null }
    try {
        # Windows PowerShell 5.1 returns a JSON array as one object: foreach reads its items.
        $list = ConvertFrom-Json -InputObject ([IO.File]::ReadAllText($file, [Text.Encoding]::UTF8))
    } catch { return $null } finally { Remove-Item -LiteralPath $file -ErrorAction SilentlyContinue }
    $best = $null; $bestVersion = $null; $test = $null; $testNumber = 0
    foreach ($r in $list) {
        if ($r.draft) { continue }
        $v = ConvertTo-ReleaseVersion ([string]$r.tag_name) $true
        if ($v -and (-not $bestVersion -or $v -gt $bestVersion)) { $best = $r; $bestVersion = $v }
        $n = ConvertTo-TestNumber ([string]$r.tag_name)
        if ($n -and $n -gt $testNumber) { $test = $r; $testNumber = $n }
    }
    return @{ Normal = $best; Test = $test }
}

# The first lines of the release notes, without the markdown.
function Show-ReleaseNotes([string]$body) {
    $shown = 0
    foreach ($line in ($body -split "`r?`n")) {
        $t = $line.Trim()
        if (-not $t -or $t.StartsWith('>') -or $t.StartsWith('#') -or $t.StartsWith('---') -or $t.StartsWith('|')) { continue }
        $t = ($t -replace '[`*]', '') -replace '[^\x20-\x7E]', ''
        if ($t.Length -gt 100) { $t = $t.Substring(0, 97) + '...' }
        Say "    $t"
        if (++$shown -ge 6) { break }
    }
}

function Stop-Update([string]$why) {
    $script:updProblem = $true
    Say ''
    Say "The update stopped: $why" 'Yellow'
    Say 'Nothing changed. The game starts as it is.' 'Yellow'
    Say ''
}

# Download, check and extract a release into .update\new. Return the folder with the new
# files, or $null (after it says why).
function Get-ReleasePackage($rel) {
    $tag = [string]$rel.tag_name
    $name = "sfassault-recomp-$tag.zip"
    $asset = @($rel.assets) | Where-Object { $_.name -eq $name } | Select-Object -First 1
    if (-not $asset) { Stop-Update "release $tag has no file named $name."; return $null }
    $digest = [string]$asset.digest
    if ($digest -match '^sha256:([0-9a-fA-F]{64})$') { $sha = $Matches[1] }
    else { Stop-Update "release $tag has no SHA-256 digest, so the file cannot be checked."; return $null }
    $url = [string]$asset.browser_download_url
    if (-not $testMode -and $url -ne "$repoDownload$tag/$name") { Stop-Update "the download address is not on this project's GitHub release page."; return $null }

    if (Test-Path -LiteralPath $updDir) { Remove-Item -LiteralPath $updDir -Recurse -Force }
    [void](New-Item -ItemType Directory -Force $updDir)
    $zip = Join-Path $updDir $name
    Say "Downloading $name..."
    if (-not (Get-WebFile $url "$zip.part" $false)) {
        Stop-Update "the download failed. Check your internet connection."; return $null
    }
    $got = (Get-FileHash -Algorithm SHA256 -LiteralPath "$zip.part").Hash
    if ($got -ne $sha) {
        Remove-Item -LiteralPath "$zip.part" -ErrorAction SilentlyContinue
        Stop-Update ("the downloaded file is not the expected file.`n" +
                     "  SHA-256 expected: $($sha.ToLower())`n  SHA-256 received: $($got.ToLower())`n" +
                     'The file was deleted. If this happens again, please report it in an issue.')
        return $null
    }
    Move-Item -Force "$zip.part" $zip
    Say 'The file is correct (SHA-256). Extracting...'
    $new = Join-Path $updDir 'new'
    [void](New-Item -ItemType Directory -Force $new)
    if (Test-Path $tar) {
        & $tar -xf $zip -C $new | Out-Host
        if ($LASTEXITCODE -ne 0) { Stop-Update 'the file did not extract.'; return $null }
    } else {
        try { Expand-Archive -LiteralPath $zip -DestinationPath $new } catch { Stop-Update 'the file did not extract.'; return $null }
    }
    Remove-Item -LiteralPath $zip -ErrorAction SilentlyContinue
    $tree = Join-Path $new 'sfassault-recomp'
    $launcher = Join-Path $tree 'tools\play.ps1'
    if (-not (Test-Path -LiteralPath $launcher) -or -not (Test-Path -LiteralPath (Join-Path $tree 'VERSION.txt'))) {
        Stop-Update 'the file does not look like a release of this game.'; return $null
    }
    # The version that the player said yes to, and no other: a normal release never installs an
    # online test version.
    if ((Get-Content -LiteralPath (Join-Path $tree 'VERSION.txt') -TotalCount 1) -notmatch "^sfassault-recomp $([regex]::Escape($tag)) ") {
        Stop-Update "the file is not $tag."; return $null
    }
    if (-not (Select-String -LiteralPath $launcher -Pattern 'InstallUpdate' -SimpleMatch -Quiet)) {
        Stop-Update 'the new launcher cannot install updates.'; return $null
    }
    return $tree
}

# Copy a file that the update replaces or deletes into the backup.
function Save-ToBackup([string]$rel) {
    $from = Get-FullPath $rel
    if (-not (Test-Path -LiteralPath $from -PathType Leaf)) { return }
    $to = Join-Path (Join-Path $updBackup 'files') $rel.Replace('/', '\')
    [void](New-Item -ItemType Directory -Force (Split-Path $to -Parent))
    Copy-Item -LiteralPath $from -Destination $to -Force
}

function Test-SameFile([string]$a, [string]$b) {
    if ((Get-Item -LiteralPath $a).Length -ne (Get-Item -LiteralPath $b).Length) { return $false }
    return (Get-FileHash -Algorithm SHA256 -LiteralPath $a).Hash -eq (Get-FileHash -Algorithm SHA256 -LiteralPath $b).Hash
}

# Put the new files in place. The backup keeps every file that this replaces or deletes.
# New and changed files get the time of now, so the build sees them as changed.
function Install-Update([string]$src) {
    $src = (Resolve-Path -LiteralPath $src).Path.TrimEnd('\')
    [void](New-Item -ItemType Directory -Force (Join-Path $updBackup 'files'))
    Set-Content -LiteralPath $updState -Value 'installing' -Encoding ASCII
    $script:pendingUpdate = $true
    Set-Content -LiteralPath $updAdded -Value '' -Encoding ASCII

    $newFiles = @(Get-ChildItem -LiteralPath $src -Recurse -File -Force | ForEach-Object { $_.FullName.Substring($src.Length + 1).Replace('\', '/') })
    $newSet = @{}; foreach ($f in $newFiles) { $newSet[$f.ToLower()] = $true }

    # Delete only the files that the old release shipped and the new one does not. An old
    # release without FILES.txt: delete nothing.
    $oldList = Join-Path $root 'FILES.txt'
    $deleted = 0
    if (Test-Path -LiteralPath $oldList) {
        foreach ($f in (Get-Content -LiteralPath $oldList)) {
            $f = $f.Trim()
            if (-not $f -or $newSet.ContainsKey($f.ToLower()) -or (Test-Protected $f)) { continue }
            if (Test-Path -LiteralPath (Get-FullPath $f) -PathType Leaf) {
                Save-ToBackup $f
                Remove-Item -LiteralPath (Get-FullPath $f) -Force
                Remove-EmptyParents $f
                $deleted++
            }
        }
    }

    # VERSION.txt and FILES.txt last: they say which version this folder is.
    $order = @($newFiles | Where-Object { $_ -ne 'VERSION.txt' -and $_ -ne 'FILES.txt' }) + @($newFiles | Where-Object { $_ -eq 'FILES.txt' -or $_ -eq 'VERSION.txt' })
    $copied = 0
    foreach ($f in $order) {
        if (Test-Protected $f) { continue }
        $from = Join-Path $src $f.Replace('/', '\')
        $to = Get-FullPath $f
        if (Test-Path -LiteralPath $to -PathType Leaf) {
            if (Test-SameFile $from $to) { continue }
            Save-ToBackup $f
        } else {
            Add-Content -LiteralPath $updAdded -Value $f -Encoding UTF8
        }
        [void](New-Item -ItemType Directory -Force (Split-Path $to -Parent))
        Copy-Item -LiteralPath $from -Destination $to -Force
        (Get-Item -LiteralPath $to).LastWriteTime = Get-Date
        $copied++
    }
    Set-Content -LiteralPath $updState -Value 'installed' -Encoding ASCII
    Say "Installed the new files: $copied copied, $deleted deleted. The backup stays until the build passes." 'Green'
}

# Put the old files back and remove the new ones. Restored files get the time of now,
# because the build's output no longer matches them.
function Undo-Update {
    $script:pendingUpdate = $false
    if (-not (Test-Path -LiteralPath $updBackup)) { return }
    Say 'Restoring the old version...' 'Yellow'
    if (Test-Path -LiteralPath $updAdded) {
        foreach ($f in (Get-Content -LiteralPath $updAdded)) {
            if (-not $f.Trim() -or (Test-Protected $f)) { continue }
            $p = Get-FullPath $f
            if (Test-Path -LiteralPath $p -PathType Leaf) { Remove-Item -LiteralPath $p -Force; Remove-EmptyParents $f }
        }
    }
    $files = Join-Path $updBackup 'files'
    if (Test-Path -LiteralPath $files) {
        $base = (Resolve-Path -LiteralPath $files).Path.TrimEnd('\')
        foreach ($b in (Get-ChildItem -LiteralPath $files -Recurse -File -Force)) {
            $rel = $b.FullName.Substring($base.Length + 1).Replace('\', '/')
            if (Test-Protected $rel) { continue }
            $to = Get-FullPath $rel
            [void](New-Item -ItemType Directory -Force (Split-Path $to -Parent))
            Copy-Item -LiteralPath $b.FullName -Destination $to -Force
            (Get-Item -LiteralPath $to).LastWriteTime = Get-Date
        }
    }
    # The download goes too. This can remove the folder that holds the running launcher; the
    # script is already in memory.
    Remove-Item -LiteralPath $updDir -Recurse -Force -ErrorAction SilentlyContinue
    Say 'The old version is back.' 'Yellow'
}

# An earlier update that did not finish (the window was closed, or the PC stopped).
$resumeUpdate = $false
if (-not $InstallUpdate -and (Test-Path -LiteralPath $updState)) {
    if ((Get-Content -LiteralPath $updState -TotalCount 1).Trim() -eq 'installed') {
        # All files are in place and the build did not pass yet: build now. If it fails, undo.
        Say 'An earlier update did not finish. Building it now.' 'Yellow'
        $script:pendingUpdate = $true; $resumeUpdate = $true
    } else {
        Say 'An earlier update stopped while it copied files.' 'Yellow'
        Undo-Update
    }
} elseif (-not $InstallUpdate -and (Test-Path -LiteralPath $updDir)) {
    Remove-Item -LiteralPath $updDir -Recurse -Force -ErrorAction SilentlyContinue  # a download that stopped
}

$thisVersion = Get-LocalVersionName $false
if (-not $InstallUpdate -and (ConvertTo-TestNumber $thisVersion)) {
    Say "This is $thisVersion, an early test of online versus. It is not a normal release." 'Yellow'
    Say 'You and your friend need the same test version. The guide is docs\online-test.md.'
    Say ''
}

$config = Read-LauncherConfig
$checkUpdates = -not $NoUpdateCheck -and ($Update -or @('false', 'no', 'off', '0') -notcontains $config['check_updates'])
if ($InstallUpdate -or $resumeUpdate) { $checkUpdates = $false }
if ($checkUpdates) {
    $checkout = (Test-Path -LiteralPath (Join-Path $root '.git')) -or -not (Test-Path -LiteralPath (Join-Path $root 'VERSION.txt'))
    $localName = Get-LocalVersionName $checkout
    $local = if ($localName) { ConvertTo-ReleaseVersion $localName $false }
    $localTest = ConvertTo-TestNumber $localName
    if ($testMode) { Say "Update test mode: $repoApi" 'DarkYellow' }
    $newest = Find-NewestReleases
    $rel = if ($newest) { if ($localTest) { $newest.Test } else { $newest.Normal } }
    if ($localTest -and $newest -and $newest.Normal) {
        # Only a message: this folder stays the test version.
        $base = if ((Get-Content -LiteralPath (Join-Path $root 'VERSION.txt') -Raw) -match 'made after release (v[\d.]+)') { ConvertTo-ReleaseVersion $Matches[1] $true }
        $normalTag = [string]$newest.Normal.tag_name
        if ($base -and (ConvertTo-ReleaseVersion $normalTag $true) -gt $base) {
            Say "A newer normal version exists: $normalTag. This folder stays an online test version." 'Yellow'
            Say "To play ${normalTag}, download its ZIP into a new folder: https://github.com/bossman-CT/sfassault-recomp/releases"
            Say ''
        }
    }
    if (-not (Test-Path -LiteralPath $updState) -and (Test-Path -LiteralPath $updDir)) { Remove-Item -LiteralPath $updDir -Recurse -Force -ErrorAction SilentlyContinue }
    if ($newest -and -not $rel -and $localTest) {
        if ($Update) { Say "There is no newer online test version. You have $localName." 'Green'; Say '' }
    } elseif (-not $rel) {
        if ($Update) { Say 'Could not check for a newer release (no connection to GitHub). The game starts as it is.' 'Yellow'; Say '' }
    } elseif (-not $local -and -not $localTest) {
        if ($Update) { Say 'Could not tell which version this folder is, so it cannot check for a newer release.' 'Yellow'; Say '' }
    } else {
        $tag = [string]$rel.tag_name
        $isNewer = if ($localTest) { (ConvertTo-TestNumber $tag) -gt $localTest } else { (ConvertTo-ReleaseVersion $tag $true) -gt $local }
        if (-not $isNewer) {
            if ($Update) { Say "You have the newest $(if ($localTest) { 'online test version' } else { 'release' }) ($localName)." 'Green'; Say '' }
        } elseif ($checkout) {
            Say "A newer release exists: $tag. This folder is a Git checkout, so Play.bat does not update it." 'Yellow'
            Say 'Run "git pull" and update the submodules, or download the release ZIP.' 'Yellow'
            Say ''
        } else {
            Say "A new $(if ($localTest) { 'online test version' } else { 'release' }) is available." 'Yellow'
            Say "  You have:  $localName"
            Say "  New:       $tag"
            if ($rel.body) { Say '  What is new:'; Show-ReleaseNotes ([string]$rel.body) }
            if ($localTest) { Say '  You and your friend need the same version. Install it when your friend does so too.' 'White' }
            Say ''
            $yes = $Update
            if ($Update) {
                Say "Installing $tag (-Update)."
            } else {
                # Enter alone keeps a test version: the friend may still have the same one.
                Write-Host "Install $tag now? $(if ($localTest) { '[y/N]' } else { '[Y/n]' }) " -NoNewline -ForegroundColor White
                $answer = [Console]::In.ReadLine()  # $null at the end of the input: that is no
                $yes = ($null -ne $answer) -and ($answer.Trim() -match $(if ($localTest) { '^(y|yes)$' } else { '^(y|yes)?$' }))
                if (-not $yes) {
                    Say 'Not now. The game starts as it is.'
                    Say 'To stop this question, run Play.bat -NoUpdateCheck, or put "check_updates = false" in launcher.txt.' 'DarkGray'
                    Say ''
                }
            }
            if ($yes) {
                $tree = Get-ReleasePackage $rel
                if ($tree) {
                    # The new launcher runs from a copy, so this script does not change while it runs.
                    $next = Join-Path $updDir 'play-new.ps1'
                    Copy-Item -LiteralPath (Join-Path $tree 'tools\play.ps1') -Destination $next -Force
                    $a = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $next, '-InstallUpdate', $tree)
                    if ($Iso) { $a += @('-Iso', $Iso) }
                    if ($ChangeDisc) { $a += '-ChangeDisc' }
                    if ($NoLaunch) { $a += '-NoLaunch' }
                    & powershell.exe @a
                    exit $LASTEXITCODE
                }
                if (Test-Path -LiteralPath $updDir) { Remove-Item -LiteralPath $updDir -Recurse -Force -ErrorAction SilentlyContinue }
            }
        }
    }
    if ($updProblem) { Start-Sleep -Seconds 5 }  # a double-clicked window closes when the game starts
}

# ---- 1. The disc ----
function Test-Disc([string]$path) {
    $a = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $toolsPath 'build.ps1'), '-DiscOnly')
    if ($path) { $a += @('-Iso', $path) }
    & powershell.exe @a | Out-Host  # its output is for the player, not the return value
    return $LASTEXITCODE -eq 0
}

function Select-Disc {
    Add-Type -AssemblyName System.Windows.Forms
    $d = New-Object System.Windows.Forms.OpenFileDialog
    $d.Title = 'Select your Star Fox Assault (USA) disc image'
    $d.Filter = 'GameCube disc image (*.iso; *.gcm; *.ciso)|*.iso;*.gcm;*.ciso|All files (*.*)|*.*'
    if ($d.ShowDialog() -ne 'OK') { return $null }
    return $d.FileName
}

$remembered = if (Test-Path $discFile) { (Get-Content $discFile -TotalCount 1).Trim() }
$inRom = @(Get-ChildItem (Join-Path $root 'rom') -File -ErrorAction SilentlyContinue |
           Where-Object { $_.Extension -in '.iso', '.gcm', '.ciso' })
$disc = $null
if ($Iso) {
    $disc = (Resolve-Path -LiteralPath $Iso -ErrorAction SilentlyContinue).Path
    if (-not $disc) { Fail "Disc image not found: $Iso" }
} elseif (-not $ChangeDisc -and $remembered -and (Test-Path -LiteralPath $remembered)) {
    $disc = $remembered
} elseif (-not $ChangeDisc -and $inRom) {
    $disc = ''  # build.ps1 finds it in rom\.
} else {
    Say 'Select your disc image in the window that opens.' 'White'
    Say 'Use your own dump of Star Fox Assault, USA (GF7E01). README.md, "Getting your game files", tells how.'
    Say 'Keep the disc image where it is. The game reads it each time it starts.'
    $disc = Select-Disc
    if (-not $disc) { Fail 'No disc image selected. Run Play.bat again to select one.' }
}
if (-not (Test-Disc $disc)) {
    if ($disc -and $disc -eq $remembered) { Remove-Item $discFile -ErrorAction SilentlyContinue }
    Fail 'Wrong disc. Run Play.bat again and select your Star Fox Assault (USA, GF7E01) disc image.'
}
if ($disc -and $disc -ne $remembered) {
    [void](New-Item -ItemType Directory -Force (Split-Path $discFile))
    Set-Content -Path $discFile -Value $disc -Encoding UTF8
}

# ---- 2. The tools ----
function Get-Download($t, [string]$file) {
    if (Test-Path $curl) {
        & $curl -fL --retry 3 --progress-bar -o $file $t.Url | Out-Host
        if ($LASTEXITCODE -ne 0) { throw "curl exit code $LASTEXITCODE" }
    } else {
        Invoke-WebRequest -UseBasicParsing -Uri $t.Url -OutFile $file
    }
}

function Install-Tool($t) {
    $dest = Join-Path $toolDir "$($t.Name.ToLower())-$($t.Version)"
    $ok = Join-Path $dest '.sha256'
    if ((Test-Path $ok) -and (Get-Content $ok -TotalCount 1) -eq $t.Sha256 -and
        (Test-Path (Join-Path $dest (Join-Path $t.Bin $t.Exe)))) {
        return (Resolve-Path (Join-Path $dest $t.Bin)).Path
    }
    $downloads = Join-Path $toolDir 'downloads'
    [void](New-Item -ItemType Directory -Force $downloads)
    $file = Join-Path $downloads ([IO.Path]::GetFileName($t.Url))
    # A download that finished before (and was then stopped) is used again if it is correct.
    $have = (Test-Path $file) -and (Get-FileHash -Algorithm SHA256 $file).Hash -eq $t.Sha256
    if (-not $have) {
        Say "Downloading $($t.Name) $($t.Version) ($($t.Size))..."
        $part = "$file.part"
        Remove-Item $part -ErrorAction SilentlyContinue
        try { Get-Download $t $part } catch {
            Remove-Item $part -ErrorAction SilentlyContinue
            Fail ("Download failed: $($t.Name) $($t.Version) from`n  $($t.Url)`n$($_.Exception.Message)`n" +
                  'Check your internet connection, then run Play.bat again.')
        }
        $sha = (Get-FileHash -Algorithm SHA256 $part).Hash
        if ($sha -ne $t.Sha256) {
            Remove-Item $part -ErrorAction SilentlyContinue
            Fail ("Download failed: $($t.Name) $($t.Version) is not the expected file.`n" +
                  "  SHA-256 expected: $($t.Sha256.ToLower())`n  SHA-256 received: $($sha.ToLower())`n" +
                  'The file was deleted. Run Play.bat again. If this happens again, please report it in an issue.')
        }
        Move-Item -Force $part $file
    }
    Say "Extracting $($t.Name) $($t.Version)..."
    $tmp = "$dest.tmp"
    foreach ($d in $tmp, $dest) { if (Test-Path $d) { Remove-Item -Recurse -Force $d } }
    [void](New-Item -ItemType Directory -Force $tmp)
    if (Test-Path $tar) {
        & $tar -xf $file -C $tmp | Out-Host
        if ($LASTEXITCODE -ne 0) { Fail "Extracting $file failed. Delete tools\toolchain and run Play.bat again." }
    } else {
        Expand-Archive -LiteralPath $file -DestinationPath $tmp
    }
    # The embeddable Python's ._pth file keeps a script's own folder off sys.path, and the
    # build's scripts import the modules next to them. Without the file, Python acts like
    # a normal installation.
    Get-ChildItem $tmp -Filter 'python*._pth' | Remove-Item
    Rename-Item $tmp (Split-Path $dest -Leaf)
    if (-not (Test-Path (Join-Path $dest (Join-Path $t.Bin $t.Exe)))) {
        Fail "$($t.Name) $($t.Version) has no $($t.Exe) after extracting. Please report this in an issue."
    }
    Set-Content -Path $ok -Value $t.Sha256 -Encoding ASCII
    Remove-Item $file
    return (Resolve-Path (Join-Path $dest $t.Bin)).Path
}

$bins = @()
foreach ($t in $toolchain) { $bins += Install-Tool $t }
Say "Tools: LLVM-MinGW, CMake, Ninja and Python are in tools\toolchain" 'Green'
Say ''

# Only this process and the build it starts see these tools.
$env:Path = (($bins + $env:Path) -join ';')

# ---- 3. Install the update ----
# Here, after the tools and the disc are ready: a failure before this point changes nothing.
if ($InstallUpdate) {
    Say 'Installing the update...'
    try { Install-Update $InstallUpdate }
    catch { Fail "The update could not copy its files: $($_.Exception.Message)" }
}

# ---- 4. Build ----
function Invoke-Build {
    $a = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $toolsPath 'build.ps1'), '-Portable')
    if ($disc) { $a += @('-Iso', $disc) }
    # The compiler writes temporary files to TEMP, and gcn-recomp makes a folder in
    # LOCALAPPDATA. Point both into the project folder while it builds.
    $temp = Join-Path $toolDir 'temp'
    [void](New-Item -ItemType Directory -Force $temp)
    $saved = $env:TEMP, $env:TMP, $env:LOCALAPPDATA
    $env:TEMP = $env:TMP = $env:LOCALAPPDATA = $temp
    & powershell.exe @a | Out-Host
    $code = $LASTEXITCODE
    $env:TEMP, $env:TMP, $env:LOCALAPPDATA = $saved
    Remove-Item -Recurse -Force $temp -ErrorAction SilentlyContinue
    return $code
}

$code = Invoke-Build
$updateFailed = $false
if ($code -ne 0 -and $script:pendingUpdate) {
    Say ''
    Say 'The build of the new version failed.' 'Red'
    Undo-Update
    Say 'Building the old version again...'
    $code = Invoke-Build
    if ($code -ne 0) { Say 'The old version did not build either. Please report this in an issue.' 'Red'; exit $code }
    $updateFailed = $true
} elseif ($code -ne 0) { exit $code }
if ($script:pendingUpdate) {
    # The build passed: the backup is not necessary now. This also removes the folder
    # that holds the running launcher; the script is already in memory.
    $script:pendingUpdate = $false
    Remove-Item -LiteralPath $updDir -Recurse -Force -ErrorAction SilentlyContinue
    $versionLine = if (Test-Path (Join-Path $root 'VERSION.txt')) { Get-Content (Join-Path $root 'VERSION.txt') -TotalCount 1 }
    Say ''
    Say "The update is installed ($versionLine)." 'Green'
}

# ---- 5. Play ----
$exe = Join-Path $root 'build\sfassault.exe'
if ($NoLaunch) {
    Say ''; Say "Built. To play, run Play.bat, or start $exe in this folder." 'Green'
    if ($updateFailed) { exit 1 }
    exit 0
}
Say ''
if ($updateFailed) { Say 'The update failed. Starting the old version.' 'Yellow' }
else { Say 'Starting the game. Next time, run Play.bat again: it starts the game in a few seconds.' 'Green' }
if ($env:SFASSAULT_PLAY_ARGS) { Start-Process -FilePath $exe -WorkingDirectory $root -ArgumentList $env:SFASSAULT_PLAY_ARGS }
else { Start-Process -FilePath $exe -WorkingDirectory $root }
if ($updateFailed) { exit 1 }
