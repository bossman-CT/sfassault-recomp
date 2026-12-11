#!/bin/sh
# Can a program built in a container run on the host system, outside the container?
#
#   tools/host_check.sh EXE HOST_ROOT
#
# HOST_ROOT is where the host's files are seen: /run/host in a distrobox container. The
# script reads EXE's NEEDED libraries and the symbol versions it needs from each (for
# example GLIBC_2.38 from libc.so.6), and checks that the host has each library with each
# version. It prints one line for each problem and exits 1 if there is one, 0 if not.
# It needs objdump (binutils). It reads files only; it runs nothing from the host.
#
# tools/build.sh runs it after a build in a container (the Steam Deck path in README.md).
set -u

exe=${1:?usage: tools/host_check.sh EXE HOST_ROOT}
host=${2:?usage: tools/host_check.sh EXE HOST_ROOT}
command -v objdump >/dev/null 2>&1 || { echo "objdump not found (install binutils)"; exit 2; }
[ -f "$exe" ] || { echo "$exe not found"; exit 2; }

# The host's library folders, as the host's dynamic loader searches them on the common
# distributions (Arch and SteamOS use /usr/lib, Debian and Ubuntu the multiarch folder).
libdirs="$host/usr/lib $host/usr/lib64 $host/lib $host/lib64 $host/usr/lib/x86_64-linux-gnu $host/lib/x86_64-linux-gnu"

# Follow symbolic links inside the host's tree: an absolute link names a host path, which
# in the container is under HOST_ROOT.
resolve() {
    p=$1 n=0
    while [ -L "$p" ] && [ $n -lt 16 ]; do
        t=$(readlink "$p")
        case $t in
            /*) p=$host$t ;;
            *) p=$(dirname "$p")/$t ;;
        esac
        n=$((n + 1))
    done
    printf '%s\n' "$p"
}

info=$(objdump -p "$exe") || exit 2
needed=$(printf '%s\n' "$info" | awk '$1 == "NEEDED" { print $2 }')
status=0
for lib in $needed; do
    found=''
    for d in $libdirs; do
        if [ -e "$d/$lib" ] || [ -L "$d/$lib" ]; then found=$(resolve "$d/$lib"); break; fi
    done
    if [ -z "$found" ] || [ ! -f "$found" ]; then
        echo "$lib: not on the host"
        status=1
        continue
    fi
    # "required from LIB:" and then one line per version: hash flags index NAME.
    want=$(printf '%s\n' "$info" | awk -v lib="$lib" '
        /^Version References:/ { refs = 1; next }
        refs && /required from/ { cur = $3; sub(/:$/, "", cur); next }
        refs && NF == 4 && cur == lib { print $4 }
        refs && NF == 0 { refs = 0 }')
    [ -n "$want" ] || continue
    # "Version definitions:": index flags hash NAME, one line per version the library has.
    have=$(objdump -p "$found" 2>/dev/null | awk '
        /^Version definitions:/ { defs = 1; next }
        defs && NF >= 4 { print $4 }
        defs && NF == 0 { defs = 0 }')
    for v in $want; do
        if ! printf '%s\n' "$have" | grep -qx "$v"; then
            echo "$lib: the host's copy has no $v"
            status=1
        fi
    done
done
exit $status
