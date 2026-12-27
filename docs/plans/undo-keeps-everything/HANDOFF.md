# Undo keeps everything: handoff

Branch `claude/magical-gates-v3sndq` (it replaces `claude/undo-keeps-everything-kwtqzu`, whose last commit has the wrong
author: never merge that one). Built and tested on Linux. Waiting for the Mac and Windows checks, the owner's test in
Ableton, and the owner's yes to merge.

## Where it stands (27 Dec 2026)

| Check | Result (Linux, software graphics) |
|---|---|
| Undo of something else, delete then undo, save then open, every node type | 416 types, 0 failures |
| Recordings (`INFINITE_KEEPTEST=takes`) | 40 checks, 0 failed |
| Panels (`=panels`: timeline, piano roll, session, performance, mixer, 2D View, 3D View, Field pages) | 61 checks, 0 failed |
| Saved templates (`=docs`, 422 patches, 2926 nodes) | 2110 checks, 0 failed; 0.48 ms per undo, slowest 2.9 |
| Delete then undo in a stand-in plugin host (`keep_host_check`, `tests/plugin/patches/K1-take.inf`) | all pass |
| Full self-test suite (`run-infinite-hygiene`) | 165 pass; the rest compared with plain main |
| 200 undo steps, 151 nodes with a drawing | 2.70 ms each (was 3.62), memory +0.5 MB (was +41.4) |
| Undo | 3.99 ms (was 6.66) |
| Writing the state with a large painting | first 314 ms, then 11 ms (the old build did not save the painting) |
| Plugin state with a 2048 px painting | 254 KB, the host gets it in 20 to 33 ms |

Found by the tests and fixed: undo of a 2D View layer move did nothing (the move was not written to the node before
the step was saved), and a stroke painted just before a save could be left out.

Not checked: the host's "project has unsaved work" flag (the stand-in host does not connect the controller), Ableton, any
DAW on Mac or Windows.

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

| Place | Lost before | Evidence | Now in the branch |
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
| Piano roll, timeline, session clips, mixer, Field pages, scenes | Nothing found missing | Read; text identical after undo in 54 patches | Unchanged; tested by `=panels` |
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

The old build does not save the painting, so its state size has no painting in it. The "after" numbers are in the table at the top.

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

## Remaining

1. Mac and Windows CI for this branch.
2. The owner: in Ableton, record a few notes in Note Capturer, delete the plugin, press undo, press Play. Also check that
   Live asks to save after an edit inside Infinite.
3. The owner's yes, then merge to main.
4. If saving a very large painting ever stutters: send painting tiles once and cache them.
