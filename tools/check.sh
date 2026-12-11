#!/usr/bin/env bash
# Test Drive: Eve of Destruction - the standard check (DESIGN.md, "Checks").
#
# Headless, 150 s: Start every 3 s from 10 s to 34 s takes the game past the
# logos, the memory-unit screen and the menus' defaults (Action, Race,
# Single, Compact, Dennison) into a Shortcut Race (it loads at about 35 s).
# There the test driver (recomp_hooks.c, EOD_AUTOPILOT) drives: it follows
# where the AI cars have driven, backs out of crashes with B, and logs its
# distance once a second (EOD_TELEMETRY).
#
# PASS: the run reaches the timeout (no exit, no crash); no unresolved
# indirect call and no stubbed address reached; the race loaded (overlays.res
# opened); frames still flipping in the race; the race full width; the
# driver covered at least 300 m; frame dumps in work/check/.
#
# Usage: tools/check.sh [BIN]   (default bin/eod)
#   EOD_GAME_DIR   the game files (default ~/.local/share/eod-native/game)
#   EOD_CHECK_OUT  where the results go (default work/check)
set -uo pipefail
EOD="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${1:-$EOD/bin/eod}"
GAME="${EOD_GAME_DIR:-$HOME/.local/share/eod-native/game}"
OUT="${EOD_CHECK_OUT:-$EOD/work/check}"
SAVES="$OUT/saves"
rm -rf "$OUT"; mkdir -p "$OUT/fb" "$SAVES"

S=""
for t in $(seq 10000 3000 34000); do S="$S${S:+,}$t:start:200"; done

EOD_AUTOPILOT=1 EOD_TELEMETRY=1 \
RECOMP_PAD_SCRIPT="$S" RECOMP_DEBUG="fb_dump=$OUT/fb/f,fb_dump_flips=600" \
    RECOMP_HANG_WATCHDOG=30 \
    timeout -s INT 150 "$BIN" --headless --game-dir "$GAME" --save-dir "$SAVES" \
    > "$OUT/run.log" 2>&1
rc=$?
L="$OUT/run.log"
fail=()
[[ $rc -eq 124 || $rc -eq 130 ]] || fail+=("exit $rc (expected the 150 s timeout)")
grep -q '\[CRASH\] signal' "$L" && fail+=("crash: $(grep -m1 -A1 '\[CRASH\] signal' "$L" | tail -1)")
grep -q 'Failed to resolve VA' "$L" && fail+=("unresolved calls: $(grep -o 'Failed to resolve VA 0x[0-9A-F]*' "$L" | sort -u | tr '\n' ' ')")
grep -q '^\[STUB\] unresolved' "$L" && fail+=("stubs reached: $(grep -o '^\[STUB\] unresolved 0x[0-9A-F]*' "$L" | sort -u | tr '\n' ' ')")
grep -q 'Panic' "$L" && fail+=("game panic: $(grep -m1 -A0 'Panic' "$L")")
grep -q 'overlays.res' "$L" || fail+=("the race never loaded (no overlays.res)")
# The watchdog's line at the end says whether flips stopped in the race.
last_hang=$(grep -n '^\[HANG\]' "$L" | tail -1 | cut -d: -f1)
race=$(grep -n 'overlays.res' "$L" | head -1 | cut -d: -f1)
if [[ -n "$last_hang" && -n "$race" && "$last_hang" -gt "$race" ]] \
        && ! sed -n "${last_hang}p" "$L" | grep -q 'resumed'; then
    fail+=("no flips in the race: $(sed -n "${last_hang}p" "$L")")
fi
# Full width: the race's right half must change between some pair of the
# last four dumps (the race once drew a 320-wide viewport and left the right
# half frozen in every frame; DESIGN.md, bring-up log 12). One still pair is
# fine, and so is little movement: a wrecked car ends the event on a
# results screen where only its fire moves, about 1200 pixels (job
# 20261210-195753-421). Needs ImageMagick's compare; skipped without.
if command -v compare >/dev/null; then
    mapfile -t last4 < <(ls "$OUT/fb"/*.bmp 2>/dev/null | tail -4)
    if ((${#last4[@]} >= 2)); then
        best=0
        for ((k = 1; k < ${#last4[@]}; k++)); do
            m=$(compare -metric AE -crop 320x448+320+16 "${last4[k-1]}" "${last4[k]}" null: 2>&1 | cut -d' ' -f1)
            m=${m%%.*}
            [[ "$m" =~ ^[0-9]+$ ]] && (( m > best )) && best=$m
        done
        (( best < 100 )) \
            && fail+=("the race's right half did not change across the last ${#last4[@]} dumps (most $best pixels)")
    else
        fail+=("fewer than two frame dumps")
    fi
fi
# The driver's distance (m) at its last report.
dist=$(grep -o '^\[EOD\] t=[0-9.]* .* dist=[0-9]*' "$L" | tail -1 | sed 's/.*dist=//')
if [[ -z "$dist" ]]; then
    fail+=("no driver reports (the race HUD never ran)")
elif (( dist < 300 )); then
    fail+=("the driver covered only $dist m (300 m wanted)")
fi
flips=$(grep -c '\[GPU\] flip [0-9]*: frame dump' "$L")
{
    echo "eod check $(date -Is) $BIN"
    echo "race loaded at log line ${race:-none}; frame dumps $flips; driven ${dist:-0} m"
    if ((${#fail[@]})); then printf 'FAIL: %s\n' "${fail[@]}"; else echo PASS; fi
} | tee "$OUT/summary.txt"
((${#fail[@]} == 0))
