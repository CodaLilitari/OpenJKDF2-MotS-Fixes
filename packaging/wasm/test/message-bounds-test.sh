#!/bin/sh
# Builds and runs message-bounds-test.c on the tree's own chat and saber
# handlers, cut out of src/, plain and with the address and undefined
# behavior sanitizers. From the top of the source tree:
#
#   sh packaging/wasm/test/message-bounds-test.sh [other source tree]
#
# Another tree runs the same tests on that tree's code.
set -eu

top=$(cd "$(dirname "$0")/../../.." && pwd)
tree=${1:-$top}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
touch "$out/globals.h"

# Prints the function in src/$1 whose first line starts with $2.
cut_out() {
    if ! awk -v a="$2" '
            !p && index($0, a) == 1 && !/;[ \t\r]*$/ { p = 1 }
            p { print }
            p && index($0, "}") == 1 { done = 1; exit }
            END { exit !done }' "$tree/src/$1"
    then
        echo "message-bounds-test.sh: no \"$2\" in src/$1" >&2
        exit 1
    fi
}

{
    cut_out Dss/sithMulti.c 'int sithMulti_ProcessChat('
    cut_out Dss/jkDSS.c 'int jkDSS_ProcessSetSaberInfo2('
} > "$out/message-bounds-code.inc"

build() {
    name=$1; shift
    cc -std=gnu11 -Wall -Werror -Wno-unused-variable -Wno-unused-function -Wno-unused-value -Wno-parentheses -Wno-strict-aliasing \
        -Wno-array-bounds -Wno-stringop-overflow -fno-strict-aliasing "$@" \
        -DPLATFORM_WSRELAY -DQOL_IMPROVEMENTS -DNO_JK_MMAP -DLINUX -DSTDSOUND_OPENAL \
        -I"$tree/src" -I"$out" "$top/packaging/wasm/test/message-bounds-test.c" -lm -o "$out/$name"
    "$out/$name"
}

echo "== host (cc)"
build message-bounds-test -O2
echo "== host ASan+UBSan"
build message-bounds-test-asan -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment \
    -fno-sanitize-recover=all -fno-omit-frame-pointer
