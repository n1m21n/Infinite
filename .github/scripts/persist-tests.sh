#!/usr/bin/env bash
# Every module saves, loads and undoes cleanly. Needs a display (Xvfb on a server).
# Usage: persist-tests.sh <Infinite binary>. Run from the repo root.
set -u
BIN="$1"
export HOME="$(mktemp -d)" INFINITE_EXITAFTER=1000000 INFINITE_NO_UPDATE_CHECK=1 LIBGL_ALWAYS_SOFTWARE=1
failed=0
# 60 minutes each: PERSISTTEST takes 25 to 36 minutes on most hosted Linux machines and over 40 on the slowest ones.

check() { # NAME VALUE
    local log
    log="$(mktemp)"
    env "INFINITE_$1=$2" timeout 3600 xvfb-run -a -s "-screen 0 1920x1080x24" "$BIN" >"$log" 2>&1
    local code=$?
    if [ "$code" -eq 0 ] && grep -qx "$1 OK" "$log"; then
        echo "OK   $1"
    else
        echo "FAIL $1 (exit $code)"
        grep -E "^(PERSIST|PATCHFILE|EDITOPS)" "$log" | grep -vE "^(PERSIST spawn|PATCHFILE open)" | head -80
        tail -5 "$log"
        failed=1
    fi
}

check EDITOPSTEST 1                                                      # every graph edit, then undo and redo
check PERSISTTEST 1                                                      # every node type through save, load and undo
check PATCHFILETEST assets:website/assets:website/samples:tests:bench    # every patch in the repo, old formats included
exit $failed
