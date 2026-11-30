# One kit (Block B tracker)

Rule: one job, one kit part, one look. Done = the ratchet's stored counts reach the target and stay there
(`python3 tools/design/ratchet.py`, `--update` after a drop).

| Step | What | Start | Now | Target |
|---|---|---|---|---|
| B1 | Duplicate map (below) | – | done | – |
| B2 | Sliders / drags → `FieldWell::Slider/Drag/DragN` | 29 | 0 | 0 |
| B2 | Text and number inputs → `FieldWell::Input*` | 20 (+54 raw inputs) | 0 (0) | 0 |
| B2 | Colour pickers → `ColourChip::Draw / PickColour`, `FormParts::ColorDot` | 6 | 0 | 0 |
| B2 | Other raw widget calls | 133 | 57 | 0 |
| B2 | Style colour pushes (text tone etc. → `Ui::PushTextTone`) | 79 | 56 | 0 |
| B2 | Style var pushes (pads, gaps, border → `Ui::Push*`) | 69 | 16 | 0 |
| B2 | Local helper definitions | 26 | 20 | 0 |
| B3 | Hand shapes / hand text: tag content vs chrome | 443 / 138 | 4 / 2 (298 content regions) | chrome 0 |
| B4 | Disabled look, one menu order, one key table | 153 disabled | disabled 0 | 0, goldens adopted |

## B1 duplicate map (one job → one part)

| Job | Was | Part |
|---|---|---|
| Colour swatch / button | 2 `ColorButton` + 1 `ColorEdit3` | `ColourChip::Draw`, `FormParts::ColorDot` |
| Colour picker popup | 3 `ColorPicker3` with 2 flag sets | `ColourChip::PickColour(rgb, full)` |
| Number slider | 29 raw `Slider*/Drag*` in 13 files | `FieldWell::Slider<T> / Drag<T> / DragN` |
| Text field | 20 raw `InputText*` in 11 files | `FieldWell::InputText / WithHint / Multiline` |
| Number field | `InputFloat` (zoom) | `FieldWell::InputFloat` |
| Icon chip | `IconChip` ×6 local copies | `PanelKit::ToolChip` (2D View keeps its own size) |
| Text chip | `TextChip` ×4 | `PanelKit::ToolTextChip` / `ToolTextW` |
| Alpha helper | `WithAlpha` ×2 | `tok::` colour helper (B2 next) |
| List picker | `PanelKit::Picker` ×2 overloads | already one part |

Allowed exceptions: the debug-only Style Editor (`StageFloating.cpp`, `#ifndef NDEBUG`) keeps `ColorEdit4` inside a
`ui-content` region, since it edits raw ImGui style colours with alpha.

## Open checks

- M3 (20 layers at 1080p under 4 ms) read 6.8 ms on battery at 17 %; CPU submit 0.2 ms, no compositor code in this
  block. Recheck on mains power before the push.

## B3 state (2026-11-29, moved from the Air to the Pro)

- Tagged: 293 hand-drawn calls wrapped in `// ui-content-begin: <reason>` regions (canvas content: waveforms, clips,
  notes, curves, transcript text, layer thumbnails). `content_report.py` lists each region with its reason.
- Left (chrome, to move onto kit parts): `ctl_hand_shapes` 203 and `ctl_hand_text` 85 in `ratchet.json`.
  Largest: ChatPanel 51 / 26, MixerPanel 27 / 6, PerfPanel 27 / 5, View2DLayers 24, ArrangeSessionGrid 13 / 6,
  ArrangePanel 12 / 4, StageNodeBodies 3 / 8.
- Debug Style Editor: its alpha colour field is now the kit part `ColourChip::EditRgba`, not a content region
  (a region may only hide drawing, never a widget).
- The Air's helper scripts were never committed and are lost. `tools/design/hand_draw_map.py` is rebuilt: no
  argument lists chrome left per file; a file argument lists each call with its function.
- ChatPanel done (77 -> 0): new kit part `components/Surface.h` (fill ladder Band / Rest / Row / Hover / Press / On,
  Edge 12% / 16%, Rule, Pane, Popup, Accent, AccentEdge, Bar, Dot, Text, Tick, Dash). Chat's 13 private fill levels
  now sit on the ladder (each moved at most 2%; hairlines 8% -> the 16% divider). Video badges, the text-selection
  highlight and composer tints are tagged content. 34 chat tokens left unused were removed from surfaces.json.
  Before/after chat shots at plan end (no build until then).
- MixerPanel 33 -> 6: its private pot copy is gone (one `DeskParts::Pot`, now with an optional double-click reset;
  the Drum panel's pot caption moves to the Caption type step). The fader and scribble strip draw through new
  `DeskParts::Fader` / `FaderTrackOf` / `ScribbleBack` / `ScribbleFront`; taper, tips, undo and rename stay in the
  panel. The fader lint accepts `DeskParts::Fader`. 24 tokens left unused were dropped with the new
  `tools/design/drop_tokens.py`.
- Left in MixerPanel: 6 calls in the insert-chip code (`DrawInserts`, `DrawInsertChip`), unused since the desk look.
  Delete or bring back: owner's call.
- PerfPanel 32 -> 0: the card, its edges, the horizontal slider, XY pad, bang, step pads, bypassed veil and tag,
  and the MIDI-learn strip draw through new `PerfParts` (same tokens, same look); the title goes through
  `Surface::Text`. Values, hit areas and undo stay in the panel.
- View2DLayers 25 -> 0: layer-row chrome (selection fill, colour label, disclosure, clip arrow, thumb rings, mask
  well and off-cross), the tool-section hairline and the align / distribute marks moved to new `LayerParts`.
  The option bar's commit / cancel marks are now the Check / Close glyphs instead of drawn strokes; 6 tokens dropped.
- ArrangeSessionGrid 19 -> 0: tiles, selected / playing marks, progress ring, stop square, drop line / cell and
  the grid hairlines moved to new `SessionParts`; labels through `Surface::Text`. The 1 px drop lines now use
  tokens instead of size literals (2 fewer).
- ArrangePanel 16 -> 0: S / M toggles, lane well, opacity strip, scrub tag and render lock veil moved into `ArrangeParts`; the viewport-monitor button is now the Viewport / ViewportFill glyph (was hand-drawn lines).
- StageNodeBodies 11 -> 0: info lines, particle gizmo, "mod" / "pal" tags and the field unit caption moved into `NodeCardParts`; same tokens, same look.
- SettingsWindow 6 -> 0: nav tab, theme swatch and expression-preset row moved into `SettingsParts`; same look.
- View2DWidgets 5 -> 0: header wash, option-bar text and anchor-grid dots added to `LayerParts`; same look.
- PianoRollPanel 5 -> 0: clip strip block and name, drop notice into `PianoRollParts`. The empty-roll hint now uses `EmptyState` (Body Medium, was the plain font): the one look change.
- ViewportPanel 4 and View3DPanel 4 -> 0: plain washes, dots, titles and focus rings now go through `Surface` (new `Surface::Frame` for a coloured outline). The 3D toolpad dots use auto segments (token dropped).
- View2DText 4 -> 0: text box outline, selection, caret and bar divider added to `LayerParts`.
- DrumPanel 4 and GeometryParams 4 -> 0 through `Surface`. Layer Stack headers lose their grip dots (owner rule: no grips; the row still drags). 3 tokens dropped.
- Terminal, History, CurveEditor, CliSetup, StageSidePanels, StageMenuBar (18) -> 0 through `Surface` (new `Surface::Line` / `Surface::Path`); CurveEditor's card disclosure is `LayerParts::Disclosure` (same shape).
- Last 16 files (1-2 hits each) -> 0 through `Surface` (a script rewrote each call in place; Dot / Ring use auto segments, 1 token dropped). TerminalDraw's box-drawing lines are terminal cell content: tagged a content region.
- Left: MixerPanel 6 (4 / 2), all in the parked insert-chip code (`DrawInserts`, `DrawInsertChip`), which nothing calls.
- Next: B4.

## B4 state (2026-11-30)

- Disabled: 166 raw `ImGui::BeginDisabled` / `EndDisabled` pairs in 37 files now go through `Ui::BeginDisabled` / `Ui::EndDisabled` (plus a scoped `Ui::Disabled`) in `UiScope.h`. Same ImGui call underneath, so no look change yet; the disabled look now has one owner.
- Menu order: `context_menu_order.py` 47 menus, 0 violations, baseline empty. Key table: `keys_gate.py` 408 chords x 3 OS, kShortcuts = Settings > Keys = 250 rows, 0 problems. Both already one source; nothing to move.
- Goldens: macOS goldens are rendered with `golden.py --update` from the plan-end `ibuild.py` build; Windows / Linux come from the first green CI run after the push (`adopt_golden.sh`).

