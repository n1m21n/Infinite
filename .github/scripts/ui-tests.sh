#!/usr/bin/env bash
# Panels, controls and keys through real input events, on a test-hooks build under Xvfb.
#   ./.github/scripts/ui-tests.sh <path-to-infinite> [TESTNAME ...]
# Each test runs with its own empty HOME, so no run sees another's (or the user's) saved layout. A test passes only
# when it prints its OK line; a crash, a hang or a FAIL all fail the job.
set -uo pipefail

BIN="${1:?usage: ui-tests.sh <path-to-infinite> [TEST ...]}"
shift
[ -x "$BIN" ] || { echo "FAIL: '$BIN' is not an executable file"; exit 1; }
BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"
unset XDG_CONFIG_HOME XDG_DATA_HOME   # each test's HOME must be the only place settings live
export INFINITE_NO_UPDATE_CHECK=1 INFINITE_NOSPLASH=1 INFINITE_REDUCEMOTION=1
LOGS="${LOGDIR:-ui-test-logs}"
mkdir -p "$LOGS"

# env var : the line that means it passed
# The full right-click menu walk (MENUALIVETEST) takes over 20 minutes on software GL, so it stays with
# tools/design/menu_walk.py, which walks only the menus a change touched.
TESTS=(
  "PANELCONTROLTEST:PANELCONTROLTEST OK"
  "PAGEMENUTEST:PAGEMENUTEST OK"
)

status=0
for t in "${TESTS[@]}"; do
  name="${t%%:*}"; ok="${t#*:}"
  if [ "$#" -gt 0 ] && ! printf '%s\n' "$@" | grep -qx "$name"; then continue; fi
  echo "== INFINITE_$name"
  home="$(mktemp -d)"
  env "INFINITE_$name=1" HOME="$home" INFINITE_EXITAFTER=20000 \
    timeout 1200 xvfb-run -a -s "-screen 0 1920x1080x24" "$BIN" > "$LOGS/$name.log" 2>&1
  rc=$?
  if grep -q "^$ok" "$LOGS/$name.log"; then
    echo "   pass"
  else
    echo "   FAIL (exit $rc)"
    grep -E "FAIL|$name" "$LOGS/$name.log" | head -40
    tail -5 "$LOGS/$name.log"
    status=1
  fi
  rm -rf "$home"
done

# Panels after a restart: two launches sharing one HOME, without INFINITE_EXITAFTER so the real workspace file is used.
if [ "$#" -eq 0 ] || printf '%s\n' "$@" | grep -qx PANELRESTARTTEST; then
  home="$(mktemp -d)"
  for mode in write read; do
    echo "== INFINITE_PANELRESTARTTEST=$mode"
    log="$LOGS/PANELRESTARTTEST-$mode.log"
    INFINITE_PANELRESTARTTEST=$mode HOME="$home" timeout 300 xvfb-run -a -s "-screen 0 1920x1080x24" "$BIN" > "$log" 2>&1
    rc=$?
    if grep -q "^PANELRESTARTTEST $mode OK" "$log"; then
      echo "   pass"
    else
      echo "   FAIL (exit $rc)"
      grep PANELRESTARTTEST "$log"
      tail -5 "$log"
      status=1
    fi
  done
  rm -rf "$home"
fi
exit $status
