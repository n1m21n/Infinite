#!/usr/bin/env bash
set -euo pipefail

# Phase 0 baseline runner for Flicker-Free Pixels.
# Extracts Corpus P (shipped presets), generates Corpus G (seed 20261122),
# and measures Phase 0 baseline B1 across all in-scope shipped presets at 60/30/24 fps.
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
STUDY_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

python3 "$SCRIPT_DIR/extract_presets.py"
python3 "$SCRIPT_DIR/gen_kernels.py"
python3 "$SCRIPT_DIR/oracle.py" \
  --corpus "$STUDY_DIR/corpus/P.json" \
  --out "$STUDY_DIR/data/phase0-P.csv" \
  --fps "60,30,24" \
  --frames "0.5,1.5,2.5,3.5" \
  --width 640 \
  --height 360 \
  --write-provenance
