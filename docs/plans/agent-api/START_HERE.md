# Agent API: start here

2026-12-23. This work moves to its own session. Goal, in the owner's words: "target 100% apps action as API for agents".
Python stays as a script client. It holds no logic of its own; the commands are C++ in the app.

## Where it stands

| | |
|---|---|
| Actions with a command | **998 of 1,274 (78%)** |
| Commands | 182, contract version 1.0 |
| Wrong-argument check | 364 calls, 0 crashes or hangs (2 rounds; the default is 6) |
| Old script still runs | 13 of 13 calls |
| No-screen server | works on Mac; Linux and Windows compile not tried |
| Python client | README example runs on the real app |

"Has a command" means the counter found a rule that names an existing command. It does not prove that command does the
whole job: about 300 of the 2D View's rows go through `view2d.act`, which presses the panel's own menu row.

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
python3 scripts/ibuild.py build --mode bench
A=build-bench/Infinite.app/Contents/MacOS/Infinite
$A --cli api --all > /tmp/commands.json          # then copy over docs/api/commands.json
python3 tools/api/coverage.py --write
python3 tools/api/contract.py --write
python3 tools/api/fuzz.py --old && python3 tools/api/fuzz.py
```

A new `.cpp` goes into `CMakeLists.txt`. On the owner's Mac (8 GB) run one heavy job at a time. Always use `--cli`;
without it the app opens a window and waits. `scene.look` shows the 3D View's scene; for a Render 3D node use `picture.get`.

## What to write next, in order

| Group | How |
|---|---|
| Duplicates to map in `covers.txt`, after checking the command does it | scaleSnap, drumRows: `timeline` track. syncToTempo, sampleBpm: `timeline` clip. Session rename: `session` sceneset. Drum rows: `node` drum. Fullscreen, transparent, second screen: `node` window. Syphon, OSC, camera: `add` |
| Curve editor (21) | Hook in `CurveEditorPanel.cpp` (its functions are private to the file) and `src/core/CurveEdit.h`: snap, quantise, shapes, copy, draw, smooth, transform |
| Sample studio (most of drums) | Hook in `SampleStudioPanel.cpp`: slice, join, select, normalise, record, audition, write slices. Set `replaceConfirmed` before an automatic slice; use `WriteEdit`, not `Export` (it opens Finder) |
| Timeline (50) | Fields of `ArrangeSettings`, clips, lanes, groups through `ArrangeEdit`; time signature, key and scale on `Transport` |
| 2D View (58) | New `Under(...)` groups in `Walk()`: Path, Document, Brush Preset, Tools |
| Piano roll, performance, window, files | Import MIDI, MIDI learn, history (`HistoryPanel.cpp` already has public functions), notes, share, templates |
| Analysis (5) | Spectrum, tempo, key, comparing two sounds. No such code exists; onsets are in `SlicerDsp::Detect`. Stems: an honest "not available" until there is a method |

Not user actions, to drop with a reason: `renderAudioSource`, `renderVideoSource` (deprecated), "Listening…" labels, `kFreeModes`.

## Everything missing

Label, then the id `covers.txt` matches.

```
## nodes
Add Comment                                  key.AddComment
Mute                                         key.Mute
None                                         menu.CanvasLink.None
Video                                        menu.StagePopupsA.Video
Audio                                        menu.StagePopupsA.Audio
Turn Group Off                               menu.StagePopupsA.Turn Group Off
Turn Group On                                menu.StagePopupsA.Turn Group On
Edit Note                                    menu.StagePopupsA.Edit Note
Change Colour...                             menu.StagePopupsA.Change Colour...
Delete Note                                  menu.StagePopupsA.Delete Note
Fullscreen                                   menu.StagePopupsA.Fullscreen
Transparent window                           menu.StagePopupsA.Transparent window
Reference in chat                            menu.StagePopupsA.Reference in chat
View in Modulation Matrix                    menu.StagePopupsA.View in Modulation Matrix
Cancel Recording                             menu.StagePopupsA.Cancel Recording
Record Again                                 menu.StagePopupsA.Record Again
Start Recording                              menu.StagePopupsA.Start Recording
Remove from favourites                       menu.StageSidePanels.Remove from favourites
Add to favourites                            menu.StageSidePanels.Add to favourites
layoutHint                                   saved.Node.layoutHint
Swap a node for another type                 typed.Swap a node for another type
Insert a node on a wire                      typed.Insert a node on a wire
## modulation
dstIndex                                     saved.Palette.dstIndex
dstColor                                     saved.Palette.dstColor
srcIndex                                     saved.Palette.srcIndex
srcSwatch                                    saved.Palette.srcSwatch
curve                                        saved.Expr.curve
## field
Add, rename and delete Field Patcher pages   typed.Add, rename and delete Field Patcher pages
## view2d
Trace                                        menu.View2DBars.Trace
Define Pattern                               menu.View2DBars.Define Pattern
Capture Size                                 menu.View2DBars.Capture Size
Include Tool Settings                        menu.View2DBars.Include Tool Settings
Include Colour                               menu.View2DBars.Include Colour
Save Brush Preset                            menu.View2DBars.Save Brush Preset
Update Preset                                menu.View2DBars.Update Preset
Rename Preset                                menu.View2DBars.Rename Preset
Delete Preset                                menu.View2DBars.Delete Preset
Subdivide Points                             menu.View2DBars.Subdivide Points
Simplify                                     menu.View2DBars.Simplify
Simplify More                                menu.View2DBars.Simplify More
Wave                                         menu.View2DBars.Wave
Roughen                                      menu.View2DBars.Roughen
Twist                                        menu.View2DBars.Twist
Bulge                                        menu.View2DBars.Bulge
Pinch                                        menu.View2DBars.Pinch
All Settings                                 menu.View2DEffects.All Settings
Duplicate                                    menu.View2DEffects.Duplicate
Release Clipping Mask                        menu.View2DEffects.Release Clipping Mask
Create Clipping Mask                         menu.View2DEffects.Create Clipping Mask
Duplicate Adjustment                         menu.View2DEffects.Duplicate Adjustment
Merge Down                                   menu.View2DEffects.Merge Down
New Document                                 menu.View2DEffects.New Document
Duplicate Document                           menu.View2DEffects.Duplicate Document
Open PSD or ORA...                           menu.View2DEffects.Open PSD or ORA...
New from Clipboard                           menu.View2DEffects.New from Clipboard
Place Embedded...                            menu.View2DEffects.Place Embedded...
Export PSD...                                menu.View2DEffects.Export PSD...
Export ORA...                                menu.View2DEffects.Export ORA...
Delete Document                              menu.View2DEffects.Delete Document
kMove                                        tool.Tool.kMove
kCrop                                        tool.Tool.kCrop
kPick                                        tool.Tool.kPick
kNode                                        tool.Tool.kNode
kMedian                                      tool.Tool.kMedian
kUndoBrush                                   tool.Tool.kUndoBrush
kColourReplace                               tool.Tool.kColourReplace
kBgErase                                     tool.Tool.kBgErase
kFloodErase                                  tool.Tool.kFloodErase
kSelBrush                                    tool.Tool.kSelBrush
kRedEye                                      tool.Tool.kRedEye
kBlemish                                     tool.Tool.kBlemish
kPatch                                       tool.Tool.kPatch
kInpaint                                     tool.Tool.kInpaint
kMeshWarp                                    tool.Tool.kMeshWarp
kPerspective                                 tool.Tool.kPerspective
kStylePick                                   tool.Tool.kStylePick
kMeasure                                     tool.Tool.kMeasure
kCAMove                                      tool.Tool.kCAMove
kPatternStamp                                tool.Tool.kPatternStamp
kFreeAny                                     tool.FreeMode.kFreeAny
kFreeScale                                   tool.FreeMode.kFreeScale
kFreeRotate                                  tool.FreeMode.kFreeRotate
kFreeSkew                                    tool.FreeMode.kFreeSkew
kFreeDistort                                 tool.FreeMode.kFreeDistort
kFreePerspective                             tool.FreeMode.kFreePerspective
kFreeModes                                   tool.FreeMode.kFreeModes
## mesh
Paint a mask on the surface                  typed.Paint a mask on the surface
## materials
Put a material on chosen faces               typed.Put a material on chosen faces
Paint on the surface                         typed.Paint on the surface
Preview a material on a ball                 typed.Preview a material on a ball
Look up a real material by name              typed.Look up a real material by name
## animation
Blend two movements                          typed.Blend two movements
## simulation
Bake to disk                                 typed.Bake to disk
## pianoroll
Select                                       menu.PianoRollPanel.Select
Blade                                        menu.PianoRollPanel.Blade
Hand                                         menu.PianoRollPanel.Hand
Zoom In                                      menu.PianoRollPanel.Zoom In
Zoom Out                                     menu.PianoRollPanel.Zoom Out
Fit Page                                     menu.PianoRollPanel.Fit Page
Bar                                          menu.PianoRollPanel.Bar
Triplet                                      menu.PianoRollPanel.Triplet
All MIDI inputs                              menu.PianoRollPanel.All MIDI inputs
Duplicate                                    menu.PianoRollPanel.Duplicate
Settings                                     menu.PianoRollPanel.Settings
Select                                       tool.Tool.Select
Blade                                        tool.Tool.Blade
Import MIDI                                  typed.Import MIDI
Draw a controller lane                       typed.Draw a controller lane
## session
Rename                                       menu.ArrangeSessionGrid.Rename
## drums
Zoom to Selection                            key.SsZoomSelection
Previous Slice                               key.SsPrevSlice
Next Slice                                   key.SsNextSlice
Audition                                     key.SsAudition
Record                                       key.SsRecord
All lanes                                    menu.DrumPanel.All lanes
Double pattern                               menu.DrumPanel.Double pattern
Randomise                                    menu.DrumPanel.Randomise
Clear                                        menu.DrumPanel.Clear
Open grooves folder                          menu.DrumPanel.Open grooves folder
Copy                                         menu.SampleStudioPanel.Copy
Paste at Playhead                            menu.SampleStudioPanel.Paste at Playhead
Play slice                                   menu.SampleStudioPanel.Play slice
Zoom to selection                            menu.SampleStudioPanel.Zoom to selection
Zoom out                                     menu.SampleStudioPanel.Zoom out
Settings                                     menu.SampleStudioPanel.Settings
Select                                       menu.SampleStudioPanel.Select
Hand                                         menu.SampleStudioPanel.Hand
Zoom In                                      menu.SampleStudioPanel.Zoom In
Zoom Out                                     menu.SampleStudioPanel.Zoom Out
Fit                                          menu.SampleStudioPanel.Fit
WAV, 16-bit                                  menu.SampleStudioPanel.WAV, 16-bit
FLAC                                         menu.SampleStudioPanel.FLAC
MP3                                          menu.SampleStudioPanel.MP3
Each slice to a folder...                    menu.SampleStudioPanel.Each slice to a folder...
Slice at transients                          typed.Slice at transients
## instruments
Save a preset                                typed.Save a preset
Play a note now                              typed.Play a note now
## analysis
Spectrum of a sound                          typed.Spectrum of a sound
Find beats and tempo                         typed.Find beats and tempo
Find the key and notes                       typed.Find the key and notes
Compare two sounds                           typed.Compare two sounds
Split a song into stems                      typed.Split a song into stems
## curves
Snap                                         key.CeSnap
Quantise                                     key.CeQuantise
Next Preset / Side Panel                     key.CeNext
Interpolation 1                              key.CeInterp1
Interpolation 2                              key.CeInterp2
Interpolation 3                              key.CeInterp3
Interpolation 4                              key.CeInterp4
Interpolation 5                              key.CeInterp5
Quantise to Grid                             menu.CurveEditorPanel.Quantise to Grid
Copy                                         menu.CurveEditorPanel.Copy
Paste                                        menu.CurveEditorPanel.Paste
Delete                                       menu.CurveEditorPanel.Delete
Curve                                        menu.CurveEditorPanel.Curve
Save This Shape                              menu.CurveEditorPanel.Save This Shape
Pen                                          tool.Tool.Pen
Line                                         tool.Tool.Line
Bend                                         tool.Tool.Bend
Stamp                                        tool.Tool.Stamp
Transform                                    tool.Tool.Transform
Smooth                                       tool.Tool.Smooth
Pick a ready shape                           typed.Pick a ready shape
## performance
Listening X... (Move MIDI CC)                menu.PerfPanel.Listening X... (Move MIDI CC)
Listening Y... (Move MIDI CC)                menu.PerfPanel.Listening Y... (Move MIDI CC)
Listening...                                 menu.PerfPanel.Listening...
MIDI learn                                   menu.PerfPanel.MIDI learn
Re-learn MIDI                                menu.PerfPanel.Re-learn MIDI
Bottom                                       menu.PerfPanel.Bottom
Right                                        menu.PerfPanel.Right
Left                                         menu.PerfPanel.Left
Top                                          menu.PerfPanel.Top
Close Performance                            menu.PerfPanel.Close Performance
boolName                                     saved.Perf.boolName
midiDevice                                   saved.Perf.midiDevice
midiChannel                                  saved.Perf.midiChannel
midiController                               saved.Perf.midiController
midiIsNote                                   saved.Perf.midiIsNote
midiDeviceY                                  saved.Perf.midiDeviceY
midiChannelY                                 saved.Perf.midiChannelY
midiControllerY                              saved.Perf.midiControllerY
midiIsNoteY                                  saved.Perf.midiIsNoteY
cellSize                                     saved.PerfLayout.cellSize
## render
Render a still with the ray engine           typed.Render a still with the ray engine
## live
slot                                         saved.HostParam.slot
dstIndex                                     saved.HostParam.dstIndex
dstParam                                     saved.HostParam.dstParam
Send the picture to a second screen          typed.Send the picture to a second screen
Send and receive OSC                         typed.Send and receive OSC
Open the camera                              typed.Open the camera
Stream out                                   typed.Stream out
## files
Host automation (slots full)                 menu.HostSlots.Host automation (slots full)
Host automation                              menu.HostSlots.Host automation
Remove from favourites                       menu.LibraryPanels.Remove from favourites
Add to favourites                            menu.LibraryPanels.Add to favourites
System default                               menu.SettingsWindow.System default
Device default                               menu.SettingsWindow.Device default
Preview a sample                             typed.Preview a sample
Use a template                               typed.Use a template
Share a patch as a link or bundle            typed.Share a patch as a link or bundle
## timeline
Start / Stop Audio                           key.AudioEngine
Select Tool                                  key.ToolSelect
Blade Tool                                   key.ToolBlade
Hand Tool                                    key.ToolHand
Trim Tool                                    key.TlToolTrim
Range Tool                                   key.TlToolRange
Zoom Tool                                    key.TlToolZoom
Pencil Tool                                  key.TlToolPencil
Assign Node...                               menu.ArrangePanel.Assign Node...
Select                                       menu.ArrangePanel.Select
Range Selection                              menu.ArrangePanel.Range Selection
Pencil (Draw Clip)                           menu.ArrangePanel.Pencil (Draw Clip)
Hand                                         menu.ArrangePanel.Hand
Zoom                                         menu.ArrangePanel.Zoom
Select                                       tool.ArrangeTool.Select
Range                                        tool.ArrangeTool.Range
timeSigNum                                   saved.Transport.timeSigNum
timeSigDen                                   saved.Transport.timeSigDen
key                                          saved.Transport.key
scale                                        saved.Transport.scale
syncToTempo                                  saved.Clip.syncToTempo
sampleBpm                                    saved.Clip.sampleBpm
origBpm                                      saved.Clip.origBpm
sourceDurationSeconds                        saved.Clip.sourceDurationSeconds
sourceOffsetSeconds                          saved.Clip.sourceOffsetSeconds
bypassedModParams                            saved.Clip.bypassedModParams
contentOffset                                saved.Clip.contentOffset
takes                                        saved.Clip.takes
rowHeight                                    saved.Stream.rowHeight
scaleSnap                                    saved.Stream.scaleSnap
drumRows                                     saved.Stream.drumRows
pageOrder                                    saved.Stream.pageOrder
color                                        saved.TrackGroup.color
collapsed                                    saved.TrackGroup.collapsed
timeDisplay                                  saved.ArrangeSettings.timeDisplay
zoom                                         saved.ArrangeSettings.zoom
scroll                                       saved.ArrangeSettings.scroll
renderWidth                                  saved.ArrangeSettings.renderWidth
renderHeight                                 saved.ArrangeSettings.renderHeight
renderFps                                    saved.ArrangeSettings.renderFps
renderSampleRate                             saved.ArrangeSettings.renderSampleRate
renderFormat                                 saved.ArrangeSettings.renderFormat
renderRangeKind                              saved.ArrangeSettings.renderRangeKind
renderRangeStart                             saved.ArrangeSettings.renderRangeStart
renderRangeEnd                               saved.ArrangeSettings.renderRangeEnd
renderAudioSource                            saved.ArrangeSettings.renderAudioSource
renderVideoSource                            saved.ArrangeSettings.renderVideoSource
renderFolder                                 saved.ArrangeSettings.renderFolder
importSyncToTempo                            saved.ArrangeSettings.importSyncToTempo
Automate a control over time                 typed.Automate a control over time
## window
Zoom In                                      key.ZoomIn
Zoom Out                                     key.ZoomOut
Copy                                         key.CopyText
Template library...                          menu.StageMenuBar.Template library...
Save with media...                           menu.StageMenuBar.Save with media...
Share Patch...                               menu.StageMenuBar.Share Patch...
History                                      menu.StageMenuBar.History
Add Note                                     menu.StageMenuBar.Add Note
Edit Mode                                    menu.StageMenuBar.Edit Mode
Help / module reference                      menu.StageMenuBar.Help / module reference
About Infinite                               menu.StageMenuBar.About Infinite
History Source                               menu.HistoryPanel.History Source
New Document                                 menu.HistoryPanel.New Document
Delete                                       menu.HistoryPanel.Delete
Automatically Create First Snapshot          menu.HistoryPanel.Automatically Create First Snapshot
Automatically Create New Snapshot When Saving menu.HistoryPanel.Automatically Create New Snapshot When Saving
Allow Non-Linear History                     menu.HistoryPanel.Allow Non-Linear History
Show New Snapshot Dialog by Default          menu.HistoryPanel.Show New Snapshot Dialog by Default
Make Layer Visibility Changes Undoable       menu.HistoryPanel.Make Layer Visibility Changes Undoable
Purge Histories                              menu.HistoryPanel.Purge Histories
Fullscreen                                   menu.TerminalPanel.Fullscreen
open                                         saved.Viewport.open
width                                        saved.Viewport.width
height                                       saved.Viewport.height
nodes                                        saved.Viewport.nodes
Take a picture of the window                 typed.Take a picture of the window
```
