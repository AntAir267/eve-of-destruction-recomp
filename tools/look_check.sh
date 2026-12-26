#!/usr/bin/env bash
# Look check for toolkit release moves (.t7-needs "release-check"): drives the
# menus headless and compares four pictures with the stored fingerprints.
# Exit 0 = same look, 3 = drift (the release changed how the game looks),
# 1 = the run itself failed.
#
# A fingerprint is a 16x12 grayscale thumbnail (192 numbers per picture), kept
# in tools/look-ref.txt: it can't rebuild the picture, so it is safe in git.
# The pictures are the menu route's 3rd, 5th, 13th and 21st second: the same
# four were pixel-identical across releases e67522f2 and 808a512d, where other
# seconds differ with the menu animation. The run is 30 s: at 24 a busy PC ended before picture 21
# (2026-12-23, a false failure in the antbox-20261222 move).
#
# Usage: tools/look_check.sh [BIN]            (default bin-smoke/eod)
#        tools/look_check.sh --update [BIN]   rewrite look-ref.txt from this run
#   EOD_LOOK_LIMIT   mean absolute difference (0-255) that counts as drift; default 6
set -uo pipefail
EOD="$(cd "$(dirname "$0")/.." && pwd)"
cd "$EOD"
UPDATE=0; [[ "${1:-}" == "--update" ]] && { UPDATE=1; shift; }
BIN="${1:-$EOD/bin-smoke/eod}"
REF="$EOD/tools/look-ref.txt"
LIMIT="${EOD_LOOK_LIMIT:-6}"
FRAMES=(3 5 13 21)
[[ -x "$BIN" ]] || { echo "no binary at $BIN"; exit 1; }
command -v convert >/dev/null || { echo "needs ImageMagick's convert"; exit 1; }

tools/shots.sh look 30 \
  '3000:start:200,6000:start:200,9000:a:200,12000:a:200,15000:a:200,18000:a:200' "$BIN" >/dev/null
fp() {   # one picture -> 192 gray values on one line
    convert "$1" -resize '16x12!' -colorspace Gray -depth 8 txt:- 2>/dev/null \
        | awk -F'[(,)]' 'NR>1{printf "%d ", $3}'; echo
}
now=$(mktemp); trap 'rm -f "$now"' EXIT
for n in "${FRAMES[@]}"; do
    f=$(printf 'work/shots/look/s%04d.png' "$n")
    [[ -f "$f" ]] || { echo "missing picture $f"; exit 1; }
    echo "$n $(fp "$f")" >> "$now"
done
if ((UPDATE)); then cp "$now" "$REF"; echo "wrote $REF"; exit 0; fi
[[ -f "$REF" ]] || { echo "no $REF (run with --update on a known-good build)"; exit 1; }
worst=0
while read -r n vals; do
    ref=$(awk -v n="$n" '$1==n{$1="";print}' "$REF")
    d=$(awk -v a="$vals" -v b="$ref" 'BEGIN{na=split(a,x," ");split(b,y," ");s=0
        for(i=1;i<=na;i++){v=x[i]-y[i];s+=(v<0?-v:v)}; printf "%.2f", s/na}')
    echo "look: picture $n differs by $d (limit $LIMIT)"
    awk -v d="$d" -v w="$worst" 'BEGIN{exit !(d>w)}' && worst=$d
done < "$now"
if awk -v w="$worst" -v l="$LIMIT" 'BEGIN{exit !(w>l)}'; then echo "DRIFT"; exit 3; fi
echo PASS
