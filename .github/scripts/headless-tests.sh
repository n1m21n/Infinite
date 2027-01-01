#!/usr/bin/env bash
#
# The subset of src/main.cpp's INFINITE_* self-tests that returns before
# glfwInit() and therefore needs no GPU, no audio device and no window server.
# Used by .github/workflows/build.yml on both platforms.
#
# Two verdict styles live in main.cpp and this script has to respect both
# (see run-infinite-hygiene/SKILL.md, "verdict lines aren't exit codes"):
#
#   INFINITE_DSPTEST         - returns RunDspTest()'s real exit code.
#   INFINITE_AUDIOPDCTEST    - deliberately always returns 0; the printf
#                              verdict line is the only signal.
#
# INFINITE_AUDIOPARAMSWEEPTEST is run but NOT gated: it has a large documented
# baseline of [FAIL] lines for params whose effect the sweep's bare rig cannot
# observe (no sample loaded, note fields outside the outbox signature, ...).
# Gating on it would mean encoding that baseline here and updating it on every
# node change. We only assert it does not crash, which still catches a
# platform layer that dies during node registration.

set -uo pipefail

# Headless/CI: never let UpdateCheck::Start() make a network call.
export INFINITE_NO_UPDATE_CHECK=1

UNAME_S="$(uname -s 2>/dev/null || echo unknown)"

BIN="${1:?usage: headless-tests.sh <path-to-infinite-binary>}"

if [ ! -x "$BIN" ]; then
   echo "FAIL: '$BIN' is not an executable file"
   exit 1
fi

status=0

# --- exit-code gated -------------------------------------------------------

echo "== INFINITE_DSPTEST"
if INFINITE_DSPTEST=1 "$BIN"; then
   echo "   pass"
else
   echo "   FAIL (exit $?)"
   status=1
fi

# Same shape as DSPTEST: returns RunPerfPanelSelfTest()'s exit code. Headless,
# so this is one of the few pieces of the performance matrix that CI can
# actually exercise on Windows.
echo "== INFINITE_PERFMATRIXTEST"
if INFINITE_PERFMATRIXTEST=1 "$BIN"; then
   echo "   pass"
else
   echo "   FAIL (exit $?)"
   status=1
fi

# Live-input ring (Audio In): latency stays one block + one capture cycle, stays flat under
# clock drift, and a recorder never skips audio. Exit-code gated; true on Windows/Linux.
echo "== INFINITE_AUDIOINRINGTEST"
if INFINITE_AUDIOINRINGTEST=1 "$BIN"; then
   echo "   pass"
else
   echo "   FAIL (exit $?)"
   status=1
fi

# --- verdict-line gated ----------------------------------------------------
# Each of these always exits 0, so grep the printf line instead.

# Every verdict check runs under a watchdog. INFINITE_RECEXPORTTEST hung on the
# Windows runner for the whole 10-minute step (6 runs, Oct 31 - Nov 15), and the
# step timeout then killed every check after it. Now a wedged check fails by
# itself and the rest still run. Output goes to a file rather than a $(...)
# capture so the last lines a hung test printed survive the kill.
VERDICT_TIMEOUT_S=300

# run_bounded SECONDS LOGFILE CMD...: runs CMD with stdout and stderr in LOGFILE,
# kills it after SECONDS, and returns its exit status (137 when killed).
run_bounded() {
   local secs="$1" log="$2"
   shift 2
   "$@" >"$log" 2>&1 &
   local pid=$!
   (sleep "$secs"; kill -9 "$pid" 2>/dev/null) >/dev/null 2>&1 &
   local watchdog=$!
   local rc=0
   wait "$pid" || rc=$?
   kill "$watchdog" 2>/dev/null
   wait "$watchdog" 2>/dev/null
   return "$rc"
}

check_verdict() {
   local var="$1" expect="$2" log rc=0
   echo "== $var"
   log="$(mktemp 2>/dev/null || echo "/tmp/verdict-$var-$$.log")"
   (export "$var=1"; run_bounded "$VERDICT_TIMEOUT_S" "$log" "$BIN") || rc=$?
   if [ "$rc" -ne 0 ]; then
      echo "   FAIL (crashed, timed out after ${VERDICT_TIMEOUT_S}s, or exit $rc)"
      tail -20 "$log"
      status=1
   elif grep -q "$expect" "$log"; then
      echo "   pass"
   else
      echo "   FAIL (no '$expect' in output)"
      tail -20 "$log"
      status=1
   fi
   rm -f "$log"
}

check_verdict INFINITE_AUDIOPDCTEST "AUDIOPDCTEST OK"

# Syphon/Spout nodes are hidden from the Add menu on Linux (no equivalent
# exists) but stay registered so existing patches keep loading. Hiding a node
# type from the spawn path is exactly the change that can break reading it back
# from a file, and nothing else covers that: writes a two-node Syphon patch,
# reads it back and asserts both nodes survive ApplyPatchData. Headless -
# returns before glfwInit().
check_verdict INFINITE_SYPHONPATCHTEST "SYPHONPATCHTEST OK"
# W1: settings, patch save/load and recents in a non-ASCII folder.
check_verdict INFINITE_UNICODEPATHTEST "UNICODEPATHTEST OK"
# E1: quantized restart on Note Sequencer, Arpeggiator and MIDI File.
check_verdict INFINITE_RESTARTTEST "RESTARTTEST ALL OK"
check_verdict INFINITE_CHORDPROGTEST "CHORDPROGTEST ALL OK"
# The modelled instruments: tuning, silence, runaway, loudness by sample rate, note timing.
check_verdict INFINITE_STRINGTEST "STRINGTEST OK"
check_verdict INFINITE_PHYSMODELTEST "PHYSMODELTEST OK"
# Shape Resonator: mode solver, tracking a moving shape against the full solve, morph clicks, tuning.
check_verdict INFINITE_SHAPERESONATORTEST "SHAPERESONATORTEST OK"

# Exported-movie A/V sync: pure arithmetic over the same pacing both
# recorders' PTS depend on, so it runs headless here as well as on macOS -
# and the recorders it guards are two separate implementations
# (AVAssetWriter / Media Foundation) with the same frame-counter video clock.
check_verdict INFINITE_RECSYNCTEST "REC SYNC OK"

# The end-to-end half of the same property: writes a real movie through the
# platform recorder with simultaneous tone/flash markers, reopens it with the
# app's own decoders and measures how far apart the two tracks landed. This is
# the only machine evidence anywhere that Media Foundation's muxing keeps
# audio and video together - the macOS AVFoundation path is a separate
# implementation of the same contract.
#
# ...except GitHub's macOS runners don't reliably have hardware VideoToolbox
# encode access (confirmed via "IOServiceMatchingfailed for:
# AppleM2ScalerCSCDriver" in the runner's own log), so
# AVAssetWriterInput.isReadyForMoreMediaData can get permanently stuck
# not-ready and the test fails every run there - a runner limitation, not a
# regression, and not something a retry fixes. src/main.cpp's
# RunRecExportTest bails after a bounded 45s wait instead of hanging (it used
# to wedge this job for 3+ hours - see runs 33284955189, 33292843911,
# 33294497903), but the encoder still never catches up, so skip the gate on
# macOS specifically. The Windows runner's Media Foundation path has real
# hardware encode access and keeps gating on it; a real Mac (see
# run-infinite-hygiene) does too.
if [ "$UNAME_S" = "Darwin" ]; then
   echo "== INFINITE_RECEXPORTTEST"
   echo "   SKIP (GitHub's macOS runners lack hardware video encode access - see this script's comment)"
else
   check_verdict INFINITE_RECEXPORTTEST "REC EXPORT OK"
fi

# RemoveBgNode's background-removal backend (Vision on macOS, ONNX Runtime +
# DirectML on Windows). SKIP is an accepted, non-failing verdict here (see
# RunRemoveBgTest in src/main.cpp) - it just means Platform::SubjectMask
# itself reported no implementation/support on this OS version, not a defect.
# Only a crash or an explicit FAIL verdict fails this job. On the Windows
# runner this is the only automated check that the bundled u2netp model
# actually loads and runs end-to-end (GitHub's Windows runners have no GPU,
# so this also exercises the CPU-EP fallback path, not DirectML).
echo "== INFINITE_REMOVEBGTEST"
if ! out="$(INFINITE_REMOVEBGTEST=1 "$BIN" 2>&1)"; then
   echo "   FAIL (crashed, exit $?)"
   printf '%s\n' "$out" | tail -20
   status=1
elif printf '%s\n' "$out" | grep -qE "REMOVEBGTEST (OK|SKIP)"; then
   printf '%s\n' "$out" | grep "REMOVEBGTEST"
   echo "   pass"
else
   echo "   FAIL (no OK/SKIP verdict)"
   printf '%s\n' "$out" | tail -20
   status=1
fi

# --- sequencing and timing (Linux) -------------------------------------------
# Note timing across sample rates, block sizes, tempo, loop and seek; .mid round
# trip; Piano Roll note model and playback. Mixer routing is part of DSPTEST.
# The Arrange checks open a window, so they need xvfb-run and self-close.
if [ "$UNAME_S" = "Linux" ]; then
   check_verdict INFINITE_SEQTIMINGTEST "SEQTIMINGTEST OK"
   for var in INFINITE_MIDIFILETEST INFINITE_PIANOROLLTEST; do
      echo "== $var"
      if env "$var=1" "$BIN"; then
         echo "   pass"
      else
         echo "   FAIL (exit $?)"
         status=1
      fi
   done

   echo "== pianoroll-check"
   if "$(dirname "$BIN")/pianoroll-check" > /dev/null; then
      echo "   pass"
   else
      echo "   FAIL"
      "$(dirname "$BIN")/pianoroll-check" | grep FAIL
      status=1
   fi

   if command -v xvfb-run >/dev/null 2>&1; then
      for pair in "ARRANGE:arrange test: all  OK" "ARRANGEEDIT:arrange edit test: all  OK" "ARRANGEAUDIO:arrange audio test: all  OK"; do
         var="INFINITE_${pair%%:*}TEST"
         echo "== $var"
         out="$(env "$var=1" INFINITE_EXITAFTER=900 timeout 300 xvfb-run -a -s "-screen 0 1600x900x24" "$BIN" 2>&1)"
         if printf '%s\n' "$out" | grep -q "${pair#*:}"; then
            echo "   pass"
         else
            echo "   FAIL (no '${pair#*:}' in output)"
            printf '%s\n' "$out" | tail -20
            status=1
         fi
      done
   else
      echo "== Arrange checks SKIP (no xvfb-run)"
   fi
fi

# --- crash-only (baseline too large to gate on) ----------------------------

echo "== INFINITE_AUDIOPARAMSWEEPTEST (crash check only)"
# Output is kept so a sanitizer report (which exits 1) is visible in the CI log.
sweep_out="$(INFINITE_AUDIOPARAMSWEEPTEST=1 "$BIN" 2>&1)"
sweep_rc=$?
if [ "$sweep_rc" -eq 0 ]; then
   echo "   pass (did not crash)"
else
   echo "   FAIL (crashed, exit $sweep_rc)"
   printf '%s\n' "$sweep_out" | grep -n -i -E "runtime error|AddressSanitizer|SUMMARY" | head -20
   printf '%s\n' "$sweep_out" | tail -40
   status=1
fi

if [ "$UNAME_S" = "Linux" ]; then
   echo "== INFINITE_CRASHTEST (crash log verification)"
   CRASH_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/Infinite/crash"
   rm -rf "$CRASH_DIR"
   if INFINITE_CRASHTEST=1 "$BIN" > /dev/null 2>&1; then
      echo "   FAIL (expected process to crash but exited 0)"
      status=1
   else
      # Process died from signal as expected; verify crash log file was generated
      if [ -d "$CRASH_DIR" ] && ls "$CRASH_DIR"/crash-*.txt >/dev/null 2>&1; then
         CRASH_FILE="$(ls -t "$CRASH_DIR"/crash-*.txt | head -1)"
         if grep -q "SIGSEGV" "$CRASH_FILE"; then
            echo "   pass (crash log written with SIGSEGV backtrace)"
         else
            echo "   FAIL (crash log missing SIGSEGV details)"
            cat "$CRASH_FILE"
            status=1
         fi
      else
         echo "   FAIL (no crash-*.txt file found in $CRASH_DIR)"
         status=1
      fi
   fi

   echo "== INFINITE_NETWORKTEST"
   if ! out="$(INFINITE_NETWORKTEST=1 "$BIN" 2>&1)"; then
      echo "   FAIL (crashed or failed, exit $?)"
      printf '%s\n' "$out" | tail -20
      status=1
   elif printf '%s\n' "$out" | grep -q "NETWORKTEST OK"; then
      echo "   pass (HTTP GET and TLS verified via libcurl)"
   else
      echo "   FAIL (no OK verdict)"
      printf '%s\n' "$out" | tail -20
      status=1
   fi
fi

# --- field-patcher-check ---------------------------------------------------
# Standalone tool built beside the app (CMakeLists.txt): every shipped Field
# preset round-trips code -> boxes -> code with an unchanged compiled program.
# Beside the binary on Windows and Linux, three levels up from the macOS
# bundle executable.
BIN_DIR="$(cd "$(dirname "$BIN")" && pwd)"
FPC=""
for cand in "$BIN_DIR/field-patcher-check" "$BIN_DIR/field-patcher-check.exe" \
            "$BIN_DIR/../../../field-patcher-check"; do
   if [ -x "$cand" ]; then FPC="$cand"; break; fi
done
echo "== field-patcher-check"
if [ -z "$FPC" ]; then
   echo "   FAIL (field-patcher-check not built next to $BIN)"
   status=1
elif out="$("$FPC" 2>&1)"; then
   printf '%s\n' "$out" | grep -E '^M[34] ' | sed 's/^/   /'
   echo "   pass"
else
   printf '%s\n' "$out" | tail -40
   echo "   FAIL"
   status=1
fi

echo
if [ "$status" -eq 0 ]; then
   echo "All headless self-tests passed."
else
   echo "Headless self-tests FAILED."
fi
exit "$status"
