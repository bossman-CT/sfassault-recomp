#!/bin/sh
# Build SF Assault Recomp from your own disc on Linux: check the tools, check the disc, build.
#
# The built game can never be distributed (it is made from the disc's code), so everyone
# builds it on their own PC from their own disc image. This script is the Linux version of
# tools/build.ps1:
#
#   1. It checks the tools that the build needs: CMake, Ninja, clang (or gcc), Python 3,
#      pkg-config, SDL2, OpenGL and the gcn-recomp submodule. For anything missing, it
#      prints the exact command that installs it with your distribution's package manager.
#      It never downloads or installs anything itself.
#   2. It finds your disc image in rom/ and checks that it is the supported one: Star Fox
#      Assault, USA (GF7E01), revision 0, SHA-1 065341b8575adea00fd0a75e389f135d32840423.
#   3. It configures and builds, and says how to start the game.
#
#   tools/build.sh                     check everything, then build
#   tools/build.sh --check-only        check the tools and the disc, build nothing
#   tools/build.sh --iso ~/sfa.iso     use this disc image, not rom/
#   tools/build.sh --disc-only --iso ~/sfa.iso   check only this disc image
#   tools/build.sh --gcc               compile with gcc, not clang
#   tools/build.sh --no-disc           compile the runtime and src/ without a disc, in
#                                      build-check/ (what CI does; there is no game to play)
#
# play.sh uses --iso and --disc-only. Running it again after an update rebuilds only what
# changed.
set -u

supported_sha1=065341b8575adea00fd0a75e389f135d32840423
root=$(cd "$(dirname "$0")/.." && pwd -P)
cd "$root" || exit 1

check_only=0 disc_only=0 no_disc=0 iso='' compiler=clang
while [ $# -gt 0 ]; do
    case $1 in
        --check-only) check_only=1 ;;
        --disc-only) disc_only=1 ;;
        --no-disc) no_disc=1 ;;
        --gcc) compiler=gcc ;;
        --clang) compiler=clang ;;
        --iso) [ $# -ge 2 ] || { echo "--iso needs a path" >&2; exit 2; }; iso=$2; shift ;;
        --iso=*) iso=${1#--iso=} ;;
        -h|--help) sed -n '2,26p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1 (see tools/build.sh --help)" >&2; exit 2 ;;
    esac
    shift
done

# Colors only on a terminal.
if [ -t 1 ]; then
    c_cyan=$(printf '\033[36m') c_green=$(printf '\033[32m') c_yellow=$(printf '\033[33m')
    c_red=$(printf '\033[31m') c_white=$(printf '\033[1m') c_off=$(printf '\033[0m')
else
    c_cyan='' c_green='' c_yellow='' c_red='' c_white='' c_off=''
fi
say() { printf '%s%s%s\n' "${2:-}" "$1" "${2:+$c_off}"; }
fail() { echo; say "$1" "$c_red"; exit 1; }
have() { command -v "$1" >/dev/null 2>&1; }

say 'SF Assault Recomp: build from your own disc' "$c_cyan"
echo

# ---- 1. Tools ----
# The package manager, from /etc/os-release. ID_LIKE names the family of a derivative
# (Linux Mint is "ubuntu debian", SteamOS is "arch").
distro='' distro_like='' distro_name=Linux
if [ -r /etc/os-release ]; then
    distro=$(. /etc/os-release; echo "${ID:-}")
    distro_like=$(. /etc/os-release; echo "${ID_LIKE:-}")
    distro_name=$(. /etc/os-release; echo "${PRETTY_NAME:-Linux}")
fi
family=''
for id in $distro $distro_like; do
    case $id in
        debian|ubuntu) family=apt ;;
        fedora|rhel|centos) family=dnf ;;
        arch) family=pacman ;;
        suse|opensuse|opensuse-tumbleweed|opensuse-leap) family=zypper ;;
    esac
    [ -n "$family" ] && break
done
# SteamOS (the Steam Deck) keeps its system folders read-only: packages installed there with
# pacman go away at the next update. There the build runs in a distrobox container, which
# sees the host's files in /run/host.
in_container() { [ -n "${CONTAINER_ID:-}" ] || [ -e /run/.containerenv ] || [ -e /.dockerenv ]; }
steamos_host=0
if [ "$distro" = steamos ] && ! in_container; then steamos_host=1; fi
host_root=''
if in_container && [ -d /run/host/usr ]; then host_root=/run/host; fi
if [ -z "$family" ]; then
    for pm in apt-get dnf pacman zypper; do
        if have $pm; then family=${pm%-get}; break; fi
    done
fi

# One name per tool: what each package manager calls it.
pkg() {
    case $family:$1 in
        apt:cmake) echo cmake ;;          dnf:cmake) echo cmake ;;
        apt:ninja) echo ninja-build ;;    dnf:ninja) echo ninja-build ;;
        apt:clang) echo clang ;;          dnf:clang) echo clang ;;
        apt:gcc) echo g++ ;;              dnf:gcc) echo gcc-c++ ;;
        apt:python) echo python3 ;;       dnf:python) echo python3 ;;
        apt:pkgconf) echo pkg-config ;;   dnf:pkgconf) echo pkgconf-pkg-config ;;
        apt:sdl2) echo libsdl2-dev ;;     dnf:sdl2) echo SDL2-devel ;;
        apt:gl) echo libgl-dev ;;         dnf:gl) echo mesa-libGL-devel ;;
        apt:git) echo git ;;              dnf:git) echo git ;;
        pacman:ninja) echo ninja ;;       zypper:ninja) echo ninja ;;
        pacman:gcc) echo gcc ;;           zypper:gcc) echo gcc-c++ ;;
        pacman:python) echo python ;;     zypper:python) echo python3 ;;
        pacman:pkgconf) echo pkgconf ;;   zypper:pkgconf) echo pkg-config ;;
        pacman:sdl2) echo sdl2 ;;         zypper:sdl2) echo libSDL2-devel ;;
        pacman:gl) echo mesa ;;           zypper:gl) echo Mesa-libGL-devel ;;
        *:*) echo "$1" ;;
    esac
}
install_command() {
    case $family in
        apt) echo "sudo apt install $*" ;;
        dnf) echo "sudo dnf install $*" ;;
        pacman) echo "sudo pacman -S --needed $*" ;;
        zypper) echo "sudo zypper install $*" ;;
        *) echo "Install these with your package manager: $*" ;;
    esac
}

missing='' missing_what=''
need() { missing="$missing $(pkg "$1")"; missing_what="$missing_what
  - $2"; }

cc='' cxx='' py=''
if [ $disc_only -eq 0 ]; then
    if ! have cmake; then
        need cmake 'CMake 3.20 or newer'
    else
        v=$(cmake --version | sed -n '1s/[^0-9]*\([0-9][0-9]*\.[0-9][0-9]*\).*/\1/p')
        major=${v%%.*} minor=${v#*.}
        if [ "${major:-0}" -lt 3 ] || { [ "${major:-0}" -eq 3 ] && [ "${minor:-0}" -lt 20 ]; }; then
            need cmake "CMake 3.20 or newer (you have $v)"
        fi
    fi
    have ninja || have ninja-build || need ninja 'Ninja'
    if [ $compiler = clang ]; then
        if have clang && have clang++; then cc=$(command -v clang) cxx=$(command -v clang++)
        else need clang 'clang and clang++ (or run with --gcc to use gcc)'; fi
    else
        if have gcc && have g++; then cc=$(command -v gcc) cxx=$(command -v g++)
        else need gcc 'gcc and g++'; fi
    fi
    if have python3 && python3 -c 'import sys; sys.exit(sys.version_info < (3, 8))' 2>/dev/null; then
        py=$(python3 -c 'import sys; print(sys.executable)')
    else
        need python 'Python 3.8 or newer'
    fi
    if ! have pkg-config; then
        need pkgconf 'pkg-config'
        need sdl2 'SDL2 (development files)'
    elif ! pkg-config --exists sdl2; then
        need sdl2 'SDL2 (development files)'
    fi
    # OpenGL: CMake's FindOpenGL wants the header and the library.
    gl_ok=0
    if [ -f /usr/include/GL/gl.h ]; then
        for d in /usr/lib /usr/lib64 /usr/lib/x86_64-linux-gnu /usr/lib/aarch64-linux-gnu /usr/local/lib; do
            if [ -e "$d/libGL.so" ] || [ -e "$d/libOpenGL.so" ]; then gl_ok=1; break; fi
        done
    fi
    [ $gl_ok -eq 1 ] || need gl 'OpenGL (development files)'
    # In a container, the build checks that the game also runs on the host (tools/host_check.sh).
    if [ -n "$host_root" ] && ! have objdump; then need binutils 'binutils (objdump), to check that the game runs outside the container'; fi

    # The recompiler and runtime are a submodule (gcn-recomp). The release ZIP has it.
    if [ ! -f gcn-recomp/CMakeLists.txt ]; then
        if [ -d .git ] || [ -f .git ]; then
            if have git; then
                say 'Getting the gcn-recomp submodule...' "$c_cyan"
                git submodule update --init --recursive || fail 'git submodule update failed (the messages above say why).'
            else
                need git 'Git, to get the gcn-recomp submodule'
            fi
        else
            fail 'The gcn-recomp folder is empty. A ZIP download from GitHub leaves it out. Use the release ZIP, or:
  git clone --recursive https://github.com/bossman-CT/sfassault-recomp.git'
        fi
    fi

    if [ -n "$missing" ] && [ $steamos_host -eq 1 ]; then
        say 'SteamOS keeps its system folders read-only, so build in a distrobox container.' "$c_yellow"
        say 'SteamOS 3.5 and later have distrobox. In Desktop Mode, paste these lines in Konsole:' "$c_yellow"
        echo
        say '  distrobox create --yes --name sfa-build --image docker.io/library/ubuntu:24.04' "$c_white"
        say '  distrobox enter sfa-build -- sudo apt-get update' "$c_white"
        say "  distrobox enter sfa-build -- sudo apt-get install -y $(family=apt; pkg cmake) $(family=apt; pkg ninja) clang $(family=apt; pkg pkgconf) $(family=apt; pkg sdl2) $(family=apt; pkg gl) python3 git binutils" "$c_white"
        say "  distrobox enter sfa-build -- \"$root/play.sh\" --no-launch" "$c_white"
        echo
        echo 'Then start the game with launch.sh, or add launch.sh to Steam (README.md, "Steam Deck").'
        echo 'Ubuntu 24.04 is older than SteamOS, so the game it builds also runs outside the container.'
        exit 1
    fi
    if [ -n "$missing" ]; then
        say "Missing:$missing_what" "$c_yellow"
        echo
        say "  $(install_command $missing)" "$c_white"
        fail 'Install what is missing (the command above goes in a terminal), then run this again.'
    fi
    say "Tools: OK (cmake, ninja, $(basename "$cxx"), python3, SDL2, OpenGL) on $distro_name" "$c_green"
fi

ninja=ninja
if ! have ninja; then ninja='ninja-build'; fi

# ---- No disc: compile what CI can compile ----
if [ $no_disc -eq 1 ]; then
    [ $check_only -eq 1 ] && exit 0
    echo
    say 'Compiling the runtime and src/ without a disc (build-check/). This makes no game.' "$c_cyan"
    if [ ! -f build-check/build.ninja ]; then
        cmake -S . -B build-check -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
            "-DCMAKE_C_COMPILER=$cc" "-DCMAKE_CXX_COMPILER=$cxx" "-DPython3_EXECUTABLE=$py" \
            -DGAME_ISO= || fail 'Configuring failed (the messages above say why).'
    fi
    $ninja -C build-check runtime_check gcn_imgui shader_keys || fail 'The compile failed. The messages above say why.'
    echo
    say 'Compiled: the runtime, the renderer, the menu and src/. The game itself needs a disc.' "$c_green"
    exit 0
fi

# ---- 2. The disc ----
if [ -n "$iso" ]; then
    [ -f "$iso" ] || fail "Disc image not found: $iso"
    candidates=$(cd "$(dirname "$iso")" && pwd -P)/$(basename "$iso")
else
    candidates=$(find "$root/rom" -maxdepth 1 -type f 2>/dev/null | sort)
fi

lower() { printf '%s' "$1" | tr 'A-Z' 'a-z'; }
image='' problems='' other=''
# The disc header: the game's ID (6 letters) and its revision (the byte after the disc
# number). A .ciso keeps the disc's blocks after a 32 KB header of its own.
old_ifs=$IFS
IFS='
'
for f in $candidates; do
    name=$(basename "$f")
    lname=$(lower "$name")
    case $lname in
        *.nkit.iso|*.rvz|*.gcz|*.wia|*.nkit|*.wbfs) other=$name; continue ;;
        *.iso|*.gcm) skip=0 ;;
        *.ciso) skip=32768 ;;
        *) [ -n "$iso" ] && fail "$name is not a disc image. Pick the .iso file of your Star Fox Assault disc."; continue ;;
    esac
    id=$(dd if="$f" bs=1 skip=$skip count=6 2>/dev/null | tr -c 'A-Za-z0-9' '?')
    rev=$(od -An -tu1 -j $((skip + 7)) -N1 "$f" | tr -d ' ')
    case $id in
        GF7E01)
            if [ "$rev" != 0 ]; then
                problems="$problems
  $name: Star Fox Assault USA, revision $rev. Only revision 0 is supported so far."
                continue
            fi
            if [ $skip -ne 0 ]; then
                # Its own SHA-1 differs from the disc's; the build checks main.dol's instead.
                say "Disc: $name, Star Fox Assault USA (GF7E01) revision 0 (.ciso: the build checks its main.dol)" "$c_green"
                image=$f; break
            fi
            # A disc that passed once is not hashed again until it changes.
            stamp="$f|$(stat -c '%s|%Y' "$f")"
            verified=$root/build/disc-verified.txt
            if [ -f "$verified" ] && [ "$(head -n 1 "$verified")" = "$stamp" ]; then
                sha=$supported_sha1
            else
                say "Checking $name (a few seconds)..."
                sha=$(sha1sum "$f" | cut -d' ' -f1)
                if [ "$sha" = $supported_sha1 ]; then
                    mkdir -p "$root/build" && printf '%s\n' "$stamp" > "$verified"
                fi
            fi
            if [ "$sha" = $supported_sha1 ]; then
                say "Disc: $name, Star Fox Assault USA (GF7E01) revision 0, SHA-1 matches" "$c_green"
                image=$f; break
            fi
            problems="$problems
  $name: says Star Fox Assault USA revision 0, but its SHA-1 is $sha, not $supported_sha1. The image was changed (trimmed, scrubbed, NKit or patched) or the dump is bad. Dump the disc again with CleanRip." ;;
        GF7P*) problems="$problems
  $name: the European version ($id). Only the USA version (GF7E01) is supported so far; PAL is planned." ;;
        GF7J*) problems="$problems
  $name: the Japanese version ($id). Only the USA version (GF7E01) is supported so far; Japan is planned." ;;
        *) problems="$problems
  $name: not Star Fox Assault (disc ID '$id'). This port needs Star Fox Assault, USA (GF7E01)." ;;
    esac
done
IFS=$old_ifs

if [ -z "$image" ]; then
    if [ -z "$problems" ] && [ -n "$other" ]; then
        fail "$other is compressed or trimmed. The build needs a plain .iso (or .ciso).
Convert it in Dolphin: right-click the game, Convert File..., format ISO. Then use the .iso."
    fi
    if [ -z "$problems" ]; then
        fail "No disc image in rom/.
Dump your own Star Fox Assault disc (USA) with CleanRip and put the .iso in
  $root/rom
README.md, 'Getting your game files', says how."
    fi
    if [ -n "$iso" ]; then fail "Wrong disc image:$problems"; fi
    fail "No supported disc image in rom/:$problems"
fi
[ -n "$problems" ] && say "  (skipped:$problems)" "$c_yellow"

[ $disc_only -eq 1 ] && exit 0
if [ $check_only -eq 1 ]; then
    echo
    say 'Everything is ready to build. Run tools/build.sh without --check-only.' "$c_green"
    exit 0
fi

# ---- 3. Build ----
echo
start=$(date +%s)
cache=build/CMakeCache.txt
# The build folder holds full paths. After the project folder moves or is renamed (or in a
# copy of it), CMake rejects them, so remove what holds them and configure again.
if [ -f $cache ]; then
    cached_dir=$(sed -n 's/^CMAKE_CACHEFILE_DIR:INTERNAL=//p' $cache | head -n 1)
    if [ -n "$cached_dir" ] && [ "$(cd "$cached_dir" 2>/dev/null && pwd -P)" != "$root/build" ]; then
        say 'The project folder moved since the last build. Building again for its new place.' "$c_cyan"
        rm -rf build/CMakeCache.txt build/CMakeFiles build/build.ninja
    fi
fi
cached_iso=''
cached_cxx=''
if [ -f $cache ]; then
    cached_iso=$(sed -n 's/^GAME_ISO:FILEPATH=//p' $cache | head -n 1)
    cached_cxx=$(sed -n 's/^CMAKE_CXX_COMPILER:[A-Z]*=//p' $cache | head -n 1)
fi
if [ -n "$cached_cxx" ] && [ "$cached_cxx" != "$cxx" ]; then
    # CMake cannot change the compiler of a configured folder.
    say "build/ was configured with $cached_cxx. Configuring again for $cxx." "$c_cyan"
    rm -rf build/CMakeCache.txt build/CMakeFiles build/build.ninja
fi
if [ ! -f build/build.ninja ] || [ "$cached_iso" != "$image" ]; then
    say 'Configuring (the first time, this also unpacks the game code from your disc)...' "$c_cyan"
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        "-DCMAKE_C_COMPILER=$cc" "-DCMAKE_CXX_COMPILER=$cxx" "-DGAME_ISO=$image" \
        "-DPython3_EXECUTABLE=$py" || fail 'Configuring failed (the messages above say why).'
fi
say 'Building (the first build recompiles the whole game and takes a while; later ones are quick)...' "$c_cyan"
$ninja -C build || fail 'The build failed. The messages above say why; please report it with them in an issue.'
[ -x build/sfassault ] || fail 'The build finished but build/sfassault is missing.'
took=$(( $(date +%s) - start ))

echo
say "Built in $((took / 60)) min $((took % 60)) s: build/sfassault" "$c_green"

# ---- 4. Outside the container ----
# Built in a container: can the host (SteamOS's Game Mode, say) run the game without it?
# launch.sh reads build/needs-container: with it, the game runs in this container.
rm -f build/needs-container
if [ -n "$host_root" ]; then
    box=${CONTAINER_ID:-}
    if [ -z "$box" ] && [ -f /run/.containerenv ]; then
        box=$(sed -n 's/^name="\(.*\)"$/\1/p' /run/.containerenv)
    fi
    echo
    if problems=$("$root/tools/host_check.sh" build/sfassault "$host_root"); then
        say 'The host system has every library the game needs: launch.sh runs it outside this container.' "$c_green"
    else
        printf '%s\n' "${box:-sfa-build}" > build/needs-container
        say 'The host system cannot run this build by itself:' "$c_yellow"
        printf '%s\n' "$problems" | sed 's/^/  /'
        say "launch.sh starts the game in this container ('${box:-sfa-build}') with distrobox enter." "$c_yellow"
    fi
fi
echo
echo 'To play, run ./play.sh, or start the game with the project folder as the working folder,'
echo 'where it keeps saves/ and settings.txt:'
say "  cd \"$root\"" "$c_white"
say '  ./build/sfassault' "$c_white"
echo "F1 (or a controller's Back/View button) opens the menu: graphics, controls and quitting. F11 toggles fullscreen."
