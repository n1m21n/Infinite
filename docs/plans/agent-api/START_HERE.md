# Agent API: start here

2026-12-23. This work moves to its own session. Goal, in the owner's words: "target 100% apps action as API for agents".
Python stays as a script client. It holds no logic of its own; the commands are C++ in the app.

## Where it stands

| | |
|---|---|
| Actions with a command | **1,260 of 1,270 (99%)** |
| Commands | 210, contract version 1.0, 0 broken against feature/3d-goals |
| No-screen server | Linux build compiles and runs under Xvfb (software GL) |
| Wrong-argument check | 1,254 calls, 0 crashes or hangs (default 6 rounds) |
| Old script still runs | 13 of 13 calls |

"Has a command" means the counter found a rule that names an existing command. It does not prove that command does the
whole job: many of the 2D View's rows go through `view2d.act`, which presses the panel's own menu row.

## Map

| What | Where |
|---|---|
| Declaring and dispatching commands | `src/app/graph/ApiRegistry.{h,cpp}` |
| Command families | `src/app/graph/Api*.cpp` (studio side: `ApiStudio.cpp`; field boxes and kernel files: `ApiFieldBoxes.cpp`) |
| Older many-verb commands | `src/app/graph/Rpc*.cpp` (`timeline`, `session`, `notes`, `perf`, `node`, `panel`, `settings`) |
| Agent server, six tools | `src/core/InfiniteMcp.cpp` |
| 2D View rows by name | `src/app/panels/View2DActions.cpp`, function `Walk()` |
| Python client | `tools/python_sdk/infinite/app.py`, example in its README |
| Generated lists | `docs/api/commands.json`, `contract.json`, `REFERENCE.md` |

A command is one `add(name, area, about, args, returns, example, edits, cost, run)` line. Arguments are separated by
spaces: `size:int[16,4096]=768 {what it means}`, `!` for required, `a|b|c` for a choice. Copy the pattern in `ApiStudio.cpp`.

## Counting

`python3 tools/api/coverage.py` prints the table; `--missing curves` lists one department; `--write` stores the score that
CI holds (`--check`). `actions.py` collects the actions from the source, `typed.txt` adds the ones it cannot see,
`covers.txt` says which command does each (first match wins; `=> -` drops something that is not a user action, with a reason).

## Build and test

```
python3 scripts/ibuild.py build --mode bench          # Linux: cmake -B build-linux && cmake --build build-linux
A=build-bench/Infinite.app/Contents/MacOS/Infinite
$A --cli api --all > /tmp/commands.json          # then copy over docs/api/commands.json
python3 tools/api/coverage.py --write
python3 tools/api/contract.py --write
python3 tools/api/fuzz.py --old && python3 tools/api/fuzz.py
```

A new `.cpp` goes into `CMakeLists.txt`. On the owner's Mac (8 GB) run one heavy job at a time. Always use `--cli`;
without it the app opens a window and waits. `scene.look` shows the 3D View's scene; for a Render 3D node use `picture.get`.

## What is left

These ten have no feature in the app to call, so there is nothing for a command to do yet.

| Department | Action | Why |
|---|---|---|
| mesh | Paint a mask on the surface | Sculpt has no mask brush |
| materials | Put a material on chosen faces | No per-face materials |
| animation | Blend two movements | No blending of clips or poses |
| simulation | Bake to disk | No simulation cache on disk |
| pianoroll | Draw a controller lane | No controller lanes |
| instruments | Save a preset | Instruments have factory presets only |
| analysis | Find beats and tempo | Only onsets exist (`studio` slice transients) |
| analysis | Find the key and notes | `measure.audio` gives one pitch, not a key |
| analysis | Compare two sounds | No comparison of two sounds |
| analysis | Split a song into stems | No separation method |

## Needs a Mac, a screen or hardware to check

These have commands; this Linux container could not show that the result is right.

| What | Needs |
|---|---|
| `transport` audio start, `sample.preview` sound, `note.play` sound | An audio device |
| `perf` MIDI learn and MIDI input | A MIDI device |
| `add` Camera, Syphon, NDI, OSC peers | The device or another program |
| `projector` on a second display, fullscreen | A second screen |
| `host.automate` driving a DAW slot | Infinite loaded as a plugin in a DAW |
| `render_frame` with Render 3D's ray engine | Metal or Vulkan |
| `window.picture`, panels, menus | Checked under Xvfb only, not on a real display |
