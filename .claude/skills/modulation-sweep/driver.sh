#!/usr/bin/env bash
# Modulation sweep: sources, destinations, the binding model, and the matrix.
# Usage: driver.sh [--skip-build]
SWEEP_NAME="modulation-sweep"
SWEEP_ARGS=("$@")

ASSERT=(
  "MODMATRIXTEST:30"    # bind/unbind/enable/disable through the matrix, and what the destination holds
  "MODMATRIXGEOM:30"    # the matrix's own row fill must be scroll-invariant
  "MODBOUNDSTEST:30"    # a binding's lo/hi range, clamping and integer snapping at the destination
  "MPCMODTEST:30"       # MPC: a per-pad binding keeps driving its own pad when the selection moves, and survives save/load
  "LOOPERTRIGTEST:30"   # a Macro Trigger on a Looper button presses on every trigger (momentary gate), a checkbox still toggles
  "MACROTEST:30"        # macro controls as modulation sources, across save/load
  "PERFMATRIXTEST:1"    # performance matrix patch round trip (headless, exit-code gated)
  "MSEGTEST:1"          # MSEG: shape maths, save string, run with and without a trig cable (headless)
  "VOICEMODTEST:1"      # per-voice modulation: kernel = node shape, per-note restarts, route shaping, Analog/Wavetable render (headless)
  "VOICEMODFRAMETEST:30" # an LFO cable into Analog cutoff becomes a voice plan only while "per voice" is on
  "ROUNDTRIPTEST:35"    # every node type's params, incl. modulators, survive save/load
)
# No verdict line - these print a value trace to read, not an assertion.
OBSERVE=(
  "MODTEST:46"          # LFO -> Shape size: beats, lfo value and the destination each frame
)

sweep_static() {
  local root; root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
  python3 "$root/scripts/audit_node_params.py" --out "$root/docs/nodes/node_param_audit.md"
}
SWEEP_EXTRA=sweep_static

source "$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)/scripts/sweep_runner.sh"
