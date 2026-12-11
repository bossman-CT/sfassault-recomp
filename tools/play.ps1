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

Run it again at any time. It skips the steps that are already done. When the game is
built, it starts the game in a few seconds.

Double-click Play.bat in the project folder, or from PowerShell:

  .\tools\play.ps1                    # everything, then start the game
  .\tools\play.ps1 -Iso D:\sfa.iso    # use this disc image
  .\tools\play.ps1 -ChangeDisc        # pick the disc image again
  .\tools\play.ps1 -NoLaunch          # get the tools and build, but do not start the game
#>
param([string]$Iso, [switch]$ChangeDisc, [switch]$NoLaunch)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'  # Invoke-WebRequest is very slow with its progress bar.
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root

function Say([string]$text, [string]$color = 'Gray') { Write-Host $text -ForegroundColor $color }
function Fail([string]$text) { Say ''; Say $text 'Red'; exit 1 }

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

# ---- 1. The disc ----
function Test-Disc([string]$path) {
    $a = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $PSScriptRoot 'build.ps1'), '-DiscOnly')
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
# Windows' own tar.exe (Windows 10 1803 and later) extracts a ZIP much faster than
# Expand-Archive. Git's tar.exe can't read ZIP files, so use the full path.
$tar = Join-Path $env:SystemRoot 'System32\tar.exe'
$curl = Join-Path $env:SystemRoot 'System32\curl.exe'
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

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

# ---- 3. Build ----
$a = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $PSScriptRoot 'build.ps1'), '-Portable')
if ($disc) { $a += @('-Iso', $disc) }
# The compiler writes temporary files to TEMP, and gcn-recomp makes a folder in
# LOCALAPPDATA. Point both into the project folder while it builds.
$temp = Join-Path $toolDir 'temp'
[void](New-Item -ItemType Directory -Force $temp)
$saved = $env:TEMP, $env:TMP, $env:LOCALAPPDATA
$env:TEMP = $env:TMP = $env:LOCALAPPDATA = $temp
& powershell.exe @a
$code = $LASTEXITCODE
$env:TEMP, $env:TMP, $env:LOCALAPPDATA = $saved
Remove-Item -Recurse -Force $temp -ErrorAction SilentlyContinue
if ($code -ne 0) { exit $code }

# ---- 4. Play ----
$exe = Join-Path $root 'build\sfassault.exe'
if ($NoLaunch) { Say ''; Say "Built. To play, run Play.bat, or start $exe in this folder." 'Green'; exit 0 }
Say ''
Say 'Starting the game. Next time, run Play.bat again: it starts the game in a few seconds.' 'Green'
Start-Process -FilePath $exe -WorkingDirectory $root
