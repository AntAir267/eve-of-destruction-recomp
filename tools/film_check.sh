#!/usr/bin/env bash
# Test Drive: Eve of Destruction - the films check (DESIGN.md, "Checks").
#
# Headless, 130 s, with the film trace on (EOD_FILM_TRACE, recomp_hooks.c):
# no input for 70 s (the boot films, the title, the attract film that plays
# when the title is left alone), then Start every 3 s from 70 s to 94 s into
# the menus (mainmenu.xmv behind them) and a race's loading screen. A picture
# is grabbed every second (EOD_FILM_SHOTS) and kept as PNG in work/films/shots.
#
# PASS: no crash, stub or unresolved call; at least one film played and
# returned; no stall on a negative frame time. The pictures are for looking at.
#
# Usage: tools/film_check.sh [BIN]   (default bin/eod)
set -uo pipefail
EOD="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${1:-$EOD/bin/eod}"
GAME="${EOD_GAME_DIR:-$HOME/.local/share/eod-native/game}"
OUT="$EOD/work/films"
rm -rf "$OUT"; mkdir -p "$OUT/shots" "$OUT/saves"

S=""
for t in $(seq 70000 3000 94000); do S="$S${S:+,}$t:start:200"; done

EOD_FILM_TRACE=1 EOD_FILM_SHOTS="$OUT/shots/s,1000" \
RECOMP_PAD_SCRIPT="$S" RECOMP_HANG_WATCHDOG=30 \
    timeout -s INT 130 "$BIN" --headless --game-dir "$GAME" --save-dir "$OUT/saves" \
    > "$OUT/run.log" 2>&1
rc=$?
L="$OUT/run.log"
if command -v mogrify >/dev/null; then
    mogrify -format png -resize 50% "$OUT"/shots/*.bmp 2>/dev/null && rm -f "$OUT"/shots/*.bmp
fi
fail=()
[[ $rc -eq 124 || $rc -eq 130 ]] || fail+=("exit $rc (expected the 130 s timeout)")
grep -q '\[CRASH\] signal' "$L" && fail+=("crash")
grep -q 'Failed to resolve VA' "$L" && fail+=("unresolved calls")
grep -q '^\[STUB\] unresolved' "$L" && fail+=("stubs reached")
grep -q '\[EOD\] film: play from .* returned' "$L" || fail+=("no film played to its end")
grep -q '\[EOD\] film: negative queued time' "$L" && fail+=("a film's queued frame time went negative")
{
    echo "eod films $(date -Is) $BIN"
    grep -E '\[EOD\] film: (play|Enable)' "$L"
    echo "updates: $(grep -c '\[EOD\] film: UpdateOverlay' "$L") logged; shots: $(ls "$OUT/shots" | wc -l)"
    if ((${#fail[@]})); then printf 'FAIL: %s\n' "${fail[@]}"; else echo PASS; fi
} | tee "$OUT/summary.txt"
((${#fail[@]} == 0))
