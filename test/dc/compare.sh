#!/bin/sh
# test/dc/compare.sh [random SEED | sweep] [FRAMES] -- the board model
# against MAME, frame for frame: both CPUs' registers and RAM, the sprite,
# video and colour RAM, every write to the latch and the sound chips (and
# its time), and a picture a second (dcvideo.c's against MAME's screen).
#
#   DC_ROMS=~/roms/docastle.zip sh test/dc/compare.sh random 1 7200
#   DC_ROMS=~/roms/docastle.zip sh test/dc/compare.sh sweep 7200
#
# random SEED: mkscript.py's seeded walk (DC_PLAYERS=2: a two-player
# game); sweep: left and right with the hammer every 8 frames. FRAMES
# defaults to 3600 (a minute). MAME runs headless through
# tools/mame-compare/mame-dump.sh. Everything goes in
# $TMPDIR/docastle-compare (set TMPDIR to your own folder). DC_DSW="5e ff"
# sets the DIP switches DSW1 and DSW2 (hex, as MAME's ports read them; its
# defaults df ff): the model gets them with -dsw1 and -dsw2, MAME through
# a cfg file (mame-dump.sh -cfg), as if set in its menu.
set -e
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
[ -n "$DC_ROMS" ] && [ -f "$DC_ROMS" ] || { echo "compare.sh: set DC_ROMS to your docastle.zip (MAME's set)" >&2; exit 2; }
kind=${1:-random}
case $kind in
random) seed=${2:-1}; frames=${3:-3600}; name=random$seed${DC_PLAYERS:+-p$DC_PLAYERS} ;;
sweep) seed=0; frames=${2:-3600}; name=sweep ;;
*) echo "compare.sh: random SEED or sweep" >&2; exit 2 ;;
esac
out=${TMPDIR:-/tmp}/docastle-compare/$name-$frames${DC_DSW:+-dsw}
mkdir -p "$out"
cfg= dsw=
if [ -n "${DC_DSW:-}" ]; then
    # shellcheck disable=SC2086
    set -- $DC_DSW
    d1=$((0x$1)) d2=$((0x$2))
    dsw="-dsw1 $1 -dsw2 $2"
    # each switch as MAME's cfg keeps a change made in its menu: mask, MAME's default, the value
    cfg=$out/docastle.cfg
    {
        echo '<?xml version="1.0"?>'
        echo '<mameconfig version="10"><system name="docastle"><input>'
        for f in "DSW1 3 3" "DSW1 4 4" "DSW1 8 8" "DSW1 16 16" "DSW1 32 0" "DSW1 192 192" "DSW2 15 15" "DSW2 240 240"; do
            # shellcheck disable=SC2086
            set -- $f
            v=$d1; [ "$1" = DSW2 ] && v=$d2
            echo "<port tag=\":$1\" type=\"DIPSWITCH\" mask=\"$2\" defvalue=\"$3\" value=\"$((v & $2))\" />"
        done
        echo '</input></system></mameconfig>'
    } > "$cfg"
fi
if [ "$kind" = sweep ]; then
    python3 "$here/mkscript.py" 0 "$frames" --sweep >"$out/script.txt"
else
    python3 "$here/mkscript.py" "$seed" "$frames" ${DC_PLAYERS:+--players "$DC_PLAYERS"} >"$out/script.txt"
fi
sh "$here/build.sh" "$out/dchost"
sh "$top/tools/mame-compare/mame-dump.sh" "$here/docastle.desc" "$out/mame" -roms "$DC_ROMS" -frames "$frames" \
    -script "$out/script.txt" ${cfg:+-cfg "$cfg"} >"$out/mame.txt" 2>&1 || { tail -5 "$out/mame.txt" >&2; exit 1; }
mkdir -p "$out/model"
# shellcheck disable=SC2086
"$out/dchost" -zip "$DC_ROMS" -frames "$frames" -script "$out/script.txt" -dump "$out/model/model.dump" \
    -pix "$out/model/model.pix" -pixevery 60 -taps "$out/model/model.taps" $dsw
python3 "$top/tools/mame-compare/compare.py" "$here/docastle.desc" "$out/mame/mame.dump" "$out/model/model.dump" \
    "$out/mame/mame.pix" "$out/model/model.pix" --taps "$out/mame/mame.taps" "$out/model/model.taps"
