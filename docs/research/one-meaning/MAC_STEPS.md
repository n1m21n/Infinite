# Repeating the pixel measurement on a Mac's graphics card

Uses the released Infinite 2.5.0. Nothing is built. It runs the held-out lines of plain numbers (1,666 from shipped kernels, 2,106 from other people) as a control value, a sound, a point and a pixel, so the pixels come from the Mac's own graphics card.

**What it covers and what it does not.** On a Mac, a Field Pixel kernel runs through OpenGL on the graphics card. Infinite's Metal back end for Field is only reachable from an internal test, so it is **not** measured here. The "graphics points" place of the paper is not in 2.5.0.

## Steps

1. Download `Infinite.dmg` from the [2.5.0 release](https://github.com/n1m21n/infinite/releases/tag/v2.5.0), drag Infinite into Applications, open it once, then quit it.
2. Close other heavy apps. Open **Terminal**.
3. Get the study files (about 90 MB). If macOS asks to install the command line tools, say yes and run the line again.

   ```bash
   git clone --depth 1 --filter=blob:none --sparse -b claude/amazing-hamilton-kxkruw https://github.com/n1m21n/infinite ~/one-meaning
   cd ~/one-meaning && git sparse-checkout set docs/research/one-meaning docs/research/proof-of-done/scripts
   ```

4. Get the one Python library it needs, in a folder of its own.

   ```bash
   python3 -m venv .venv && .venv/bin/pip install numpy
   ```

5. Measure. It took about 3 minutes on a 4-core Linux machine. Keep the Mac awake until it finishes.

   ```bash
   cd docs/research/one-meaning/scripts
   export INFINITE_BIN=/Applications/Infinite.app/Contents/MacOS/Infinite
   caffeinate -i ../../../../.venv/bin/python measure.py held_out mac --kind written
   caffeinate -i ../../../../.venv/bin/python measure.py held_out mac --file others.json
   ```

6. Score.

   ```bash
   ../../../../.venv/bin/python score.py held_out mac
   ../../../../.venv/bin/python score.py others_held_out mac
   system_profiler SPDisplaysDataType | grep -E "Chipset|Metal" > ../data/mac_card.txt
   ```

7. Send back these files from `~/one-meaning/docs/research/one-meaning/data`: `held_out_mac_scores.json`, `held_out_mac_lines.jsonl`, `others_held_out_mac_scores.json`, `others_held_out_mac_lines.jsonl`, `mac_card.txt`.

## How to read the result

In each scores file, `agrees` → `value` is the share of lines that gave the same number in all four places. The same commands on 2.5.0 built for Linux, with a software driver instead of a graphics card, are recorded in `data/held_out_release250_scores.json` and `data/others_held_out_release250_scores.json`. A lower share on the Mac means the graphics card decides some line differently; the lines are listed in the `_lines.jsonl` files with `"agrees": false`. Report it as it comes out, whatever it says.
