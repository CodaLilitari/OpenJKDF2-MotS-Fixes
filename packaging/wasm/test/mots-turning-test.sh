#!/bin/sh
# Builds and runs mots-turning-test.c on this tree's own src/World/sithTrackThing.c:
# things that turn about a post, go round for good, or turn on their way from stop to
# stop, in Jedi Knight and in Mysteries of the Sith.
#
#   sh packaging/wasm/test/mots-turning-test.sh
set -eu

top=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
echo 'extern struct HostServices* pSithHS;' > "$out/globals.h"

build() {
    "$@" -std=gnu11 -Wall -Werror -Wno-unused -Wno-parentheses -Wno-strict-aliasing -Wno-array-bounds -fno-strict-aliasing \
        -DPLATFORM_WSRELAY -DQOL_IMPROVEMENTS -DNO_JK_MMAP -DLINUX -DSTDSOUND_OPENAL -I"$top/src" -I"$out" \
        "$top/packaging/wasm/test/mots-turning-test.c" "$top/src/World/sithTrackThing.c" \
        "$top/src/Primitives/rdMatrix.c" "$top/src/Primitives/rdVector.c" "$top/src/Primitives/rdMath.c" "$top/src/General/stdMath.c" -lm -o "$out/test"
    ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 "$out/test"
}
build "${CC:-cc}" -O2
build "${CC:-cc}" -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=all -fno-omit-frame-pointer
