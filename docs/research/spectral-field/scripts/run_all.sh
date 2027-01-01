#!/usr/bin/env bash
set -euo pipefail

# Reproducible runner for Spectral Field (Phase 0 app selftest + Phase 1 H1/H2/H3 benchmark).
# Usage:
#   ./scripts/run_all.sh           # Phase 0 baseline (INFINITE_SPECTRALFIELDTEST=1)
#   ./scripts/run_all.sh --phase1  # Phase 1 full H1/H2/H3 + EBU SQAM held-out stems
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
STUDY_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
ROOT="$(cd "$STUDY_DIR/../../.." && pwd)"

if [[ "${1:-}" == "--phase1" ]]; then
  STEMS="${SPECTRAL_STEMS_DIR:-$HOME/Infinite/datasets/spectral-field-stems}"
  if [[ ! -d "$STEMS/wav48" ]]; then
    "$SCRIPT_DIR/fetch_stems.sh"
  fi
  BENCH="/tmp/spectral_phase1_bench"
  clang++ -O3 -std=c++20 -Wno-deprecated-declarations -I"$ROOT/src" -I"$ROOT/src/core" \
    "$SCRIPT_DIR/spectral_phase1_bench.cpp" \
    "$ROOT/src/audio/dsp/SpectralFieldEngine.cpp" \
    "$ROOT/src/core/field/FieldLex.cpp" \
    "$ROOT/src/core/field/FieldParse.cpp" \
    "$ROOT/src/core/field/BackendRegister.cpp" \
    "$ROOT/src/core/field/FieldNoise.cpp" \
    "$ROOT/src/core/field/FieldRandom.cpp" \
    "$ROOT/src/core/field/FieldSwizzle.cpp" \
    -o "$BENCH"
  "$BENCH" "$STEMS/wav48" "$STUDY_DIR/data" "$STEMS/out"
  python3 "$SCRIPT_DIR/score_phase1.py"
  exit 0
fi

BIN="${INFINITE_BIN:-}"
if [[ -z "$BIN" ]]; then
  for c in \
    "$ROOT/build-dev/Infinite.app/Contents/MacOS/Infinite" \
    "$ROOT/build/Infinite.app/Contents/MacOS/Infinite" \
    "$ROOT/build/Infinite" \
    "$HOME/Desktop/Infinite.app/Contents/MacOS/Infinite"; do
    if [[ -x "$c" ]]; then BIN="$c"; break; fi
  done
fi

if [[ ! -x "$BIN" ]]; then
  echo "Infinite binary not found. Build Infinite or set INFINITE_BIN=/path/to/Infinite." >&2
  exit 1
fi

mkdir -p "$STUDY_DIR/data"
LOG="$STUDY_DIR/data/spectral-bench.log"
INFINITE_SPECTRALFIELDTEST=1 "$BIN" | tee "$LOG"
python3 "$SCRIPT_DIR/parse_bench.py" "$LOG" "$BIN"
