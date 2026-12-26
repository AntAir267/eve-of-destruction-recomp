#!/usr/bin/env bash
# A scripted headless run with a picture every second, for finding a way
# through the menus (DESIGN.md, "Checks").
#
# Usage: tools/shots.sh NAME SECONDS PAD_SCRIPT [BIN]
#   NAME        results in work/shots/NAME (run.log, s*.png)
#   PAD_SCRIPT  RECOMP_PAD_SCRIPT, e.g. 3000:start:200,6000:a:200,8000:down:150
#   EOD_SAVES   the save folder to use (kept between runs; default
#               work/shots/NAME/saves, made fresh)
# The intro films are skipped (EOD_SKIP_INTRO), so the title is up by ~1 s.
# Other EOD_* and RECOMP_* variables pass through.
set -uo pipefail
EOD="$(cd "$(dirname "$0")/.." && pwd)"
NAME="${1:?name}"; SECS="${2:?seconds}"; SCRIPT="${3:?pad script}"
BIN="${4:-$EOD/bin/eod}"
GAME="${EOD_GAME_DIR:-$HOME/.local/share/eod-native/game}"
OUT="$EOD/work/shots/$NAME"
rm -rf "$OUT"; mkdir -p "$OUT"
SAVES="${EOD_SAVES:-$OUT/saves}"; mkdir -p "$SAVES"

EOD_SKIP_INTRO="${EOD_SKIP_INTRO:-1}" EOD_FILM_SHOTS="$OUT/s,1000" \
RECOMP_PAD_SCRIPT="$SCRIPT" RECOMP_HANG_WATCHDOG=30 \
    timeout -s INT "$SECS" "$BIN" --headless --game-dir "$GAME" --save-dir "$SAVES" \
    > "$OUT/run.log" 2>&1
if command -v mogrify >/dev/null; then
    # EOD_SHOTS_FULL=1 keeps the full-size picture (to measure proportions); default is half size.
    if [[ "${EOD_SHOTS_FULL:-0}" == 1 ]]; then
        mogrify -format png "$OUT"/*.bmp 2>/dev/null && rm -f "$OUT"/*.bmp
    else
        mogrify -format png -resize 50% "$OUT"/*.bmp 2>/dev/null && rm -f "$OUT"/*.bmp
    fi
fi
echo "shots: $(ls "$OUT" | grep -c '^s') in $OUT"
