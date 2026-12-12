#!/usr/bin/env bash
# Infinite's own Linux file browser (Infinite --file-picker, src/app/FilePickerProcess.cpp), driven with xdotool
# under a virtual display: it opens, Escape cancels, Save adds the extension, Choose answers the folder.
#   xvfb-run -a -s "-screen 0 1280x720x24" scripts/file_picker_smoke.sh build-linux/Infinite
set -u
BIN="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
command -v xdotool >/dev/null || { echo "file picker smoke: xdotool missing"; exit 1; }
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/home/proj"
touch "$WORK/home/a.inf" "$WORK/home/proj/c.inf"
export HOME="$WORK/home"
FAIL=0

# run <name> <keys...> -- <picker args...>: start the picker, wait for its window, press the keys, check the answer.
run() {
   local name="$1" want_code="$2" want_out="$3"
   shift 3
   local keys=()
   while [ "$1" != "--" ]; do keys+=("$1"); shift; done
   shift
   local title="$2"
   "$BIN" --file-picker "$@" >"$WORK/out.txt" 2>"$WORK/err.txt" &
   local pid=$!
   local tries=0
   until xdotool search --onlyvisible --name "^$title\$" >/dev/null 2>&1 || [ $tries -ge 60 ]; do sleep 0.5; tries=$((tries + 1)); done
   sleep 1
   local wid
   wid="$(xdotool search --onlyvisible --name "^$title\$" | head -1)"
   [ -n "$wid" ] && xdotool windowfocus --sync "$wid" 2>/dev/null
   for k in "${keys[@]}"; do
      case "$k" in
         type:*) xdotool type --delay 40 "${k#type:}" ;;
         *) xdotool key "$k" ;;
      esac
      sleep 0.4
   done
   local code=0
   for _ in $(seq 1 40); do kill -0 $pid 2>/dev/null || break; sleep 0.25; done
   if kill -0 $pid 2>/dev/null; then
      kill $pid; code=124
   else
      wait $pid; code=$?
   fi
   local out
   out="$(cat "$WORK/out.txt")"
   if [ "$code" = "$want_code" ] && [ "$out" = "$want_out" ]; then
      echo "PASS $name"
   else
      echo "FAIL $name: exit $code (want $want_code), output '$out' (want '$want_out')"
      [ -n "$wid" ] || echo "     no window titled '$title' appeared"
      tail -20 "$WORK/err.txt"
      FAIL=1
   fi
}

run "escape cancels" 1 "" Escape -- open "Open test" "$HOME" "Infinite patch" "*.inf"
run "save adds the extension" 0 "$HOME/mine.inf" ctrl+a "type:mine" Return -- save "Save test" "$HOME/Untitled.inf" "Infinite patch" "*.inf"
run "save asks before replacing" 0 "$HOME/a.inf" ctrl+a "type:a" Return Return -- save "Replace test" "$HOME/Untitled.inf" "Infinite patch" "*.inf"
run "choose answers the folder" 0 "$HOME" Return -- folder "Folder test" "$HOME" ""

[ $FAIL = 0 ] && echo "file picker smoke: all passed"
exit $FAIL
