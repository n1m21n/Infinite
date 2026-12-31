#!/usr/bin/env bash
# Temporary (crumble-render.yml): render one patch of docs/research/crumble/patches into out/.
# A patch named *.strip.inf is a movie driven by sound: rendered with --render, then cut into a strip.
set -uo pipefail
name=$1
dir=docs/research/crumble
patch=$dir/patches/$name.inf
bin=build-linux/Infinite
mkdir -p out work
python3 tools/patch-layout.py "$patch" >/dev/null 2>&1 || true
start=$(date +%s)
if [[ $name == *.strip ]]; then
  base=${name%.strip}
  python3 "$dir/patches/make_sound.py" "$dir/patches/$base.wav"
  timeout 20000 xvfb-run -a $bin --render "$patch" work/movie.mov --duration 6 --fps 2 --codec prores4444 --timeout 19000 > work/log.txt 2>&1
  ffmpeg -loglevel error -y -i work/movie.mov -vf "scale=480:-1,tile=4x3:padding=6:color=0x101014" -frames:v 1 "out/$base-strip.png"
  ffmpeg -loglevel error -y -i work/movie.mov "out/$base-frame-%02d.png"
else
  timeout 20000 xvfb-run -a $bin --frame "$patch" 0 work/ --timeout 19000 > work/log.txt 2>&1
  f=$(ls work/*.png 2>/dev/null | head -1)
  [ -n "$f" ] && cp "$f" "out/$name.png"
fi
{ echo "exit $? seconds $(( $(date +%s) - start ))"; tail -5 work/log.txt | cut -c1-3000; } > "out/$name.log.txt"
cat "out/$name.log.txt"
