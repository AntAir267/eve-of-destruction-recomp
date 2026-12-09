#!/usr/bin/env bash
# Regenerate the recompiled C from default.xbe with AntBox, the shared Xbox
# toolkit, from the copy beside this checkout: ../antbox-pinned-<pin> (pin from
# ANTBOX_PIN) if there is one, else ../antbox checked out at ANTBOX_PIN;
# XBOXRECOMP_DIR overrides. Generated code only
# builds against the toolkit that generated it.
#
# Same pipeline as the MechAssault 2 port's. Order matters: disasm
# rewrites functions.json from scratch, so naming runs after it, recomp last.
#
#   xbe_parser    section layout -> build/xr/analysis.json
#   disasm        every code section (never --text-only: the XDK sections,
#                 BINK, XNET... need function boundaries too)
#   xdk names     the toolkit's XDK name list, by signature
#   func_id       library-function identification (CRT, XDK)
#   abi_analysis  calling convention / params / return type
#   recomp        emits the C into src/game/recomp/gen (gitignored)
#
# default.xbe is the game itself (no launcher XBE on this disc).
#
# Usage: ./regen.sh [--disasm]     (--disasm forces the disassembly again)

set -uo pipefail

EOD="$(cd "$(dirname "$0")" && pwd)"
PIN="$(cut -c1-8 "$EOD/ANTBOX_PIN")"
RECOMP="${XBOXRECOMP_DIR:-$EOD/../antbox-pinned-$PIN}"
[[ -n "${XBOXRECOMP_DIR:-}" || -d "$RECOMP" ]] || RECOMP="$EOD/../antbox"
PY="${EOD_PY:-$EOD/.venv/bin/python3}"
# The game: game/ (a link to ~/.local/share/eod-native/game), or that folder
# itself where the link isn't synced (farm workers); EOD_GAME_DIR overrides.
GAMEDIR="${EOD_GAME_DIR:-$EOD/game}"
[[ -f "$GAMEDIR/default.xbe" ]] || GAMEDIR="$HOME/.local/share/eod-native/game"
XBE="$GAMEDIR/default.xbe"
OUT="$EOD/build/xr"
GEN="$EOD/src/game/recomp/gen"

if [[ ! -f "$XBE" ]]; then
    echo "missing $XBE -- unpack your own disc image into game/"
    exit 1
fi
mkdir -p "$OUT"

# Seeds: entry points nothing in the code calls (thread start routines,
# targets reached only through function pointers). config/seed_functions.json
# holds each one found at run time (none yet).
SEEDS=()
for f in seed_functions.json; do
    [[ -f "$EOD/config/$f" ]] && SEEDS+=(--seed-functions "$EOD/config/$f")
done

if [[ "${1:-}" == "--disasm" || ! -f "$OUT/disasm/functions.json" ]]; then
    echo "==> xbe_parser"
    (cd "$RECOMP" && "$PY" -m tools.xbe_parser "$XBE" \
        --json "$OUT/analysis.json" --quiet) || exit 1

    echo "==> disasm"
    (cd "$RECOMP" && "$PY" -m tools.disasm "$XBE" \
        --analysis-json "$OUT/analysis.json" "${SEEDS[@]}" \
        -o "$OUT/disasm" -v) > "$OUT/disasm.log" 2>&1 || { tail -20 "$OUT/disasm.log"; exit 1; }
    tr '\r' '\n' < "$OUT/disasm.log" | grep -E "Total functions|Reachable|Seeded" || true

    echo "==> xdk names"
    (cd "$RECOMP" && "$PY" tools/ghidra_naming/merge_names.py --apply \
        --names-json     tools/ghidra_naming/xdk_names.json \
        --functions-json "$OUT/disasm/functions.json") | tail -1
fi

echo "==> func_id"
(cd "$RECOMP" && "$PY" -m tools.func_id "$XBE" \
    --functions "$OUT/disasm/functions.json" \
    --strings   "$OUT/disasm/strings.json" \
    --xrefs     "$OUT/disasm/xrefs.json" \
    -o "$OUT/func_id") > "$OUT/func_id.log" 2>&1 || { tail -20 "$OUT/func_id.log"; exit 1; }
tail -1 "$OUT/func_id.log"

echo "==> abi_analysis"
(cd "$RECOMP" && "$PY" -m tools.abi_analysis "$XBE" \
    --functions  "$OUT/disasm/functions.json" \
    --identified "$OUT/func_id/identified_functions.json" \
    --output-dir "$OUT/abi") > "$OUT/abi.log" 2>&1 || { tail -20 "$OUT/abi.log"; exit 1; }
tail -1 "$OUT/abi.log"

# --split 250: 1000 functions per file does not build in 15 GB.
# Guest busy-waits lowered to sleeping waits (tools.recomp --spin-waits):
# config/spin_waits.json, once this title's waits are found (as MA2).
# EOD_RECOMP_EXTRA: more recomp options, for an A/B (e.g. --no-reg-locals).
SPIN=()
[[ -f "$EOD/config/spin_waits.json" ]] && SPIN=(--spin-waits "$EOD/config/spin_waits.json")
echo "==> recomp"
(cd "$RECOMP" && "$PY" -m tools.recomp "$XBE" --all --split 250 \
    --disasm-dir  "$OUT/disasm" \
    --func-id-dir "$OUT/func_id" \
    --abi-dir     "$OUT/abi" \
    --gen-dir     "$GEN" \
    --manual-functions "$EOD/config/manual_functions.json" \
    --exclude-manual "$EOD/src/game/recomp/recomp_hooks.c" \
    "${SPIN[@]}" ${EOD_RECOMP_EXTRA:-} \
    -o "$OUT/recomp") > "$OUT/recomp.log" 2>&1 || { tail -30 "$OUT/recomp.log"; exit 1; }
grep -E "unresolved|Complete|functions|failed" "$OUT/recomp.log" | tail -12

echo "==> done"
