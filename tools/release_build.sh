#!/usr/bin/env bash
# One build for a toolkit release move (.t7-needs "release-build"): regenerate against the
# AntBox tree under test and build into bin-smoke/. tools/release-move runs it once per game
# on a home PC and hands bin-smoke/ to every check as RELEASE_BUILD_DIR (tools/smoke.sh and
# the release-check lines use it instead of building). tools/smoke.sh runs it too when
# RELEASE_BUILD_DIR is not set.
#
# The tree is third_party/antbox when present (where a cross-check puts the candidate), else
# XBOXRECOMP_DIR, else build.sh's own choice (ANTBOX_PIN). Regenerating every time: generated
# code only builds against the toolkit that generated it, and a release may change the lifter.
# Python: the project's .venv, made from the farm wheelhouse when missing.
set -euo pipefail
EOD="$(cd "$(dirname "$0")/.." && pwd)"
cd "$EOD"
if [[ -d third_party/antbox ]]; then
    export XBOXRECOMP_DIR="$EOD/third_party/antbox"
fi
if [[ ! -x .venv/bin/python3 ]] || ! .venv/bin/python3 -c 'import capstone' 2>/dev/null; then
    rm -rf .venv
    python3 -m venv .venv
    .venv/bin/pip install -q --no-index --find-links "$HOME/.local/share/arr-wheels" capstone==5.0.9
fi
mkdir -p work
./regen.sh --disasm > work/smoke-regen.log 2>&1 || { tail -20 work/smoke-regen.log; exit 1; }
EOD_BUILD_DIR="$EOD/build/linux-smoke" EOD_BIN_DIR="$EOD/bin-smoke" \
    EOD_SYSROOT="${EOD_SYSROOT:-/usr}" JOBS="${T7_JOBS:-6}" \
    ./build.sh > work/smoke-build.log 2>&1 || { tail -20 work/smoke-build.log; exit 1; }
