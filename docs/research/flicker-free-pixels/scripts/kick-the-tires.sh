#!/usr/bin/env bash
set -euo pipefail

# Quick verification (< 1 min) for Flicker-Free Pixels Phase 0 oracle.
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
STUDY_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
TMP_CSV="$(mktemp /tmp/ffp_kick_XXXXXX.csv)"
trap 'rm -f "$TMP_CSV"' EXIT

python3 "$SCRIPT_DIR/extract_presets.py"
python3 "$SCRIPT_DIR/gen_kernels.py"
python3 "$SCRIPT_DIR/oracle.py" \
  --corpus "$STUDY_DIR/corpus/P.json" \
  --ids "P-02,P-19" \
  --fps "60,24" \
  --frames "1.0" \
  --width 320 \
  --height 180 \
  --out "$TMP_CSV"

echo "kick-the-tires: OK (0 failed)"
