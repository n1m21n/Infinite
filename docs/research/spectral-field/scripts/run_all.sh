#!/usr/bin/env bash
set -euo pipefail

# Phase 0 baseline runner for Spectral Field.
# Runs INFINITE_SPECTRALFIELDTEST=1 and writes immutable data/spectral-bench.{log,csv} + data/provenance.json.
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
STUDY_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
ROOT="$(cd "$STUDY_DIR/../../.." && pwd)"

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
