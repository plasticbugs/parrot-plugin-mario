#!/bin/sh
# test/run.sh -- everything about the kit that a Mac can check.
#
#   test/run.sh [example ...]      default: the template's plugin and every example
#
# For each plugin:
#   1. its own main.c is built for the Mac and run against models of the
#      console, the card, the pads and the PSRAM (test/host/host.c), with a
#      script of inputs; what it showed, played, sent and wrote is checked
#   2. the lists it sent the console are played to the SDK's real Z80
#      kernel in headless MAME (tools/mame-replay.sh), and MAME's picture
#      must be the model's, pixel for pixel
# and for the card examples, on FAT16, FAT32 and exFAT images made by
# tools/mkcard.sh (hdiutil on a Mac), macOS's own fsck and a mount afterwards.
# On Linux, with dosfstools and mtools, the FAT16 and FAT32 cards in an MBR
# (the ones tools/new-plugin.py's tests make) work too: fsck.fat checks
# them and mtools reads the save. exFAT and GPT images need a Mac, and are
# skipped elsewhere. NO_HDIUTIL=1 takes the Linux way on a Mac.
#
# Output in $TMPDIR/parrotcart-test (pictures: */screen.png).
# NO_MAME=1 skips step 2. Step 2 needs mame, sjasmplus and the ColecoVision
# BIOS, coleco.zip (MAME's name for it), which the kit doesn't have. Put
# coleco.zip in a folder of your own and name that folder in MAME_ROMPATH:
#   MAME_ROMPATH=$HOME/mame/roms test/run.sh
# or put it where MAME already looks: the rompath in its mame.ini, or with
# no mame.ini, a roms folder in the folder you run this from. Without it,
# step 2 is skipped and the script says why.
# What this can't check is the cart itself: USB, the real card, the PSRAM
# chip, timing on the bus. docs/testing.md has the console test plan.
set -e
kit=$(cd "$(dirname "$0")/.." && pwd)
out=${TMPDIR:-/tmp}/parrotcart-test
mkdir -p "$out"
# a name that isn't a test here would run nothing and pass: say so instead
names=$(sed -n 's/^if wanted \([A-Za-z0-9_-]*\);.*/\1/p' "$0" | sort -u)
for want in "$@"; do
    printf '%s\n' "$names" | grep -qx -- "$want" || {
        echo "test/run.sh: no test called \"$want\". The tests:" $names >&2
        exit 2
    }
done
nl='
'
status=0
have_mame=1
[ -n "$NO_MAME" ] && have_mame=0
command -v mame >/dev/null 2>&1 && command -v sjasmplus >/dev/null 2>&1 || have_mame=0
[ $have_mame = 1 ] || echo "(no MAME step: NO_MAME is set, or mame or sjasmplus isn't installed)"
# is the BIOS where MAME looks? (asked headless, as tools/mame-replay.sh runs MAME)
. "$kit/tools/mame/bios.sh"
if [ $have_mame = 1 ] && ! bios_check; then
    have_mame=0
    echo "(no MAME step, so the lists aren't played to the real kernel:"
    printf '%s\n' "$bios_why" | sed 's/^/  /'
    echo "  docs/testing.md has more.)"
fi

# run NAME DIR [build options] [patterns] -- with PC_* in the environment;
# then the log must match each pattern (grep -E). The build options come
# first, as test/host/build.sh and sim/run.sh take them, for a plugin with
# sources outside DIR: --src PATTERN, --vendor PATTERN (someone else's
# code: no UBSan, no warnings), --include DIR, --define NAME[=V]. (sh keeps
# a function's PC_*=... after it returns: they are cleared, so one run's
# script isn't the next's.)
# A frame plugin whose lists run back to back says so in its CMakeLists.txt
# (parrotcart_frames(TARGET BACK_TO_BACK)), or PC_BACK_TO_BACK=1 here: the
# model and the MAME step then check that the console goes straight from
# one list into the next, instead of failing lists longer than a frame.
run() {
    run_one "$@"
    unset PC_SCRIPT PC_END PC_CARD PC_OPEN PC_ID PC_NO_PSRAM PC_NO_LAUNCH PC_BACK_TO_BACK PC_B2B_T PC_B2B_PSG PC_NEED0 PC_NEED1 PC_NEED2 PC_NEED3
}
run_one() {
    name=$1; dir=$2; shift 2
    o=$out/$name
    rm -rf "$o"; mkdir -p "$o"
    printf '%s\n' "$name"
    # the build's options, a line each (so a value keeps its spaces), and no globbing until build.sh
    bopts=
    while [ $# -gt 1 ]; do
        case "$1" in --src|--vendor|--include|--define) bopts="$bopts$1$nl$2$nl"; shift 2 ;; *) break ;; esac
    done
    [ -d "$dir" ] || { echo "  (not here: $dir)"; return 0; }
    set -f; IFS=$nl
    # shellcheck disable=SC2086
    if ! "$kit/test/host/build.sh" "$dir" "$o/run" $bopts 2>"$o/build.log"; then built=0; else built=1; fi
    set +f; IFS=' 	'"$nl"
    if [ $built = 0 ]; then
        echo "  the Mac build FAILED:"; sed 's/^/    /' "$o/build.log" | head -20; status=1
        unset PC_SCRIPT PC_OPEN PC_CARD PC_NO_PSRAM PC_END PC_BACK_TO_BACK PC_B2B_T PC_B2B_PSG PC_NEED0 PC_NEED1 PC_NEED2 PC_NEED3; return 0
    fi
    if grep -v '^ld: warning' "$o/build.log" | grep -q 'warning:'; then echo "  FAIL: warnings:"; grep 'warning:' "$o/build.log" | sed 's/^/    /' | head; status=1; fi
    PC_OUT=$o "$o/run" || status=1
    # (sh keeps a function's VAR=value prefixes set after it: not into the next run)
    unset PC_SCRIPT PC_OPEN PC_CARD PC_NO_PSRAM PC_END PC_BACK_TO_BACK PC_B2B_T PC_B2B_PSG PC_NEED0 PC_NEED1 PC_NEED2 PC_NEED3
    for want in "$@"; do
        grep -Eq -- "$want" "$o/log.txt" || { echo "  FAIL: nothing in $o/log.txt matches: $want"; status=1; }
    done
    python3 -I "$kit/tools/png256.py" check "$o/screen.png" >/dev/null || { echo "  FAIL: screen.png isn't a 256x192 screenshot"; status=1; }
    if [ $have_mame = 1 ]; then
        if "$kit/tools/mame-replay.sh" "$o/lists.bin" "$o" 120 >"$o/mame.log" 2>&1 &&
           python3 -I "$kit/tools/png256.py" same "$o/screen.png" "$o/mame-256x192.png" >>"$o/mame.log" 2>&1; then
            echo "  MAME: the real kernel shows the same picture ($(grep -o '[0-9]* of [0-9]* lists run' "$o/mame.log"))"
            if grep -q 'longer than their TV frame' "$o/mame.log" && ! grep -q 'replay: 0 lists took longer' "$o/mame.log"; then
                echo "  FAIL in MAME: $(grep 'longer than' "$o/mame.log")"; status=1
            fi
            if grep -q 'lists back to back' "$o/mame.log"; then
                if grep -q ' 0 of them followed by a wait' "$o/mame.log"; then
                    echo "  MAME: $(grep -o '[0-9]* lists back to back' "$o/mame.log"), none followed by a wait"
                else echo "  FAIL in MAME: $(grep 'back to back' "$o/mame.log" | sed 's/^replay: //')"; status=1; fi
            fi
        else
            echo "  FAIL in MAME:"; tail -3 "$o/mame.log" | sed 's/^/    /'; status=1
        fi
    fi
}

wanted() { [ -z "$ONLY" ] && return 0; case " $ONLY " in *" $1 "*) return 0 ;; esac; return 1; }
ONLY="$*"

# The card helpers leave the caller's variables alone: each runs in a
# subshell, ( ... ), so the names it uses are its own, and a check that
# fails sets status=1 through its exit code.

# a card image: FILESYSTEM:LAYOUT:NAME -> $out/card-NAME.cdr, from a small
# tree, with more folders if asked (card SPEC /FOLDER ...). FILESYSTEM and
# LAYOUT are hdiutil's names; tools/mkcard.sh makes it (a plugin's own
# cards too: it gives the volume a name, which hdiutil needs when the
# folder's name is longer than 11 characters)
card() (
    fsname=${1%%:*}; rest=${1#*:}; layout=${rest%%:*}; cname=${rest#*:}
    shift
    tree=$out/tree
    rm -rf "$tree" "$out/card-$cname.cdr"
    mkdir -p "$tree/NOTES" "$tree/PLUGINS"
    for d in "$@"; do mkdir -p "$tree$d"; done
    printf 'Hello from the card.\nThis is the first file.\n' > "$tree/A first file.txt"
    i=1; : > "$tree/NOTES/Long story.txt"
    while [ $i -le 60 ]; do echo "Line $i of a story long enough to scroll, and to wrap around the screen's 30 columns." >> "$tree/NOTES/Long story.txt"; i=$((i + 1)); done
    case $fsname in "MS-DOS FAT16") fs=fat16 ;; "MS-DOS FAT32") fs=fat32 ;; *) fs=exfat ;; esac
    case $layout in GPT*) lay=gpt ;; *) lay=mbr ;; esac
    "$kit/tools/mkcard.sh" "$tree" "$out/card-$cname.cdr" $fs $lay
)

# hdiutil detach, again with -force if the disk is busy (Spotlight, or
# another test's attach at the same moment)
detach() { hdiutil detach -quiet "$1" 2>/dev/null || { sleep 1; hdiutil detach -quiet -force "$1"; }; }

# without hdiutil (Linux): the first partition's byte offset in an MBR image
part_offset() { python3 -I -c 'import struct,sys; d=open(sys.argv[1],"rb").read(512); print(struct.unpack_from("<I", d, 454)[0] * 512 if d[510:512] == b"\x55\xaa" else 0)' "$1"; }
# (NO_HDIUTIL=1: the Linux way on a Mac too, with Homebrew's dosfstools
# and mtools)
have_hdiutil=0
[ -n "${NO_HDIUTIL:-}" ] || ! command -v hdiutil >/dev/null 2>&1 || have_hdiutil=1
# a card spec only a Mac can make (exFAT, or GPT): say so, and skip it
mac_only() {
    [ $have_hdiutil = 0 ] || return 1
    case $1 in ExFAT:*|*:GPT*) echo "  (skipped on this computer: $1 needs a Mac's hdiutil)"; return 0 ;; esac
    return 1
}

# macOS's opinion of an image the plugin wrote to: fsck (card_fsck NAME FS,
# FS as hdiutil names it: "MS-DOS FAT32", ExFAT)
card_fsck() { fsck_card "$@" || status=1; }
fsck_card() (
    cname=$1; fs=$2
    img=$out/card-$cname.cdr
    if [ $have_hdiutil = 0 ]; then
        # (Linux: fsck.fat on a copy of the partition, as it takes no offset)
        case $fs in ExFAT) echo "  FAIL: an exFAT card needs a Mac's hdiutil"; exit 1 ;; esac
        command -v fsck.fat >/dev/null 2>&1 || { echo "  FAIL: no fsck.fat: install dosfstools (and mtools)"; exit 1; }
        off=$(part_offset "$img")
        dd if="$img" of="$out/fsck-$cname.part" bs=512 skip=$((off / 512)) 2>/dev/null
        fsck_ok=1
        fsck.fat -n "$out/fsck-$cname.part" >"$out/fsck-$cname.log" 2>&1 || { echo "  FAIL: fsck.fat"; fsck_ok=0; }
        rm -f "$out/fsck-$cname.part"
        [ $fsck_ok = 1 ] && [ $# = 2 ] && echo "  fsck.fat: clean"
        [ $fsck_ok = 1 ]
        exit
    fi
    dev=$(hdiutil attach -nomount -readonly "$img" | awk '$1 ~ /s[0-9]+$/ {d = $1} END {print d}')
    whole=${dev%s*}
    fsck_ok=1
    case $fs in ExFAT) fsck_exfat -n "$dev" >"$out/fsck-$cname.log" 2>&1 || { echo "  FAIL: fsck_exfat"; fsck_ok=0; } ;;
                *) fsck_msdos -n "$dev" >"$out/fsck-$cname.log" 2>&1 || { echo "  FAIL: fsck_msdos"; fsck_ok=0; } ;; esac
    detach "$whole"
    [ $fsck_ok = 1 ] && [ $# = 2 ] && echo "  macOS: fsck clean"
    [ $fsck_ok = 1 ]
)

# card_fsck, then the save file's bytes: 512 of them, starting with MAGIC,
# a run count at byte 8 (card_check NAME FS RUNS [/PATH/OF.SAV MAGIC]:
# /SDCARD.SAV and PCSAVE1)
card_check() { check_card "$@" || status=1; }
check_card() (
    cname=$1; fs=$2; runs=$3; save=${4:-/SDCARD.SAV}; magic=${5:-PCSAVE1}
    ok=1
    fsck_card "$cname" "$fs" quiet || ok=0
    img=$out/card-$cname.cdr
    mnt=$out/mnt-$cname
    mkdir -p "$mnt"
    if [ $have_hdiutil = 1 ]; then
        hdiutil attach -quiet -readonly -nobrowse -mountpoint "$mnt" "$img"
        file=$mnt$save
    else
        # (Linux: mtools copies the save out, the partition at its byte offset)
        file=$out/save-$cname.bin
        rm -f "$file"
        MTOOLS_SKIP_CHECK=1 mcopy -n -i "$img@@$(part_offset "$img")" "::$save" "$file" 2>/dev/null || true
    fi
    got=$(python3 -I -c 'import struct,sys; d=open(sys.argv[1],"rb").read(); print(len(d), d[:len(sys.argv[2])].decode(), struct.unpack_from("<I", d, 8)[0])' "$file" "$magic" 2>&1) || true
    [ $have_hdiutil = 0 ] || detach "$mnt"
    if [ "$got" = "512 $magic $runs" ]; then echo "  $([ $have_hdiutil = 1 ] && echo macOS || echo fsck.fat): fsck clean, $save is 512 bytes, run $runs"
    else echo "  FAIL: $save on the card: $got (wanted run $runs)"; ok=0; fi
    [ $ok = 1 ]
)

# test/b2b, made wrong on purpose: the model must fail it with PATTERN
# (b2b_fails NAME LIST_T BLANK_WRITES PATTERN [K]: K, its sound as 100
# writes of K bytes), and MAME see the gaps
b2b_fails() {
    o=$out/$1
    rm -rf "$o"; mkdir -p "$o"
    printf '%s\n' "$1"
    "$kit/test/host/build.sh" "$kit/test/b2b" "$o/run" 2>"$o/build.log" || { echo "  the Mac build FAILED"; status=1; return 0; }
    if PC_OUT=$o PC_END=500 PC_BACK_TO_BACK=1 PC_B2B_T=$2 PC_B2B_VB=$3 PC_B2B_PSG=${5:-0} "$o/run" >"$o/out.txt"; then
        echo "  FAIL: the model passed it"; status=1
    elif grep -q "$4" "$o/out.txt"; then
        echo "  the model fails it, as it should: $(grep -o "$4" "$o/out.txt" | head -1)"
    else
        echo "  FAIL: the model failed it for something else:"; head -3 "$o/out.txt" | sed 's/^/    /'; status=1
    fi
    if [ $have_mame = 1 ] && [ "$3" = 0 ]; then
        "$kit/tools/mame-replay.sh" "$o/lists.bin" "$o" 60 >"$o/mame.log" 2>&1 || true
        if grep -q ' [1-9][0-9]* of them followed by a wait' "$o/mame.log"; then
            echo "  MAME: $(grep -o '[0-9]* of them followed by a wait' "$o/mame.log")"
        else echo "  FAIL in MAME: no wait seen"; tail -3 "$o/mame.log" | sed 's/^/    /'; status=1; fi
    fi
}

# ---- the plugin in src/ (tools/new-plugin.py rewrites this part) ----
# Each run fails on any rule the models see (test/host/host.c). After a
# run's folder, add what your plugin's log must show, as grep -E patterns:
# its note ('note "Saved"'), PSG bytes ('psg 9F'), MIDI ('midi 90 3C').
# The game needs MAME's Mario Bros. set (mariof, mario.zip), which isn't
# in the repository: MARIO_ZIP=path/to/mario.zip test/run.sh mario. Without
# it, only the message for a card without the ROMs is tested.
mario_opts="--src ../lib/arcade/arc*.c --src ../lib/scalen/sc*.c --include ../lib/arcade --include ../lib/scalen --define Z80_COMPACT=1 --define Z80_NO_TRACE"

# a file's bytes on a card image, in hex, or "none" (card_bytes IMAGE /PATH)
card_bytes() (
    img=$1; path=$2
    if [ $have_hdiutil = 1 ]; then
        mnt=$out/mnt-bytes; mkdir -p "$mnt"
        hdiutil attach -quiet -readonly -nobrowse -mountpoint "$mnt" "$img"
        if [ -f "$mnt$path" ]; then od -An -tx1 -v "$mnt$path" | tr -d ' \n'; else printf none; fi
        detach "$mnt"
    else
        f=$out/card-bytes.bin; : > "$f"
        MTOOLS_SKIP_CHECK=1 mcopy -n -o -i "$img@@$(part_offset "$img")" "::$path" "$f" 2>/dev/null || true
        if [ -s "$f" ]; then od -An -tx1 -v "$f" | tr -d ' \n'; else printf none; fi
    fi
)
# the same piece of two pictures, each pixel as the nearest of the console's
# colours: "same" or "different" (crop_same A.png B.png X Y W H)
crop_same() {
    python3 -I - "$kit/tools" "$@" <<'PY'
import sys
sys.path.insert(0, sys.argv[1])
import png256
a, b = (png256.read(p)[2] for p in sys.argv[2:4])
x, y, w, h = map(int, sys.argv[4:8])
same = all(png256.nearest(a[j][i]) == png256.nearest(b[j][i]) for j in range(y, y + h) for i in range(x, x + w))
print("same" if same else "different")
PY
}
mario_card() (      # mario_card NAME [ZIP]: card-mario-NAME.cdr, FAT32, with ZIP as /MARIO/mario.zip
    tree=$out/tree-mario-$1
    rm -rf "$tree" "$out/card-mario-$1.cdr"
    mkdir -p "$tree/PLUGINS/ARCADE"
    if [ -n "$2" ]; then mkdir -p "$tree/MARIO" && cp "$2" "$tree/MARIO/mario.zip"; fi
    "$kit/tools/mkcard.sh" "$tree" "$out/card-mario-$1.cdr" fat32 mbr >/dev/null
)
if wanted mario-noroms; then
    mario_card noroms
    # shellcheck disable=SC2086
    PC_CARD=$out/card-mario-noroms.cdr PC_END=3000 run mario-noroms "$kit/src" $mario_opts \
        'note "MARIO: 14 of 14 ROMs missing"' 'back to the menu'
fi
if wanted mario; then
    if [ -z "${MARIO_ZIP:-}" ] || [ ! -f "$MARIO_ZIP" ]; then
        echo "mario"; echo "  (skipped: no MARIO_ZIP, MAME's mario.zip)"
    else
        mario_card game "$MARIO_ZIP"
        # attract, a coin (*), one player (1), then walk and jump; controller 2 and a pad too
        # shellcheck disable=SC2086
        PC_CARD=$out/card-mario-game.cdr PC_END=40000 PC_SCRIPT="$(cat "$kit/test/mario/plugin.script")" \
            run mario "$kit/src" $mario_opts 'note "MARIO [0-9]+/s 0L [0-9.]+ms s0 h0"' 'back to the menu'
    fi
fi
# The set the menu found (firmware 1.11, PC_NEED0) when it isn't Mario
# Bros.' set: the screen says which files are missing, and the menu is told
# it was the wrong one (cvsd_need_bad), so it asks for another next time
if wanted mario-wrong; then
    tree=$out/tree-mario-wrong
    rm -rf "$tree"; mkdir -p "$tree/MAME"
    python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1], "w").writestr("readme.txt", "not a ROM")' "$tree/MAME/mario.zip"
    "$kit/tools/mkcard.sh" "$tree" "$out/card-mario-wrong.cdr" fat32 mbr >/dev/null
    # shellcheck disable=SC2086
    PC_CARD=$out/card-mario-wrong.cdr PC_NEED0=/MAME/mario.zip PC_END=3000 run mario-wrong "$kit/src" $mario_opts \
        'note "MARIO: 14 of 14 ROMs missing"' 'cvsd_need_bad\(0\): /MAME/mario.zip'
fi
# With MARIO_ZIP (the user's own set): the set where the menu found it, in
# a folder of the user's own
if wanted mario-need; then
    if [ -z "${MARIO_ZIP:-}" ] || [ ! -f "$MARIO_ZIP" ]; then
        echo "mario-need"; echo "  (skipped: no MARIO_ZIP, MAME's mario.zip)"
    else
        tree=$out/tree-mario-need
        rm -rf "$tree"; mkdir -p "$tree/MAME/roms"
        cp "$MARIO_ZIP" "$tree/MAME/roms/mario.zip"
        "$kit/tools/mkcard.sh" "$tree" "$out/card-mario-need.cdr" fat32 mbr >/dev/null
        # shellcheck disable=SC2086
        PC_CARD=$out/card-mario-need.cdr PC_NEED0=/MAME/roms/mario.zip PC_END=4000 run mario-need "$kit/src" $mario_opts \
            'note "MARIO [0-9]+/s'
    fi
fi
# With MARIO_ZIP: the settings page (keypad 3, lib/dips). The card has
# mario.dip next to the set, 16 zero bytes, as the menu (firmware 1.14)
# makes it. Controller 2's keypad 3 opens the page 1 s in, Lives goes from
# 3 to 5, controller 1's 3 closes it: the file gets the settings, the board
# starts again, and a game shows 4 Marios in reserve. Then the page again
# in play from a pad's Home, shut with fire and nothing changed: the game
# carries on, 0 late. Then the same card again with the page left shut: 5
# lives from the file. A card whose page is never opened keeps its 16 zeros
# and 3 lives. And a card with no file (an older menu): the page says the
# change isn't saved, the game has 5 lives all the same, and no file is made.
if wanted mario-dips; then
  if [ -z "${MARIO_ZIP:-}" ] || [ ! -f "$MARIO_ZIP" ]; then echo "mario-dips"; echo "  (skipped: no MARIO_ZIP, MAME's mario.zip)"
  else
    tree=$out/tree-mario-dips
    rm -rf "$tree"; mkdir -p "$tree/ARCADE" "$tree/PLUGINS/ARCADE"
    cp "$MARIO_ZIP" "$tree/ARCADE/mario.zip"
    "$kit/tools/mkcard.sh" "$tree" "$out/card-mario-nodip.cdr" fat32 mbr >/dev/null
    head -c 16 /dev/zero > "$tree/ARCADE/mario.dip"
    "$kit/tools/mkcard.sh" "$tree" "$out/card-mario-dips.cdr" fat32 mbr >/dev/null
    cp "$out/card-mario-dips.cdr" "$out/card-mario-dips0.cdr"
    page="1000:key2=3 1100:key2= 1500:snap=page 1600:joy=right 1700:joy= 1800:joy=right 1900:joy= 2000:snap=changed
          2200:key=3 2300:key="
    play="5000:key=* 5200:key= 7000:key=1 7300:key= 9500:snap=lives"
    # shellcheck disable=SC2086
    PC_END=16000 PC_CARD=$out/card-mario-dips.cdr PC_NEED0=/ARCADE/mario.zip \
        PC_SCRIPT="$page $play 12000:pad=home 12100:pad= 12500:snap=again 13000:joy=fire 13100:joy= 15500:snap=back" \
        run mario-dips "$kit/src" $mario_opts 'note "MARIO [0-9]+/s 0L [0-9.]+ms s0 h0"'
    got=$(card_bytes "$out/card-mario-dips.cdr" /ARCADE/mario.dip)
    case $got in 444950530101020000000000*) echo "  card: mario.dip is the page's: $got (lives 5)" ;;
    *) echo "  FAIL: mario.dip is $got"; status=1 ;; esac
    card_fsck mario-dips "MS-DOS FAT32"
    # shellcheck disable=SC2086
    PC_END=10000 PC_CARD=$out/card-mario-dips.cdr PC_NEED0=/ARCADE/mario.zip PC_SCRIPT="$play" \
        run mario-dips-kept "$kit/src" $mario_opts 'note "MARIO [0-9]+/s 0L [0-9.]+ms s0 h0"'
    # shellcheck disable=SC2086
    PC_END=10000 PC_CARD=$out/card-mario-dips0.cdr PC_NEED0=/ARCADE/mario.zip PC_SCRIPT="$play" \
        run mario-dips-shut "$kit/src" $mario_opts 'note "MARIO [0-9]+/s 0L [0-9.]+ms s0 h0"'
    got=$(card_bytes "$out/card-mario-dips0.cdr" /ARCADE/mario.dip)
    [ "$got" = 00000000000000000000000000000000 ] && echo "  card: mario.dip left as it was (16 zeros)" ||
        { echo "  FAIL: mario.dip of a page never opened is $got"; status=1; }
    # shellcheck disable=SC2086
    PC_END=10000 PC_CARD=$out/card-mario-nodip.cdr PC_NEED0=/ARCADE/mario.zip PC_SCRIPT="$page $play" \
        run mario-dips-nofile "$kit/src" $mario_opts 'note "MARIO: settings not saved"'
    got=$(card_bytes "$out/card-mario-nodip.cdr" /ARCADE/mario.dip)
    [ "$got" = none ] && echo "  card: no mario.dip made" || { echo "  FAIL: mario.dip made: $got"; status=1; }
    # the Marios in reserve, under the score
    crop="0 0 256 40"
    p=$out/mario-dips/lives.png k=$out/mario-dips-kept/lives.png
    n=$out/mario-dips-nofile/lives.png d=$out/mario-dips-shut/lives.png
    # shellcheck disable=SC2086
    if [ "$(crop_same "$p" "$k" $crop)" = same ] && [ "$(crop_same "$p" "$n" $crop)" = same ] &&
       [ "$(crop_same "$p" "$d" $crop)" = different ]; then
        echo "  pictures: the Marios in reserve the same with the page's 5 lives, from the file and unsaved; another with 3"
    else
        # shellcheck disable=SC2086
        echo "  FAIL: the Marios in reserve: kept $(crop_same "$p" "$k" $crop), unsaved $(crop_same "$p" "$n" $crop), 3 lives $(crop_same "$p" "$d" $crop)"
        status=1
    fi
  fi
fi
# ---- the examples ----
# (left out with examples/: tools/new-plugin.py --examples keeps them)

[ $status = 0 ] && if [ $have_mame = 1 ]; then echo "all checks passed (pictures: $out/*/screen.png)"
else echo "all checks passed on the models, with no MAME step (above: why) (pictures: $out/*/screen.png)"; fi
exit $status
