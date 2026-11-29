#!/bin/sh
# test/mario/build.sh [OUT] -- the board model's Mac host (test/mario/host.c)
set -e
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
out=${1:-$top/build-host/mario-host}
mkdir -p "$(dirname "$out")"
sdk=$top/sdk/firmware/revc/sdk
cc -std=c11 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
    -I"$top/src" -I"$top/lib" -I"$top/lib/arcade" -I"$sdk" -I"$top/tools/mame-compare" $CFLAGS \
    "$here/host.c" "$top/src/mb.c" "$top/src/mbvideo.c" "$top/src/mbroms.c" "$top/src/mbsound.c" \
    "$top/lib/arcade/arcroms.c" "$sdk/swzip.c" -o "$out"
