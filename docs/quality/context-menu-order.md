# Context-menu order

One order for every right-click menu in the app, kept by `tools/design/context_menu_order.py`
(a static scan, no app build; run by the "Design ratchet" CI job).

## Canonical order

Top to bottom, groups separated where the menu is long enough to need it:

| # | Group | Examples |
|---|---|---|
| 1 | Rename / Open | Rename, Edit Note |
| 2 | Edit | Cut, Copy, Paste, Duplicate |
| 3 | State toggles | Mute, Solo, Bypass, Enable, Hide, Lock, Active |
| 4 | Actions and submenus | Quantise, Fx, Colour, Group, Ungroup, Render, Go to node |
| 5 | Separator | |
| 6 | Delete | Delete, Delete Track, Delete Note |
| 7 | Settings, the very last row | Settings, Clip Settings (people click it for more) |

Rules the lint enforces (ranks 10 / 20-23 / 30 / 90):

- Delete comes after everything but Settings; Settings, where a menu has it, is the last row, under Delete.
- Duplicate comes before Delete and before the state toggles.
- Rename comes first.
- Items in exclusive if/else branches are not compared with each other.

## Wording and hints

| Action | Label | Hint |
|---|---|---|
| Delete | Delete (or Delete + noun: Delete Track) | `Backspace` (3D view keeps Blender's Remove with `X`) |
| Rename | Rename | `MODKEY+R` where the panel has it |
| Cut / Copy / Paste | Cut / Copy / Paste | `MODKEY+X` / `MODKEY+C` / `MODKEY+V` |
| Duplicate | Duplicate | `MODKEY+D` (3D view and Piano Roll: `Shift+D`) |
| Group / Ungroup | Group / Ungroup | `MODKEY+G` / `MODKEY+Shift+G` |

Hints use the `MODKEY` macro, never a literal "Cmd+" or "Ctrl+". Order rows inside a lambda helper (defined ahead of its call site) are not scanned. The sibling lints
(menu_lint, menu_alive_coverage, menu_grounding, keys_gate) are separate gates and stay as they are. Labels are
wrapped in `L()` and need no new translation entries when only reordered.

## Shape (owner review 2026-11-28)

Order alone let menus drift apart: the 2D canvas and layer-row menus grew to 48 rows each with different rows for
the same layer. The 3D View menu is the model. These rules are checked too:

| Rule | What it means | Checked by |
|---|---|---|
| One menu per thing | Right-clicking the same thing opens the same rows, wherever you click it (canvas or list row, session or timeline). Pairs live in `SAME` | `context_menu_order.py` (`same`) |
| 12 rows at most | One right click shows at most 12 rows (`MAX_ROWS`); families go into submenus (Merge >, Mask >, Convert >, Arrange >) | `context_menu_order.py` (`size`) |
| Grey, never hide | A row that can't be used now is drawn greyed (`enabled = false`), not left out. Variants for what was clicked (an object vs empty space) are an `if` / `else`, never a lone `if` | `context_menu_order.py` (`hidden`) |
| Show the key | A row whose action has a shortcut shows it (see Wording and hints) | `context_menu_order.py` (`key`; zero, no baseline) |
| Verbs, not values | No slider, drag or text field in a menu or submenu, also not through a helper (`NoteField`); the row opens the inspector instead | `menu_lint.py` (zero, no baseline) |
| Every menu walked | Every right-click root (also ones opened through `MenuParts::ContextClicked()` or built at run time) has a walk row, or is in `PENDING` until it gets one | `menu_alive_coverage.py` |

Zero, no baseline (since 2026-11-28): any break fails. The one exception list is `NO_KEY` in the script, rows that
keep no shortcut because the key would do harm, each with its reason. `context_menu_order.py -v` prints what differs between each `SAME` pair.

## Adding or changing a menu

1. Put items in the order above.
2. Register a new popup id in the `MENUS` table of `tools/design/context_menu_order.py`
   so the scan checks it. A popup whose id looks like a context menu but is not registered fails the lint.
3. Run `python3 tools/design/context_menu_order.py`; it must print 0 violations. A row that shows a shortcut needs
   the key handled where the thing is (selected or under the pointer), not just the hint text.

## Inventory (generated: `python3 tools/design/context_menu_order.py --table`)

| Menu | Where | Items, top to bottom |
|---|---|---|
| Node (group / note / node variants) | `src/app/frame/StagePopupsA.cpp:98` | Rename / Cut `MODKEY+X` / Copy `MODKEY+C` / Duplicate `MODKEY+D` / Turn Group Off / Ungroup / Edit Note / Cut `MODKEY+X` / Copy `MODKEY+C` / Duplicate `MODKEY+D` / Font Size > / Change Colour... / Ungroup / Cut `MODKEY+X` / Copy `MODKEY+C` / Duplicate `MODKEY+D` / (computed) `B` / Presets > / Open in Piano Roll / Hide params / Show params / Hide viewport / Show viewport / Open in viewport panel / Open in Drum panel `Shift+J` / Open in Mixer panel `Shift+L` / Show modulation matrix / Add to Timeline > / Add to Session > / Add to Timeline / Add to Session / Output window > / Open in new window / Reference in chat / Help / Ungroup |
| Side panel module (search) | `src/app/frame/StageSidePanels.cpp:566` | Remove from favourites / (computed) |
| Side panel module (category) | `src/app/frame/StageSidePanels.cpp:628` | Remove from favourites / (computed) |
| Arrange clip (timeline + session slot) | `src/app/panels/ArrangePanel.cpp:84` | Rename `MODKEY+R` / Colour Tint > / Assign Node... / Rename `MODKEY+R` / Active / Blend Mode > / Colour Tint > / Assign Node... / Output > / Split at Playhead `MODKEY+E` / Group `MODKEY+G` / Ungroup `MODKEY+Shift+G` / Delete `Backspace` |
| Arrange dock | `src/app/panels/ArrangePanel.cpp:1539` | Dock Position > / Close Timeline |
| Arrange viewport dock | `src/app/panels/ArrangePanel.cpp:1565` | Viewport Position > |
| Arrange marker | `src/app/panels/ArrangePanel.cpp:2143` | Rename / Colour > / Delete Marker |
| Arrange track header | `src/app/panels/ArrangePanel.cpp:3937` | Rename Track `MODKEY+R` / Duplicate Track `MODKEY+D` / Add Video Track / Add Audio Track / Remove from Group / Convert to Group / Group Selected / Render Track / Delete Track |
| Arrange track-group header | `src/app/panels/ArrangePanel.cpp:4041` | Rename Group `MODKEY+R` / Duplicate Group / Toggle Enabled / Add Video Track / Add Audio Track / Render Group / Ungroup (Keep Tracks) / Delete Group + Tracks |
| Arrange empty track area | `src/app/panels/ArrangePanel.cpp:4299` | Add Video Track / Add Audio Track / Add Track Group / Paste at Playhead `MODKEY+V` |
| Session track | `src/app/panels/ArrangeSessionGrid.cpp:96` | Add Video Track / Add Audio Track / Group This Track / Ungroup Track / Stop Track / Rename Track / Duplicate Track / Delete Track |
| Session empty slot | `src/app/panels/ArrangeSessionGrid.cpp:353` | Add Clip / Paste `MODKEY+V` / Launch Row in Group / Paste Selected Timeline Clip / Stop Track |
| Session scene | `src/app/panels/ArrangeSessionGrid.cpp:502` | Launch Quantize > / Keep Other Tracks Playing [x] / Then Play Next Scene [x] / Next Scene After > / Stop Scene / Send Scene to Timeline / Insert Scene Above / Duplicate Scene `MODKEY+D` / Delete Scene `Backspace` |
| Session dock | `src/app/panels/ArrangeSessionGrid.cpp:1965` | Dock Position > / Close Session |
| Curve editor | `src/app/panels/CurveEditorPanel.cpp:1329` | (computed) / Handles > / Quantise to Grid `Q` / (computed) / Copy `MODKEY+C` / Paste `MODKEY+V` / Delete `Backspace` |
| Curve editor dock | `src/app/panels/CurveEditorPanel.cpp:2597` | Dock Position > / Reopen Page > / Close Curve Editor |
| Drum dock | `src/app/panels/DrumPanel.cpp:389` | Dock Position > / Close Drums |
| Field patcher dock | `src/app/panels/FieldPatcherPanel.cpp:749` | (items drawn by helper) |
| Field patcher node | `src/app/panels/FieldPatcherPanel.cpp:1189` | Rename / Cut / Copy / Duplicate / Disconnect / Delete |
| Field patcher link | `src/app/panels/FieldPatcherPanel.cpp:1235` | Delete Wire |
| Field patcher strip | `src/app/panels/FieldPatcherPanel.cpp:1620` | (items drawn by helper) |
| Field patcher footer | `src/app/panels/FieldPatcherPanel.cpp:1699` | (items drawn by helper) |
| Field patcher empty space | `src/app/panels/FieldPatcherPanel.cpp:1728` | Empty page / (computed) > / (computed) |
| 2D view layer row | `src/app/panels/HistoryPanel.cpp:53` | History Source / New Document |
| Library sample / media entry | `src/app/panels/LibraryPanels.cpp:650` | Remove from favourites / (computed) |
| Library plugin entry | `src/app/panels/LibraryPanels.cpp:1116` | Remove from favourites / (computed) |
| Library field preset | `src/app/panels/LibraryPanels.cpp:1322` | Remove from favourites / (computed) |
| Mixer strip | `src/app/panels/MixerPanel.cpp:505` | Rename / Reset name / Colour > / Solo safe / Pre-fader sends / Reset strip / Move Left / Move Right |
| Mixer insert | `src/app/panels/MixerPanel.cpp:679` | (items drawn by helper) |
| Mixer panel | `src/app/panels/MixerPanel.cpp:1417` | Dock Position > / Close Mixer |
| Mod matrix curve | `src/app/panels/ModMatrixPanel.cpp:158` | Linear (Reset) / Ease In (+0.50) / Ease Out (-0.50) / Steep Exp (+0.85) / Steep Log (-0.85) / Invert Curve |
| Mod matrix dock | `src/app/panels/ModMatrixPanel.cpp:995` | Dock Position > / Close Mod Matrix |
| Performance control | `src/app/panels/PerfPanel.cpp:506` | Rename / Type > / Assign X Axis... / Assign Y Axis... / Clear Destinations / Listening X... (Move MIDI CC) / (computed) / Listening Y... (Move MIDI CC) / (computed) / Clear MIDI Bindings / Assign Parameter... / Clear Destination / (computed) / (computed) / Clear MIDI Binding / Colour Tint > |
| Performance canvas | `src/app/panels/PerfPanel.cpp:2362` | Dock Position > / + Add Control > / Clear Page Controls / Close Performance |
| Piano roll dock | `src/app/panels/PianoRollPanel.cpp:535` | Dock Position > / Close Piano Roll |
| Piano roll note / clip / empty stretch | `src/app/panels/PianoRollPanel.cpp:1144` | Add Note / Add Clip / Duplicate `Shift+D` / Mute `0` / Quantise > / Fx > / Delete `Backspace` / Settings |
| Sample studio waveform / slice | `src/app/panels/SampleStudioPanel.cpp:2237` | Copy `MODKEY+C` / Paste at Playhead `MODKEY+V` / Mute `M` / Solo `S` / Reverse `V` / Colour > / Split here `Double-click top` / Join `J` / Play slice `Q` / Convert to node / Zoom to selection `Z` / Zoom out `Shift+Z` / Delete `Backspace` / Settings `Double-click` |
| Sample studio dock | `src/app/panels/SampleStudioPanel.cpp:3381` | Dock Position > / Close Sample Studio |
| Terminal dock | `src/app/panels/TerminalPanel.cpp:698` | Dock Position > / Close Chat |
| 2D view text-style row | `src/app/panels/View2DPanel.cpp:8622` | Apply, Clearing Overrides / Redefine from Text / Duplicate |
| 2D view canvas | `src/app/panels/View2DPanel.cpp:9072` | Cut / Copy / Copy Merged / Paste / Duplicate / Duplicate To > / Add \"copy\" to Copies [x] / Default Masks on Fill Layers [x] / Layer via Cut / Free Transform / Mask from Selection / Deselect / Invert Selection / Crop to Selection / Fill... `Shift+F5` / Convert to Draw Node / Rasterize Layer / Effect on Below / Edit Text / Rasterize Layer / Convert to Shapes / Convert to Text Node / Edit Vector Points (A) / Convert Shape to Path / Deform Shape > / Layer Effects & Styles... / Rasterize Layer / Convert to Sketch Node / Ungroup / Flatten Group / Select Layer Pixels / Edit Fill... / Add Layer Mask / Hide Selection / Mask from Transparency / Mask All Objects / Delete Layer Mask / Group / Arrange > / Select All Layers / Trim Transparent Edges / Trim Top Left Colour / Trim Bottom Right Colour / Crop and Straighten Photos / Fit on Screen / Actual Pixels / Reset Rotation / Delete `Delete` |
| 2D view layer-mask thumbnail | `src/app/panels/View2DPanel.cpp:14344` | Paint Mask / Disable Mask / Mask to Selection / Mask from Selection / Invert Mask / Show Mask Overlay `\\` / Apply Mask / Delete Mask |
| 2D view vector-mask thumbnail | `src/app/panels/View2DPanel.cpp:14404` | Edit Vector Mask / Disable Vector Mask / Invert Vector Mask / Delete Vector Mask |
| 2D view layer row | `src/app/panels/View2DPanel.cpp:14542` | Rename / All Settings / Cut / Copy / Copy Merged / Paste / Copy Effects / Paste Effects / (computed) / Select Layer Pixels / Merge Layers / Merge Down / Apply to Layer Below / Match Color > / Merge Visible / Stamp Visible / Flatten Group / Flatten Image / Group Layers / Group from Layers... / Ungroup / Add Layer Mask / Mask from Selection / Hide Selection / Mask from Transparency / Mask All Objects / Delete Layer Mask / Add Vector Mask / Edit Vector Mask / Invert Vector Mask / Delete Vector Mask / Edit Fill... / Convert to Draw Node / Offset Half, Wrapped / Rasterize Layer / Rasterize Layer / Convert to Sketch Node / Convert to Text Node / Convert to Shapes / Trace to Vector... / Extract Text to Type Layer / Upscale 2x / Photo to Line Art / Colorize / Layer as Output / Effect on Below / Reset Distort / (computed) `Delete` |
| 2D view effect card header | `src/app/panels/View2DPanel.cpp:16174` | All Settings / (computed) / Move Up / Move Down / Duplicate / Reset / Remove Effect |
| 2D view effects list | `src/app/panels/View2DPanel.cpp:17169` | All Settings / Add Another / Reset / Remove Style |
| 2D view adjustments list | `src/app/panels/View2DPanel.cpp:17363` | All Settings / Release Clipping Mask / Duplicate Adjustment / Merge Down / Delete Adjustment `Delete` |
| 2D view dock | `src/app/panels/View2DPanel.cpp:18514` | Dock Position > / Close 2D View |
| 3D view select tool | `src/app/panels/View3DPanel.cpp:5826` | (computed) / Clear Rulers |
| 3D view Add (+ scene) items | `src/app/panels/View3DPanel.cpp:8078` | Mesh > / From canvas > / Camera / (computed) / HDRI... / New scene / Copy Scene `MODKEY+C` / Paste Scene `MODKEY+V` / Duplicate Scene `MODKEY+D` / Delete Scene |
| 3D view (object / empty space) | `src/app/panels/View3DPanel.cpp:8178` | Rename `F2` / Copy / Paste / Duplicate `Shift+D` / Hide `H` / Frame `F` / Group `MODKEY+G` / Ungroup `MODKEY+Shift+G` / Source > / Object > / Go to node / Remove `X` / Add > / Select > / Frame all `Home` / View > |
| 3D view dock | `src/app/panels/View3DPanel.cpp:8489` | Dock Position > / Close 3D View |
| Viewport panel dock | `src/app/panels/ViewportPanel.cpp:494` | Dock Position > / Clear Cards / Close Viewport |
