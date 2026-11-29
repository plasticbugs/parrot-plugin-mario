#!/bin/sh
# test/mario/compare.sh ZIP OUT [SCRIPT [FRAMES]] -- the board model against
# MAME 0.288, frame by frame (tools/mame-compare): MAME's dump (headless,
# through the kit's mame-dump.sh), the model's, and compare.py on both.
#   test/mario/compare.sh ~/roms/mario.zip /tmp/mb                     # attract, 2400 frames
#   test/mario/compare.sh ~/roms/mario.zip /tmp/mb test/mario/play1.script 18000
set -e
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
zip=${1:?usage: test/mario/compare.sh ZIP OUT [SCRIPT [FRAMES]]}
out=${2:?usage: test/mario/compare.sh ZIP OUT [SCRIPT [FRAMES]]}
script=${3:-}
frames=${4:-2400}
mkdir -p "$out"
"$here/build.sh" "$out/mario-host"
set -- -roms "$zip" -frames "$frames" -pixevery 60
[ -n "$script" ] && set -- "$@" -script "$script"
"$top/tools/mame-compare/mame-dump.sh" "$here/mario.desc" "$out" "$@" -wav "$out/mame.wav"
"$out/mario-host" "$@" -dump "$out/model.dump" -pix "$out/model.pix" -taps "$out/model.taps"
"$top/tools/mame-compare/compare.py" "$here/mario.desc" "$out/mame.dump" "$out/model.dump" \
    "$out/mame.pix" "$out/model.pix" --taps "$out/mame.taps" "$out/model.taps"
