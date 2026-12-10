#!/bin/sh
set -eu
top=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
sed -n '/^#define SITHRENDER_EMISSION_TINT/,/^\/\/ Added: colored saber glow. Room for/{
    /^\/\/ Added: colored saber glow. Room for/!p
}' "$top/src/Engine/sithRender.c" > "$out/projectile-glow.inc"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -I"$out" "$top/packaging/wasm/test/projectile-glow-test.c" -o "$out/test"
"$out/test"
