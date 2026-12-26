#!/usr/bin/env bash
# Test Drive: Eve of Destruction - the career check (DESIGN.md, "The three basics").
#
# Headless, about 13 minutes: starts a career, goes to the first event, takes the race to the track, lets the game's own AI
# drive its races, saves at home and quits; then a second start loads the save and opens the career.
#
# PASS: the event paid out (the career's numbers changed), both runs got to the end of their plan in time, and the loaded
# career has exactly the numbers that were saved. A stall anywhere runs out of time and fails.
#
# Usage: tools/career_check.sh [BIN]            (default bin/eod)
#        tools/career_check.sh --judge DIR      (judge a finished run's career.txt and career-load.txt)
set -uo pipefail
EOD="$(cd "$(dirname "$0")/.." && pwd)"
if [[ "${1:-}" == --judge ]]; then
    OUT="$2"
else
    BIN="${1:-$EOD/bin/eod}"; OUT="$EOD/work/career-check"
    rm -rf "$OUT"; mkdir -p "$OUT"
    export SHOT_MS="${SHOT_MS:-5000}"
    "$EOD/tools/play.py" "$BIN" "$OUT/career" 1000 "$OUT/saves" main.lyt=-,down:200,-,a \
        roam=start,-,-,down:120,-,a teleport.lyt=down:120,-,a tumain.lyt@2=down:120,-,a tumain.lyt@3=quit > "$OUT/career.txt" 2>&1
    "$EOD/tools/play.py" "$BIN" "$OUT/career-load" 90 "$OUT/saves" main.lyt@1=-,down:200,-,down:200,-,a \
        main.lyt@2=-,up:200,-,a roam@1=quit > "$OUT/career-load.txt" 2>&1
    command -v mogrify >/dev/null && for d in career career-load; do
        mogrify -format jpg -quality 80 -resize 50% "$OUT/$d"/*.bmp 2>/dev/null && rm -f "$OUT/$d"/*.bmp
    done
fi
nums() { grep -o '\[EOD\] career .*' "$1" 2>/dev/null; }
first=$(nums "$OUT/career.txt" | head -1); last=$(nums "$OUT/career.txt" | tail -1); loaded=$(nums "$OUT/career-load.txt" | head -1)
fail=()
[[ -n "$first" ]] || fail+=("no career started")
[[ -n "$first" && "$first" != "$last" ]] || fail+=("no event paid out: the career's numbers never changed")
[[ -n "$loaded" && "$loaded" == "$last" ]] || fail+=("the loaded career is not the saved one")
for r in career career-load; do
    grep -q 'the plan ended' "$OUT/$r.txt" || fail+=("$r stalled or stopped: $(grep -E 'time is up|exited|CRASH|Panic' "$OUT/$r.txt" | head -1)")
    grep -qE '\[CRASH\] signal|Failed to resolve VA|^\[STUB\] unresolved' "$OUT/$r/run.log" && fail+=("$r: crash or unresolved call in run.log")
done
{
    echo "eod career $(date -Is)"; echo "new:    $first"; echo "saved:  $last"; echo "loaded: $loaded"
    if ((${#fail[@]})); then printf 'FAIL: %s\n' "${fail[@]}"; else echo PASS; fi
} | tee "$OUT/summary.txt"
((${#fail[@]} == 0))
