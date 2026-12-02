#!/bin/sh
# test/mario/dips.sh ZIP OUT DSW [SCRIPT [FRAMES]] -- the board model with
# these DIP switches (DSW in hex, as MAME's port reads it; MAME's default is
# 00) against MAME 0.288 given the same through a cfg file, as if set in its
# menu (test/dipcfg.py, tools/mame-compare/mame-dump.sh -cfg), frame by
# frame, as test/mario/compare.sh does with MAME's defaults.
#   test/mario/dips.sh ~/roms/mario.zip /tmp/mbd d2      # hardest, 30K, 5 lives: play1, 6000 frames
set -e
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
zip=${1:?usage: test/mario/dips.sh ZIP OUT DSW [SCRIPT [FRAMES]]}
out=${2:?usage: test/mario/dips.sh ZIP OUT DSW [SCRIPT [FRAMES]]}
dsw=${3:?usage: test/mario/dips.sh ZIP OUT DSW [SCRIPT [FRAMES]]}
script=${4:-$here/play1.script}
frames=${5:-6000}
mkdir -p "$out"
"$here/build.sh" "$out/mario-host"
python3 -I "$top/test/dipcfg.py" mariof "DSW=$dsw" > "$out/mariof.cfg"
set -- -roms "$zip" -frames "$frames" -pixevery 60 -script "$script"
"$top/tools/mame-compare/mame-dump.sh" "$here/mario.desc" "$out" "$@" -cfg "$out/mariof.cfg"
"$out/mario-host" "$@" -dsw "$dsw" -dump "$out/model.dump" -pix "$out/model.pix" -taps "$out/model.taps"
"$top/tools/mame-compare/compare.py" "$here/mario.desc" "$out/mame.dump" "$out/model.dump" \
    "$out/mame.pix" "$out/model.pix" --taps "$out/mame.taps" "$out/model.taps"
