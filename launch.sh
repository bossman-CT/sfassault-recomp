#!/bin/sh
# Start the built game on Linux. Add this file to Steam as a non-Steam game (the Steam Deck
# steps are in README.md), or start it from a desktop shortcut or a terminal.
#
# - It makes this folder the working folder, so the game finds rom/, saves/ and
#   settings.txt, whatever folder Steam or the shortcut starts it in.
# - If the game was built in a distrobox container and the host does not have every
#   library it needs (tools/build.sh checks this and writes build/needs-container), the
#   game runs in that container with `distrobox enter`. Otherwise it runs on the host.
#
# Arguments go to the game, for example: ./launch.sh --fullscreen
here=$(dirname "$(readlink -f "$0")")
cd "$here" || exit 1

if [ ! -x build/sfassault ]; then
    echo "The game is not built yet. Run ./play.sh first (README.md, 'Building')." >&2
    exit 1
fi

in_container() { [ -n "${CONTAINER_ID:-}" ] || [ -e /run/.containerenv ] || [ -e /.dockerenv ]; }

if ! in_container && [ -f build/needs-container ]; then
    box=$(head -n 1 build/needs-container)
    if ! command -v distrobox >/dev/null 2>&1; then
        echo "The game needs the '$box' container, and distrobox is not installed." >&2
        exit 1
    fi
    exec distrobox enter "$box" -- sh -c 'cd "$1" && shift && exec ./build/sfassault "$@"' sh "$here" "$@"
fi

# Steam starts non-Steam games with its runtime's libraries first on LD_LIBRARY_PATH. The
# build checked the game against the system's libraries, so use those. LD_PRELOAD (the
# Steam overlay) stays.
if ! in_container; then unset LD_LIBRARY_PATH; fi
exec ./build/sfassault "$@"
