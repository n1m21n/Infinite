# Undo keeps everything: handoff

Branch `claude/undo-keeps-everything-kwtqzu`, cut from main at fbf686f1. Work in progress. **Never linked, never run.**
Paused on 27 Dec 2026 so the work can go on in a separate session. main has since moved by two commits (blog posts only,
no shared files).

## What was asked

Undo, in the app and in the plugin inside a DAW, must bring back all work: recordings, every node, 2D View, 3D View,
piano roll, timeline, session, performance mode, every panel. One fundamental change, not a patch per node. It must not
slow the computer or lower quality, and nothing may be lost silently. The case that started it: a plugin deleted by
mistake in Ableton, brought back with undo, came back without its Note Capturer recording.

Limits given: own branch, no merge to main without the owner's yes, no release or website deploy, no em dashes, no AI
credit in commits. The owner allowed installing the build libraries on the cloud machine.

## Two causes

1. Several recordings were never part of the patch, so a DAW that restores the plugin had nothing to restore.
2. Every Undo or Redo in the app rebuilt every node (`ApplyPatchData` calls `NewPatch`), so undoing anything at all wiped
   every running take, simulation, loop and painting in the whole patch. It also cleared `gPatchPath`, so the next Save
   after an undo became Save As.

## Places that lose state

"Measured" was run on the old build (main at fbf686f1 plus `KeepTests.cpp`). "Read" is from the code only.

| Place | Lost before | Evidence | Now in the branch (written, not run) |
|---|---|---|---|
| All 416 node types | Undo of something else restarts every one | Measured: 0 of 416 kept | Same node object kept (LiveNodes.cpp) |
| Note Capturer | Take gone on any undo, delete and undo, save and open; silent cap at 512 events | Measured: 0 of 11 notes | `take` param, cap 16384 with a "take full" status |
| Draw | Painting gone in the same three cases | Measured: 0 light of 7103 | `canvas` param through TileStore, `replay` flag |
| Sampler, Slicer, Granular, PaulStretch, Molder | Recording stopped by any undo; kept at 16 bit and clipped | Measured: error 0.40 on a 1.4 peak tone | 32 bit float WAV, recording goes on |
| Grain Molder | Recording never saved | Measured | Writes a float WAV and keeps its path |
| Looper | Overdub rewrote the file an older undo step names; playback stopped by any undo | Read | New file per layer once the path was read |
| Macro XY, Resynthesize | Path saved, playback on or off not | Read | `playPath` flag, text loads in place |
| CV Recorder, Brain take | Saved, restarted by any undo | Read | Text loads in place |
| Simulations, Feedback, Trails, Time Machine | Picture restarts on any undo | Measured on Reaction Diffusion | Kept on undo; after delete and undo the removed node itself comes back (last 12, 5 minutes) |
| 2D View | Snapshots of a deleted document | Read | Session waits for the undo |
| 3D View, mini viewports | Camera of each node's viewport | Read | Viewport kept with its node |
| Performance mode | Page on screen jumps to page 1 | Read | Page kept |
| Gesture loops | Restart from the beginning | Read | Phase kept when unchanged |
| The document | Loses its file after one undo | Measured: 54 of 54 patches | Path kept |
| Piano roll, timeline, session clips, mixer, Field pages, scenes | Nothing found missing | Read; text identical after undo in 54 patches | Unchanged; no test of their own yet |
| DAW project | Not told that the patch changed | Read | `kMsgEdited` to `setDirty(true)` |

Not covered by design so far: Infinite's own undo history after the plugin is deleted and undone; simulation pictures and
Time Machine frames after save and open or a DAW restore (they start over); a model that was still learning. Audio
recordings stay as files in the Recordings folder and the project names them, so moving a project to another computer
needs those files. A gesture or audio recording in progress when a DAW deletes the plugin is not saved.

## Numbers before (old build, Linux, software GL)

| What | Before |
|---|---|
| 200 undo steps, 151 nodes with a recorded drawing | 3.62 ms each, slowest 4.86; memory +41.4 MB |
| Undo, same patch | 6.66 ms each, slowest 10.54 |
| Write the state (what the DAW asks for) | 4.86 ms first, 4.23 ms again; 0.20 MB of text |
| Undo in 54 template patches | 1.19 to 1.34 ms each, slowest 7.3 |
| `types` | 416 node types, 0 kept; 2 failures, both the Select node's old `op` values, now skipped by the test |
| `takes` | 21 checks, 21 failed |

The old build does not save the painting, so its state size has no painting in it. There are no "after" numbers.

## What is written

- `src/app/graph/LiveNodes.cpp`, `PatchLoad.cpp` (`ApplyHistoryStep`): undo and redo set aside nodes with the same uid,
  index and type; number changes load in place; a changed text respawns the node unless `INode::LoadsTextInPlace()`.
- `src/core/SharedPatch.h`: undo steps share unchanged settings and long texts.
- `src/core/TakeText.h`, `NoteNodes`, `DrawNode`, `MacroNodes`, `ResynthNode`, `ModulatorNodes`, `BrainSourceNode`: takes as
  params. Undo steps added for the record and clear buttons in `src/app/bodies`.
- `src/audio/FloatWav.cpp`: 32 bit float recordings. `LooperNode`, `GrainMolderNode` as in the table.
- `Disconnect.cpp`: a deleted Palette no longer leaves Set Vertex Color pointing at it.
- `main.cpp`: `gNodesGone`, because the closed-editor fast path compared only the first and last node, which now survive
  an undo that replaces a middle one (stale pointers otherwise).
- `HostAudio`, `Shell.cpp`: `kMsgEdited` (13).
- Help text for Note Capturer and Draw, a line under Settings > Infinite as VST3/AU, all in five languages:
  "Undo inside Infinite steps back through what you did here. Undo in the DAW brings the whole plugin back as it was,
  recordings included."
- `src/app/selftest/KeepTests.cpp`: `INFINITE_KEEPTEST=types|docs|takes|cost|all`.

## What is checked

- The full build stopped at 372 of 672 files when the machine was paused, with no errors up to there. It never linked.
- Never compiled: GrainMolder, Granular, Modulator, Molder, PaulStretch, Sampler and Slicer nodes, `Shell.cpp`, and
  `KeepTests.cpp` on this branch (the same file did compile and run on the old build).
- Compiled once, then edited: `AppState`, `main`, `LiveNodes`, `PatchLoad`, `PatchIO`, `GraphHosts`, `Disconnect`, `HostAudio`,
  `StageFramePump`, `StageFrameTestsA`, `HelpWindows`, the four `bodies` files.
- `tools/i18n/extract.py report`: 0 missing, 0 format mismatches. No new zh or ja characters.
- No behaviour of the new code has been tested. Nothing has been tried in Ableton or any DAW.

## Remaining steps

1. Build. Linux: `tools/linux/deps-apt.sh`, submodule `external/vst3sdk` (pluginterfaces, public.sdk, base, cmake), then
   `cmake -G Ninja -DCMAKE_BUILD_TYPE=Release` with clang and ccache. ONNX Runtime's NuGet host was blocked in the cloud:
   the 1.20.1 GitHub release laid out as the package works through `-DFETCHCONTENT_SOURCE_DIR_ONNXRUNTIME_LINUX=<dir>`.
   A cold build took about 1 h 40 min on 4 cores.
2. Run `INFINITE_KEEPTEST=types`, `takes`, `cost` and `docs` (`INFINITE_KEEPTEST_DIR=website/assets/templates`,
   `INFINITE_KEEPTEST_PART=k/n` to split) with `INFINITE_EXITAFTER=9000` under `xvfb-run -a`, `LP_NUM_THREADS=1`. Fix, and
   fill the "after" column.
3. Run the existing tests against the old build's results: UNDOTEST, UNDOPERFTEST, GESTUREUNDOTEST, MODDROPDOWNUNDOTEST,
   FIELDGRAPHUNDOTEST, ROUNDTRIPTEST, PATCHTEST, ARRANGETEST, the looper and note fixtures, then
   `.claude/skills/run-infinite-hygiene/driver.sh`.
4. Add tests of their own for piano roll, timeline, session, performance mode, mixer, 2D View and 3D View, and for Macro XY,
   Resynthesize, CV Recorder, Brain and Looper.
5. Plugin round trip. `plugin_shell_check` is macOS only, so Linux needs a small host built on the SDK's hosting module:
   record in a live engine, getState, terminate, new instance, setState, compare take and canvas and listen. Also: state
   size, getState time with a large painting, `setDirty` arriving, and a state saved by the old version still loading.
6. Decide from step 5 whether the state needs the cheaper path (send painting tiles once, cache their compression). The engine
   writes the whole patch text every 2 s while it changes, tiles included.
7. Say when a recording could not be written to disk; today that is silent.
8. Regenerate `src/core/chat/NodeVocab.gen.h` (`scripts/node_vocab.py`), `docs/api` and `AgentDocs.h` for the new params (`take`,
   `canvas`, `replay`, `playPath`) and the new help text; update the manual (`tools/manual/ui_chapter.py`).
9. Correct old comments that say recordings do not survive: `SamplerNode.h`, `AudioNodes.h`, `FeedbackNodes.h`,
   `GestureRecorder.h`, `AppShared.h` above `UndoEntry`.
10. Check on macOS and Windows (the AU wrapper too), then ask the owner to check in Ableton and for the yes to merge.

Ableton check for the owner, once a build exists: record a few notes in Note Capturer, delete the plugin, press undo, press
Play in Note Capturer. The same notes should play.
