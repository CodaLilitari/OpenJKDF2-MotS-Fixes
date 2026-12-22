#!/bin/bash
# The web engine for the play tests: the tree's own, with testhook.inc added and the host's cheats always on.
#   bash packaging/wasm/play/build.sh <out folder> [jspi|both]
# Needs emmake's tools on the PATH and the build folders build_emcc_jspi (and build_emcc, for both), configured as in
# .github/workflows/wasm.yml. The source and the engines in those folders are put back afterwards.
#   TREE=<folder>: another checkout to build, such as one without this folder
set -e
HERE=$(cd "$(dirname "$0")" && pwd); mkdir -p "$1/jspi"; OUT=$(cd "$1" && pwd); cd "${TREE:-$HERE/../../..}"
SRC=src/Gameplay/jkCoop.c; KEEP=$(mktemp -d); cp -p "$SRC" "$KEEP/source"
trap 'cp "$KEEP/source" "$SRC"; rm -rf "$KEEP"' EXIT
python3 - "$SRC" "$HERE/testhook.inc" <<'PY'
import sys
path, hooks = sys.argv[1:]
s = open(path, newline='').read()
def put(old, new):
    global s
    assert s.count(old) == 1, 'jkCoop.c has changed: ' + old
    s = s.replace(old, new)
put('    return jkCoop_IsActive() && jkCoop_HasRule(JK_COOP_RULE_HOST_CHEATS);', '    return jkCoop_IsActive();')
end = 'void jkCoop_OnEndLevel(int bIsAPath)\n{\n'
put(end, 'extern int jkTest_noEnd;\n' + end + '    if (jkTest_noEnd) return;\n')
open(path, 'w', newline='').write(s + open(hooks).read())
PY
engine() { # <build folder> <where to>
    cp -p "$1/openjkdf2.js" "$1/openjkdf2.wasm" "$KEEP/" 2>/dev/null || true
    make -C "$1" -j"$(nproc)" > "$KEEP/log" 2>&1 || { grep -n "error" "$KEEP/log" | head -20; exit 1; }
    cp "$1/openjkdf2.js" "$1/openjkdf2.wasm" "$2"
    if [ -f "$KEEP/openjkdf2.js" ]; then mv "$KEEP/openjkdf2.js" "$KEEP/openjkdf2.wasm" "$1/"; fi
}
cp packaging/wasm/index.html packaging/wasm/move-out.html packaging/wasm/unzip.js "$OUT/"
engine build_emcc_jspi "$OUT/jspi/"
if [ "${2:-jspi}" = both ]; then engine build_emcc "$OUT/"; fi
ls -l "$OUT"/*.wasm "$OUT"/jspi/*.wasm 2>/dev/null || true
