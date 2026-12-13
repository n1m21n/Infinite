#!/usr/bin/env bash
# Infinite's own Linux file browser (Infinite --file-picker, src/app/FilePickerProcess.cpp), driven with xdotool
# under a virtual display: it opens, Escape cancels, Save adds the extension, Choose answers the folder. Then the
# whole app's Save As and Open, which run their picker beside the app instead of stopping it.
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

# The whole app with its own picker (INFINITE_FILE_DIALOG=infinite, the one picker xdotool can drive without a
# desktop): while Save As and Open are up, the app keeps drawing (its main thread uses CPU; Open used to
# held it until the picker closed), Save As writes the file and Cancel on Open leaves the patch alone.
ticks() { awk '{print $14+$15}' "/proc/$1/task/$1/stat" 2>/dev/null || echo 0; }
alive() { local a b; a=$(ticks "$1"); sleep 2; b=$(ticks "$1"); [ $((b - a)) -gt 0 ]; }
wait_title() { local t=0; until xdotool search --onlyvisible --name "$1" >/dev/null 2>&1 || [ $t -ge 120 ]; do sleep 0.5; t=$((t + 1)); done; xdotool search --onlyvisible --name "$1" | head -1; }
# open_picker <keys> <title>: press the keys in the app until its picker shows (a fresh app may still be starting).
open_picker() {
   local w tries=0
   while [ $tries -lt 6 ]; do
      xdotool windowfocus --sync "$MAIN" 2>/dev/null; xdotool key "$1"
      for _ in $(seq 1 10); do
         w="$(xdotool search --onlyvisible --name "$2" 2>/dev/null | head -1)"
         [ -n "$w" ] && { echo "$w"; return; }
         sleep 0.5
      done
      tries=$((tries + 1))
   done
}
app_check() {
   [ "$1" = 0 ] && echo "PASS $2" || { echo "FAIL $2"; tail -20 "$WORK/app.txt"; FAIL=1; }
}
INFINITE_FILE_DIALOG=infinite "$BIN" >"$WORK/app.txt" 2>&1 &
APP=$!
MAIN="$(wait_title 'Infinite [0-9]')"
if [ -z "$MAIN" ]; then
   echo "FAIL app: its window never appeared"; tail -20 "$WORK/app.txt"; FAIL=1
else
   sleep 3
   PICK="$(open_picker ctrl+shift+s '^Save Patch$')"
   [ -n "$PICK" ] && alive $APP; app_check $? "app keeps drawing while Save As is open"
   [ -n "$PICK" ] && xdotool windowfocus --sync "$PICK" 2>/dev/null
   xdotool key ctrl+a; xdotool type --delay 40 "saved"; xdotool key Return
   t=0; until [ -n "$(find "$HOME" -name saved.inf 2>/dev/null)" ] || [ $t -ge 20 ]; do sleep 0.5; t=$((t + 1)); done
   [ -n "$(find "$HOME" -name saved.inf 2>/dev/null)" ]; app_check $? "Save As writes the patch"
   sleep 1
   PICK="$(open_picker ctrl+o '^Open Patch$')"
   [ -n "$PICK" ] && alive $APP; app_check $? "app keeps drawing while Open is open"
   [ -n "$PICK" ] && xdotool windowfocus --sync "$PICK" 2>/dev/null; xdotool key Escape
   sleep 2
   ! xdotool search --onlyvisible --name '^Open Patch$' >/dev/null 2>&1 && xdotool search --onlyvisible --name '^saved\.inf .*Infinite [0-9]' >/dev/null 2>&1
   app_check $? "Cancel on Open keeps the patch"
fi
kill $APP 2>/dev/null; wait $APP 2>/dev/null

[ $FAIL = 0 ] && echo "file picker smoke: all passed"
exit $FAIL
