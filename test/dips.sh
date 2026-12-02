#!/bin/sh
# test/dips.sh -- the settings page (keypad 3, lib/dips) on the Mac.
#
#   DC_ROMS=path/to/docastle.zip [MAME_ROMPATH=folder/with/coleco.zip] test/dips.sh
#
#   1. lib/dips's own test: the keys, the page's lines, the file's bytes
#   2. test/dc/restart.c: dc_power_on() again with the switches changed is
#      the board at power on with them, a 60th at a time (after a game
#      under way), as dcg_restart() starts it again
#   3. src/ on the kit's model of the console and the card (test/host), as
#      test/run.sh runs it:
#        dips-menu   a card as firmware 1.14's menu leaves it (docastle.dip,
#                    16 zeros, made beside the set): keypad 3, down to LIVES,
#                    right twice (3 to 5), keypad 3 again: the file has them,
#                    the game starts again, and a game has 5 lives
#        dips-kept   the same card again, the page left shut: 5 from the start
#        dips-old    a card with no docastle.dip (a menu before 1.14): the
#                    page says the change isn't kept, the game has 5 all the
#                    same, and no file is made (the plugin makes none:
#                    DIPS_NO_CREATE, src/dcdips.c)
#        dips-none   a card with no docastle.dip, the page never opened: no
#                    file, 3 lives
#      Each run's lists then go to the real kernel in headless MAME
#      (tools/mame-replay.sh, with the BIOS in MAME_ROMPATH), and MAME's
#      picture must be the model's.
#
# The lives are Mr. Do's heads under the score in the right-hand column:
# one less than the lives. test/dc/compare.sh with DC_DSW="5e ff" checks
# the board against MAME with the switches changed. Output in a new folder
# each time, $TMPDIR/docastle-dips.XXXXXX (it says which).
set -e
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/.." && pwd)
out=$(mktemp -d "${TMPDIR:-/tmp}/docastle-dips.XXXXXX")
echo "(output in $out)"
status=0
cc=${CC:-cc}
flags="-std=c11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wno-missing-field-initializers"
sdk=$top/sdk/firmware/revc

echo "lib/dips"
# shellcheck disable=SC2086
$cc $flags -I"$top/lib" "$top/lib/dips/test.c" "$top/lib/dips/dips.c" -o "$out/dips-test"
"$out/dips-test" | tail -1 || status=1

[ -n "$DC_ROMS" ] || { echo "(the rest needs DC_ROMS, MAME's docastle.zip)"; exit $status; }
[ -f "$DC_ROMS" ] || { echo "test/dips.sh: no $DC_ROMS" >&2; exit 2; }

echo "restart"
$cc -std=c11 -O2 -g -Wall -Wextra -Wno-missing-field-initializers -DARC_ROMS_NO_CARD -I"$top/src" -I"$top/src/dcz80" \
    -I"$top/lib" -I"$sdk/sdk" -I"$sdk/sdplayer" "$here/dc/restart.c" "$top/src/dcboard.c" "$top/src/dcroms.c" \
    "$top/lib/arcade/arcroms.c" "$sdk/sdk/swzip.c" -o "$out/restart"
"$out/restart" "$DC_ROMS" fresh "$out/fresh.txt" | sed 's/^/  /'
"$out/restart" "$DC_ROMS" again "$out/again.txt" | sed 's/^/  /'
if cmp -s "$out/fresh.txt" "$out/again.txt"; then echo "  restarted with medium and 5 lives: the board as at power on with them, a minute"
else echo "  FAIL: the restarted board differs from one powered on: $(cmp "$out/fresh.txt" "$out/again.txt")"; status=1; fi

# the plugin's src/ on the model, as test/run.sh builds it (its Z80,
# lib/arcade and lib/scalen, as CMakeLists.txt builds it)
nl='
'
bopts="--include${nl}dcz80${nl}--define${nl}Z80_NO_TRACE=1${nl}--define${nl}Z80_COMPACT=1${nl}--src${nl}../lib/arcade/arclist.c$nl"
bopts="$bopts--src${nl}../lib/arcade/arcdac.c${nl}--src${nl}../lib/arcade/arcscreen.c${nl}--src${nl}../lib/arcade/arcroms.c$nl"
bopts="$bopts--src${nl}../lib/scalen/scalen.c"
set -f; IFS=$nl
# shellcheck disable=SC2086
if ! sh "$here/host/build.sh" "$top/src" "$out/run" $bopts > "$out/build.log" 2>&1; then built=0; else built=1; fi
set +f; IFS=' 	'"$nl"
[ $built = 1 ] || { echo "FAIL: the model's build:"; tail "$out/build.log"; exit 1; }
if grep -v '^ld: warning' "$out/build.log" | grep -q 'warning:'; then echo "FAIL: warnings:"; grep 'warning:' "$out/build.log" | head; status=1; fi
have_mame=0
if [ -n "$MAME_ROMPATH" ] && command -v mame >/dev/null 2>&1 && command -v sjasmplus >/dev/null 2>&1; then have_mame=1; fi

card() {        # card NAME [dip]: docastle.zip in /ARCADE, and the menu's docastle.dip with "dip"
    rm -rf "$out/tree-$1"
    mkdir -p "$out/tree-$1/ARCADE" "$out/tree-$1/PLUGINS"
    cp "$DC_ROMS" "$out/tree-$1/ARCADE/docastle.zip"
    [ "$2" != dip ] || head -c 16 /dev/zero > "$out/tree-$1/ARCADE/docastle.dip"
    "$top/tools/mkcard.sh" "$out/tree-$1" "$out/$1.cdr" fat32 mbr >/dev/null
}
dip_of() {      # dip_of CARD: docastle.dip's bytes in hex ("none": no file)
    mkdir -p "$out/mnt"
    hdiutil attach -quiet -readonly -nobrowse -mountpoint "$out/mnt" "$1"
    if [ -f "$out/mnt/ARCADE/docastle.dip" ]; then od -An -tx1 "$out/mnt/ARCADE/docastle.dip" | tr -d ' \n'; else echo none; fi
    hdiutil detach -quiet "$out/mnt"
}
model() {       # model NAME CARD SCRIPT
    o=$out/$1
    mkdir -p "$o"
    echo "$1"
    PC_OUT=$o PC_CARD=$2 PC_NEED0=/ARCADE/docastle.zip PC_END=16000 PC_SCRIPT=$3 "$out/run" >"$o/run.log" 2>&1 || true
    if grep -Eq '^FAIL|^  FAIL|FAILED|runtime error' "$o/run.log"; then
        echo "  FAIL:"; grep -E '^FAIL|^  FAIL|FAILED|runtime error' "$o/run.log" | head -5 | sed 's/^/    /'; status=1
    fi
    grep -o 'note "DOCASTLE[^"]*"' "$o/log.txt" | tail -1 | sed 's/^/  /'
    grep -q 'note "DOCASTLE [0-9]*/s' "$o/log.txt" || { echo "  FAIL: no game note"; status=1; }
    if [ $have_mame = 1 ]; then
        if "$top/tools/mame-replay.sh" "$o/lists.bin" "$o" 120 >"$o/mame.log" 2>&1 &&
           python3 -I "$top/tools/png256.py" same "$o/screen.png" "$o/mame-256x192.png" >>"$o/mame.log" 2>&1; then
            echo "  MAME: the real kernel shows the same picture ($(grep -o '[0-9]* of [0-9]* lists run' "$o/mame.log"))"
            if grep -q 'lists back to back' "$o/mame.log" && ! grep -q ' 0 of them followed by a wait' "$o/mame.log"; then
                echo "  FAIL in MAME: $(grep 'back to back' "$o/mame.log" | sed 's/^replay: //')"; status=1
            fi
        else echo "  FAIL in MAME:"; tail -3 "$o/mame.log" | sed 's/^/    /'; status=1; fi
    fi
}
# 3: the page; down, down: LIVES; right, right: 3 to 5; 3: back, the game
# again; a coin and a start once it's past its start-up
page="2000:key=3 2100:key= 2500:snap=page 2600:joy=down 2700:joy= 2800:joy=down 2900:joy= 3000:joy=right 3100:joy=
      3200:joy=right 3300:joy= 3600:snap=changed 3700:key=3 3800:key= 6000:key=* 6200:key= 7500:key=1 7700:key=
      13000:snap=game"
page=$(echo $page)      # one line: the model's script reads up to a space, not a line's end
plain="6000:key=* 6200:key= 7500:key=1 7700:key= 13000:snap=game"
lives5=444950530102$(printf '%02x' 0x5f)ff
card menu dip
model dips-menu "$out/menu.cdr" "$page"
d=$(dip_of "$out/menu.cdr")
case $d in "$lives5"*) echo "  docastle.dip: $d (lives 5)" ;; *) echo "  FAIL: docastle.dip is $d"; status=1 ;; esac
model dips-kept "$out/menu.cdr" "$plain"
card old
model dips-old "$out/old.cdr" "$page"
d=$(dip_of "$out/old.cdr")
if [ "$d" = none ]; then echo "  no docastle.dip made"; else echo "  FAIL: docastle.dip is $d"; status=1; fi
card none
model dips-none "$out/none.cdr" "$plain"
d=$(dip_of "$out/none.cdr")
if [ "$d" = none ]; then echo "  no docastle.dip made"; else echo "  FAIL: docastle.dip is $d"; status=1; fi
python3 -I - "$out" "$top/tools" <<'PYEND' || status=1
import sys
sys.path.insert(0, sys.argv[2])
import png256
bad = 0
# the lives: Mr. Do's heads in the right-hand column, counted along lines
# 137 and 145 (one less than the lives); 5 for dips-menu (after the
# restart), dips-kept (from the file) and dips-old (for as long as it
# runs), 3 for dips-none
for name, want in (("dips-menu", 5), ("dips-kept", 5), ("dips-old", 5), ("dips-none", 3)):
    _, _, rows = png256.read(sys.argv[1] + "/" + name + "/game.png")
    n = 1
    for y in (137, 145):
        lit = [rows[y][x] != (0, 0, 0) for x in range(200, 248)]
        n += sum(1 for i in range(len(lit)) if lit[i] and (i == 0 or not lit[i - 1]))
    print("  %s: %d lives" % (name, n) if n == want else "  FAIL: %s shows %d lives, not %d" % (name, n, want))
    bad += n != want
# the page's line 19 (lines 152-159), "NOT SAVED: GET FIRMWARE 1.14", on a
# card without the menu's file only
for name, want in (("dips-menu", False), ("dips-old", True)):
    _, _, rows = png256.read(sys.argv[1] + "/" + name + "/changed.png")
    lit = any(p != (0, 0, 0) for y in range(152, 160) for p in rows[y])
    print("  %s: the page %s" % (name, "says the change isn't kept" if lit else "says nothing of keeping it")
          if lit == want else "  FAIL: %s's page %s the not-saved line" % (name, "has" if lit else "lacks"))
    bad += lit != want
sys.exit(1 if bad else 0)
PYEND
[ $status = 0 ] && echo "dips: all passed" || echo "dips: FAILED"
exit $status
