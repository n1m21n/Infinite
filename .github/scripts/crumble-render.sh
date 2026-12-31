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
[[ ${2:-} != preview ]] && grep -q preview "$dir/trigger" && exit 0
if [[ ${2:-} == preview ]]; then
  # a tiny quick render of a still, so a wrong scene shows in minutes and not after an hour
  if [[ $name == *.strip ]]; then
    # the strip at thumbnail size: shows whether the sound really drives the knobs
    python3 "$dir/patches/make_sound.py" "$dir/patches/${name%.strip}.wav"
    sed -e 's/^  f width 800$/  f width 240/' -e 's/^  f height 600$/  f height 180/' -e 's/^  i ptSamples 64$/  i ptSamples 8/' "$patch" > "$dir/patches/zz_preview.inf"
    timeout 3000 xvfb-run -a $bin --render "$dir/patches/zz_preview.inf" work/prev.mp4 --duration 6 --fps 2 > work/log.txt 2>&1
    ffmpeg -loglevel error -y -i work/prev.mp4 -vf "scale=240:-1,tile=4x3:padding=4:color=0x101014" -frames:v 1 "out/$name.preview.png" || tail -c 3000 work/log.txt > "out/$name.preview.log.txt"
    exit 0
  fi
  sed -e 's/^  f width 1280$/  f width 480/' -e 's/^  f height 960$/  f height 360/' -e 's/^  i ptSamples 96$/  i ptSamples 16/' "$patch" > work/preview.inf
  timeout 3000 xvfb-run -a $bin --frame work/preview.inf 0 work/prev/ > work/log.txt 2>&1
  f=$(ls work/prev/*.png 2>/dev/null | head -1)
  if [ -n "$f" ]; then cp "$f" "out/$name.preview.png"; else tail -c 3000 work/log.txt > "out/$name.preview.log.txt"; fi
  exit 0
fi
if [[ $name == *.strip ]]; then
  base=${name%.strip}
  python3 "$dir/patches/make_sound.py" "$dir/patches/$base.wav"
  timeout 20000 xvfb-run -a $bin --render "$patch" work/movie.mp4 --duration 6 --fps 2 --timeout 19000 > work/log.txt 2>&1
  ffmpeg -loglevel error -y -i work/movie.mp4 -vf "scale=480:-1,tile=4x3:padding=6:color=0x101014" -frames:v 1 "out/$base-strip.png"
  ffmpeg -loglevel error -y -i work/movie.mp4 "out/$base-frame-%02d.png"
else
  timeout 20000 xvfb-run -a $bin --frame "$patch" 0 work/ --timeout 19000 > work/log.txt 2>&1
  f=$(ls work/*.png 2>/dev/null | head -1)
  [ -n "$f" ] && cp "$f" "out/$name.png"
fi
{ echo "exit $? seconds $(( $(date +%s) - start ))"; tail -5 work/log.txt | cut -c1-3000; } > "out/$name.log.txt"
cat "out/$name.log.txt"
