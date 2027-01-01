#!/usr/bin/env bash
# Fetch EBU SQAM (EBU Tech 3253) tracks 25-40 (plucked, percussion, keyboard)
# for Spectral Field Phase 1 H1/H3 external held-out evaluation.
# Kept outside git in ~/Infinite/datasets/spectral-field-stems/.
set -euo pipefail

OUT="${SPECTRAL_STEMS_DIR:-$HOME/Infinite/datasets/spectral-field-stems}"
mkdir -p "$OUT/flac" "$OUT/wav48"

BASE="https://raw.githubusercontent.com/pardeyke/amaf/main/SQAM_FLAC_00s9l4"

declare -a NAMES=(
  "25:harp"
  "26:claves"
  "27:castanets"
  "28:side_drum"
  "29:bass_drum"
  "30:kettle_drums"
  "31:cymbal"
  "32:triangles"
  "33:gong"
  "34:tubular_bells"
  "35:glockenspiel"
  "36:xylophone"
  "37:vibraphone"
  "38:marimba"
  "39:grand_piano"
  "40:harpsichord"
)

for entry in "${NAMES[@]}"; do
  num="${entry%%:*}"
  slug="${entry##*:}"
  flac="$OUT/flac/${num}_${slug}.flac"
  wav="$OUT/wav48/${num}_${slug}.wav"
  if [[ ! -f "$flac" ]]; then
    curl -fsSL "$BASE/${num}.flac" -o "$flac"
  fi
  if [[ ! -f "$wav" ]]; then
    # First 10 s, 48 kHz mono float32 WAV
    ffmpeg -y -hide_banner -loglevel error -i "$flac" -t 10 -ac 1 -ar 48000 -c:a pcm_f32le "$wav"
  fi
  echo "OK ${num}_${slug}"
done

(cd "$OUT/flac" && shasum -a 256 *.flac > "$OUT/flac_sha256.txt")
echo "Fetched 16 EBU SQAM stems -> $OUT/wav48"
