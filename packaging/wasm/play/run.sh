#!/bin/bash
# One play test, what it said, and its screenshots on one sheet (Linux):
#   GAME=<game folder> CHROME=<chrome-headless-shell> bash run.sh <test.mjs> <web folder> [the test's own arguments]
# WORK: where the browsers and the logs go; SECS: how long it may take; NEED: how many MB have to be free first, KEEP: and how many have to stay free (500)
# TAIL: how much of each player's own log to show; SHARED=1: one Chrome for all players, which takes some 300 MB less
HERE=$(cd "$(dirname "$0")" && pwd); export WORK=${WORK:-${TMPDIR:-/tmp}/jkweb-play}; OUT=$WORK/out
[ $# -ge 2 ] || { sed -n '2,6p' "$0"; exit 2; }
rm -rf "$OUT"; mkdir -p "$OUT"
free_mb() { awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo; }
[ "$(free_mb)" -ge "${NEED:-2000}" ] || { echo "only $(free_mb) MB free: not started"; exit 3; }
TEST=$1; shift
timeout -k 3 "${SECS:-300}" node "$HERE/$TEST" "$@" > "$WORK/run.log" 2>&1 & T=$!
# Whatever else runs here must not go short of memory: the test stops first.
( low=0; while sleep 1; do a=$(free_mb); echo "$a" >> "$WORK/free.log"; if [ "$a" -lt "${KEEP:-500}" ]; then low=$((low+1)); else low=0; fi; [ $low -lt 2 ] || { echo "stopped: memory ran short" >> "$WORK/run.log"; kill $T; break; }; done ) & M=$!
: > "$WORK/free.log"; wait $T; r=$?; kill $M 2>/dev/null; [ $r != 124 ] || echo "stopped after ${SECS:-300} s"
cut -c1-"${WIDE:-400}" "$WORK/run.log"
for p in "$OUT"/*.log; do [ -f "$p" ] && [ "${TAIL:-0}" -gt 0 ] && { echo "== $p"; cut -c1-230 "$p" | tail -"$TAIL"; }; done
if ls "$OUT"/*.jpg >/dev/null 2>&1; then python3 "$HERE/sheet.py" "$WORK/sheet.jpg" "${ACROSS:-4}" 400 "$OUT"/*.jpg && echo "screenshots: $WORK/sheet.jpg"; fi
echo "least memory free: $(sort -n "$WORK/free.log" | head -1) MB"
! grep -q "FAILED" "$WORK/run.log"
