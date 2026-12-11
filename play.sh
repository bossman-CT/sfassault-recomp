#!/bin/sh
# Play SF Assault Recomp on Linux: check your disc, build, then start the game.
#
# The built game can never be distributed: it contains the game's recompiled code. So each
# player builds it on their own PC from their own disc image. This is the Linux version of
# Play.bat. It uses your system's packages and downloads nothing:
#
#   1. It finds your disc image (rom/, the one you picked last time, or it asks) and checks
#      it: Star Fox Assault, USA (GF7E01), revision 0.
#   2. It builds with tools/build.sh. For a tool that is missing, that script prints the
#      apt, dnf, pacman or zypper command that installs it.
#   3. It starts the game, with this folder as the working folder (saves/ and settings.txt).
#
# Run it again at any time. It skips the steps that are already done.
#
#   ./play.sh                     everything, then start the game
#   ./play.sh --iso ~/sfa.iso     use this disc image
#   ./play.sh --change-disc       pick the disc image again
#   ./play.sh --no-launch         build, but do not start the game
#   ./play.sh --gcc               compile with gcc, not clang
#   ./play.sh -- --fullscreen     arguments after -- go to the game
set -u
root=$(cd "$(dirname "$0")" && pwd -P)
cd "$root" || exit 1

iso='' change=0 launch=1 build_args=''
while [ $# -gt 0 ]; do
    case $1 in
        --iso) [ $# -ge 2 ] || { echo "--iso needs a path" >&2; exit 2; }; iso=$2; shift ;;
        --iso=*) iso=${1#--iso=} ;;
        --change-disc) change=1 ;;
        --no-launch) launch=0 ;;
        --gcc) build_args=--gcc ;;
        --) shift; break ;;
        -h|--help) sed -n '2,21p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1 (see ./play.sh --help)" >&2; exit 2 ;;
    esac
    shift
done

if [ -t 1 ]; then
    c_green=$(printf '\033[32m') c_red=$(printf '\033[31m') c_white=$(printf '\033[1m') c_off=$(printf '\033[0m')
else
    c_green='' c_red='' c_white='' c_off=''
fi
say() { printf '%s%s%s\n' "${2:-}" "$1" "${2:+$c_off}"; }
fail() { echo; say "$1" "$c_red"; exit 1; }

disc_file=$root/rom/disc-path.txt

# On SteamOS (the Steam Deck) the build runs in a distrobox container (README.md, "Steam
# Deck"). Outside it, start what the container built; tools/build.sh prints the container
# steps when there is nothing built yet.
in_container() { [ -n "${CONTAINER_ID:-}" ] || [ -e /run/.containerenv ] || [ -e /.dockerenv ]; }
if [ "$(. /etc/os-release 2>/dev/null; echo "${ID:-}")" = steamos ] && ! in_container && [ -x "$root/build/sfassault" ]; then
    echo 'SteamOS: starting the game that the container built. To build again after an update:'
    say "  distrobox enter sfa-build -- \"$root/play.sh\" --no-launch" "$c_white"
    [ $launch -eq 1 ] || exit 0
    exec "$root/launch.sh" "$@"
fi

# A file dialog where the desktop has one, otherwise a question in the terminal.
select_disc() {
    title='Select your Star Fox Assault (USA) disc image'
    if [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v zenity >/dev/null 2>&1; then
        zenity --file-selection --title="$title" \
            --file-filter='GameCube disc image | *.iso *.gcm *.ciso *.ISO *.GCM *.CISO' \
            --file-filter='All files | *' 2>/dev/null
    elif [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && command -v kdialog >/dev/null 2>&1; then
        kdialog --title "$title" --getopenfilename "$HOME" 'GameCube disc image (*.iso *.gcm *.ciso)' 2>/dev/null
    elif [ -t 0 ]; then
        printf 'Path to your disc image: ' >&2
        IFS= read -r path || return 1
        # A path dragged into a terminal can come with quotes and a ~.
        path=${path#\'} path=${path%\'} path=${path#\"} path=${path%\"}
        case $path in \~/*) path=$HOME/${path#??} ;; esac
        printf '%s\n' "$path"
    fi
}

remembered=''
[ -f "$disc_file" ] && remembered=$(head -n 1 "$disc_file")
in_rom=$(find "$root/rom" -maxdepth 1 -type f \( -iname '*.iso' -o -iname '*.gcm' -o -iname '*.ciso' \) 2>/dev/null | head -n 1)

if [ -n "$iso" ]; then
    [ -f "$iso" ] || fail "Disc image not found: $iso"
    disc=$(cd "$(dirname "$iso")" && pwd -P)/$(basename "$iso")
elif [ $change -eq 0 ] && [ -n "$remembered" ] && [ -f "$remembered" ]; then
    disc=$remembered
elif [ $change -eq 0 ] && [ -n "$in_rom" ]; then
    disc=  # tools/build.sh finds it in rom/.
else
    say 'Select your disc image.' "$c_white"
    echo 'Use your own dump of Star Fox Assault, USA (GF7E01). README.md, "Getting your game files", tells how.'
    echo 'Keep the disc image where it is. The game reads it each time it starts.'
    disc=$(select_disc)
    [ -n "$disc" ] || fail 'No disc image selected. Run ./play.sh again, or give it with ./play.sh --iso <path>.'
    [ -f "$disc" ] || fail "Disc image not found: $disc"
fi

if [ -n "$disc" ]; then
    if ! "$root/tools/build.sh" --disc-only --iso "$disc"; then
        [ "$disc" = "$remembered" ] && rm -f "$disc_file"
        fail 'Wrong disc. Run ./play.sh --change-disc and select your Star Fox Assault (USA, GF7E01) disc image.'
    fi
    if [ "$disc" != "$remembered" ]; then
        mkdir -p "$root/rom" && printf '%s\n' "$disc" > "$disc_file"
    fi
    "$root/tools/build.sh" $build_args --iso "$disc" || exit $?
else
    "$root/tools/build.sh" $build_args || exit $?
fi

if [ $launch -eq 0 ]; then
    echo
    say "Built. To play, run ./play.sh or ./launch.sh, or add launch.sh to Steam as a non-Steam game." "$c_green"
    exit 0
fi
echo
say 'Starting the game. Next time, run ./play.sh again: it starts the game in a few seconds.' "$c_green"
exec "$root/build/sfassault" "$@"
