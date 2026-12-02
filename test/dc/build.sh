#!/bin/sh
# test/dc/build.sh OUT -- the board model's Mac host (dchost.c), for the
# MAME compares (test/dc/compare.sh). Extra cc options after OUT.
set -e
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
out=${1:?usage: test/dc/build.sh OUT [cc options]}
shift
sdk=$top/sdk/firmware/revc
${CC:-cc} -std=c11 -O2 -g -Wall -Wextra -Wno-missing-field-initializers -DDC_TAPS -DDCP_TEST -DCVF_CTRL2 -DARC_ROMS_NO_CARD "$@" \
    -I"$top/src" -I"$top/src/dcz80" -I"$top/lib" -I"$sdk/sdk" -I"$sdk/sdplayer" \
    "$here/dchost.c" "$top/src/dcboard.c" "$top/src/dcvideo.c" "$top/src/dcsound.c" "$top/src/dcroms.c" \
    "$top/src/dcpic.c" "$top/lib/scalen/scalen.c" "$top/lib/arcade/arcscreen.c" "$top/lib/arcade/arclist.c" \
    "$top/lib/arcade/arcroms.c" "$sdk/sdk/swzip.c" "$sdk/sdplayer/fsro.c" -lm -o "$out"
