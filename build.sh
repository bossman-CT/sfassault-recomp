#!/bin/sh
# Build on Linux from your own disc image (see README.md). The Linux version of build.bat:
# tools/build.sh checks the tools and the disc first, and says what to install if anything
# is missing. ./play.sh also starts the game.
exec "$(dirname "$0")/tools/build.sh" "$@"
