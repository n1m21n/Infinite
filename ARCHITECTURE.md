# Architecture Map

Diagrams of the layers, threads, and per-frame data flow live in [`docs/engine/ARCHITECTURE_FLOWS.md`](docs/engine/ARCHITECTURE_FLOWS.md).

This map reflects the modular C++20 codebase layout under `src/`. Instead of relying on fragile line numbers, use the directory and symbol anchors below to jump straight to the subsystem you need.

---

## High-Level Layers

| Layer | Directory | Role |
|---|---|---|
| Entrypoint | `src/main.cpp` (~300 lines) | CLI/isolated-profile flags (`--cli`, `--file-picker`, `--isolated`), `InitApp(fc, argc, argv)`, main GLFW event loop, DAW plugin closed-editor fast path |
| Editor UI & Frame Loop | `src/app/frame/`, `src/app/panels/`, `src/app/bodies/`, `src/app/ui/` | Frame pump (`CookFrame.cpp`, `StageFramePump.cpp`), menus/shortcuts (`StageMenuBar.cpp`, `StageKeyboard.cpp`), docked panels, node body drawers, and the shared design kit (`src/app/ui/design/`) |
| Graph & Agent API | `src/app/graph/` | Graph mutation, patch save/load, clipboard, group power, sample generator, and all agent RPC/MCP commands (`Api*.cpp`, `ApiRegistry.h`) |
| Node Library | `src/nodes/` | Engine-side node implementations (`INode`, `IAudioSource`, `IGeometrySource`) — no ImGui |
| Core & Field Compiler | `src/core/`, `src/core/field/` | `INode`, `NodeFactory`, `Transport`, `Modulation`, BVH/mesh/color/STEP/curve utilities, provenance, and the Field lexer/AST/IR/bytecode/GLSL/DSP compiler |
| Audio Engine | `src/audio/` | Real-time lock-free `AudioEngine`, `AudioWorkerPool`, `ParamMailbox`, `CompensationDelay`, DSP kernels, MIDI/note model, and plugin scanner |
| Arrangement & Timeline | `src/arrange/` | `ArrangeModel`, `NoteSchedule`, MIDI/media import, and Piano Roll checks |
| Rendering Backend (RHI) | `src/engine/`, `src/engine/rhi/` | Scene representation (`Scene.h`, `LightClusters.h`, `Ies.h`) and GPU backends (`MetalDevice.mm`, `VulkanDevice.cpp`, `Oidn.h`, `CleanLight.h`, `RhiStub.cpp`) |
| Platform Layer | `src/platform/` | Cross-platform native shims (`Platform.h` — every `Platform::` function has macOS, Windows, and Linux implementations), VST3/AU crash guard & hosting, NDI, MIDI out, offscreen GL |
| DAW Plugin Target | `src/plugin/` | `engine/`, `ipc/`, and `shell/` for building Infinite as a VST3/AU instrument & effect plugin |
| Self-Test Harness | `src/app/selftest/` | Env-var-gated headless & runtime self-tests (`INFINITE_*TEST=1`) |

---

## 1. Entrypoint & Frame Loop (`src/main.cpp`, `src/app/frame/`)

- **`src/main.cpp`**: Parses `--isolated`, `--cli` (`InfiniteCli::Run`), and `--file-picker` before creating a window; calls `InitApp(fc, argc, argv)` and drives the frame loop.
- **`src/app/frame/FrameCtx.h` & `StageFramePump.cpp`**: Shared frame state (`FrameCtx`), event polling, modulation pass, cook tick, and present (`StagePresent.cpp`).
- **`src/app/frame/CookFrame.cpp`**: Pull-based visual cooking (`CookIfNeeded(frameId)`) and cache invalidation.
- **`src/app/frame/StageMenuBar.cpp` / `StageKeyboard.cpp` / `StagePopupsA.cpp` / `StagePopupsB.cpp`**: Top menu bar, global & panel keyboard shortcuts (gated by `tools/design/keys_gate.py`), and modal popups.
- **`src/app/frame/StageLayout.cpp` / `StageSidePanels.cpp` / `StageLinks.cpp` / `StageNodeBodies.cpp`**: Canvas layout, side rails, wire/link drawing, and dispatching node body drawers.

---

## 2. Node Library & Two-Object Split (`src/nodes/`, `src/app/bodies/`)

Every node follows the two-object split:
1. **Engine (`src/nodes/<Name>Node.h/.cpp`)**: Owns math, DSP (`ProcessBlock`), GPU/geometry cooking (`CookIfNeeded`), parameter registration (`VisitParams`, `ParamRef`), and save/load. Never calls ImGui.
2. **Drawer (`src/app/bodies/*.cpp`)**: Renders knobs, dropdowns, and visualizers using declared `params::Row` tables (`Ui::DrawParams` / `Ui::DrawKnobs`) and the shared design kit (`src/app/ui/design/`).
   - `AudioNodeBodies.cpp`, `AudioBodyKit.cpp`, `OscBodies.cpp`, `SamplerBodies.cpp`, `NoteBodies.cpp`, `SpatialMixerBody.cpp`, `VmpcBody.cpp`
   - `FxBodies1.cpp`, `FxBodies2.cpp`, `ParamBodies1.cpp`, `ParamBodies2.cpp`, `PreviewBodies.cpp`
   - `FieldParams.cpp`, `GeometryParams.cpp`, `SketchParams.cpp`, `Sketch3DParams.cpp`

---

## 3. Graph, Persistence & Agent API (`src/app/graph/`)

- **Graph Core**: `Core.cpp`, `GraphHosts.cpp`, `AudioTopology.cpp`, `Disconnect.cpp`, `GroupPower.cpp`, `NodeClipboard.cpp`, `ExportImage.cpp`.
- **Agent & CLI Commands**: Every command is declared once in `src/app/graph/Api*.cpp` (`ApiRegistry.h`, `ApiNodes.cpp`, `ApiArrange.cpp`, `ApiField.cpp`, `ApiFieldBoxes.cpp`, `ApiMeasure.cpp`, `ApiNotes.cpp`, `ApiScene.cpp`, `ApiScene3D.cpp`, `ApiScript.cpp`, `ApiStudio.cpp`, `ApiTree.cpp`, `ApiView2D.cpp`, `ApiWhy.cpp`, `ApiWindow.cpp`, `ApiLearn.cpp`). `docs/api/commands.json` is generated directly from the registry (`infinite api --all`), and `docs/api/contract.json` locks compatibility.
- **Sample Generator & Local Learning**: `GenerateSamplesNode.*`, `NeuralSampleGen.*`, `LearningLog.*`.

---

## 4. Docked Panels & Design System (`src/app/panels/`, `src/app/ui/`)

- **Major Panels (`src/app/panels/`)**:
  - Timeline & Session: `ArrangePanel.cpp`, `ArrangeRender.cpp`, `ArrangeSession.cpp`, `ArrangeSessionGrid.cpp` (data model in `src/arrange/`).
  - Music & Audio: `PianoRollPanel.cpp`, `DrumPanel.cpp`, `MixerPanel.cpp`, `MixerRender.cpp`, `SampleStudioPanel.cpp`, `ModMatrixPanel.cpp`.
  - Visual & 3D: `View2D*.cpp` (`View2DCore.cpp`, `View2DCanvas.cpp`, `View2DBars.cpp`, `View2DEffects.cpp`, `View2DActions.cpp`), `View3D*`, `CurveEditorPanel.cpp`.
  - Coding, Agents & Tools: `FieldPatcherPanel.cpp`, `TerminalPanel.cpp`, `ChatPanel.cpp`, `Performance`/`PerfPanel.cpp`, `LibraryPanels.cpp`, `SettingsWindow.cpp`, `HistoryPanel.cpp`, `Minimap.cpp`, `FindOverlay.cpp`.
- **Design System (`src/app/ui/design/`)**:
  - Single token source `tokens.json` → generated `Tokens.gen.h`, `Glyphs.gen.h`, `BrandLogo.gen.h`, `AgentLogos.gen.h`.
  - Layout, typography, density, animation, formatting, and keymap primitives: `UiLayout.h`, `UiScope.h`, `UiType.h`, `UiDensity.h`, `UiAnim.h`, `UiFmt.h`, `DrawParam.h`, `Keymap.h`, and `components/`.
  - Enforced by `tools/design/ratchet.py`, `tools/design/ui_audit.py`, `tools/design/keys_gate.py`, and `tools/design/panel_contract.py`.

---

## 5. Core, Field Compiler & Rendering (`src/core/`, `src/core/field/`, `src/engine/`)

- **Core (`src/core/`)**: `INode`, `NodeFactory`, `Transport`, `Modulation`, `ColorSpace.h`, `BlendModes.*`, `BrushEngine.*`, `Bvh.*`, `CurveOps.*`, `StepImport.*`, `Provenance.h`, `InfiniteCli.*`, `SelfUpdate.*`, `AudioSummary.*`, `BenchReport.*`.
- **Field Language (`src/core/field/`)**: Lexer, parser (`FieldAst.h`), IR (`FieldIR.*`), bytecode VM (`FieldBytecode.*`), element/pixel/audio backends (`ElementBackend.*`, `ElementGlslBackend.*`), alias & cycle analysis (`AliasAnalysis.*`, `FieldCycles.*`), and Field Patcher box graph (`FieldBoxGraph.*`, `FieldBoxRegistry.*`).
- **Rendering Backend (`src/engine/`, `src/engine/rhi/`)**: `Scene.h`, `LightClusters.h`, `Ies.h`, `Rhi.h`, `MetalDevice.mm` (macOS ray-traced & live settle renderer with runtime-loaded Open Image Denoise via `Oidn.h`), `VulkanDevice.cpp`, and `RhiStub.cpp`.

---

## 6. Audio Engine (`src/audio/`)

- **Real-time callback (`AudioEngine.*`, `AudioWorkerPool.*`)**: Strictly lock-free and allocation-free on the audio thread.
- **Main-to-audio handoff**: `ParamMailbox.*` (latest-value atomic slots per parameter), `NoteEventQueue.h`, `MeterRing.*`, `AudioCaptureRing.*`, `CompensationDelay.h` (PDC).
- **DSP & Hosting**: `AudioVoice.*`, `EffectDefs.*`, `DspMath.h`, `FpContract.h`, `PhaseShape.h`, `MidiFile.*`, `PluginScanner.*`.

---

## 7. Platform Layer & DAW Plugin (`src/platform/`, `src/plugin/`)

- **`src/platform/`**: `Platform.h` declares every OS service; implementations live in `Platform.mm` (macOS), `src/platform/win/` (Windows), and `src/platform/linux/` (Linux), plus shared helpers in `src/platform/common/`. Includes `PluginVST3.*`, `PluginCrashGuard.*`, `OffscreenGl.h`, `AppPaths.h`, `MidiOutMac.mm`, and `ndi/`.
- **`src/plugin/`**: `engine/` (`HostAudio.h`, `PluginView.h`), `ipc/`, and `shell/` for VST3/AU builds.

---

## 8. Dev, Test & Verification Harness (`src/app/selftest/`, `tools/`)

- **In-app self-tests (`src/app/selftest/`)**: Activated via `INFINITE_<NAME>TEST=1` (e.g., `AudioSweepTests.cpp`, `FieldTests1.cpp`, `FieldTests2.cpp`, `Headless.cpp`, `I18nTests.cpp`, `LightMoveTest.cpp`, `MenuAliveTests.cpp`, `View2D*`, `GenSampleTests.cpp`, `BvhTests.cpp`).
- **Build & CI scripts**:
  - Builds: `python3 scripts/ibuild.py build|obj|run` (single-build lock, RAM-aware `-j`).
  - Static preflight: `python3 tools/ci/preflight.py --fast` (`drift`, `workflows`, `nodeshots`, `i18n`, `manuals`, `parity`, `steps`).
  - Design & research gates: `tools/design/ratchet.py`, `tools/design/keys_gate.py`, `tools/design/panel_contract.py`, `tools/brand/brand_lint.py`, `tools/research/research_lint.py`.
