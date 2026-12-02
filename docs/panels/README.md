# Panels

Code is in `src/app/panels/`. Full table and gaps: [overview, section 2](../OVERVIEW.md#2-panels). Status: [STATE.md](../STATE.md#panels).

| Panel | Code | Documents |
|---|---|---|
| 2D View | `View2D*.cpp` | none; tests `View2DParityTests`, `View2DSelfCheck*`, `tools/parity/` |
| 3D View | `View3DPanel.cpp` | none; arranges node outputs and never writes back into them |
| Piano Roll | `PianoRollPanel.cpp` | check `src/arrange/PianoRollCheck.cpp` |
| Sample generator and Sample Studio | `SampleStudioPanel.cpp`, `src/app/graph/GenerateSamplesNode.{h,cpp}` | [overview, 2.2](../OVERVIEW.md#22-sample-generator-generate-samples-node-and-sample-studio) |
| Chat | `ChatPanel.cpp` | [CHAT.md](CHAT.md) |
| Arrange, Mixer | `Arrange*`, `MixerPanel.cpp` | skill `timeline-arrangement-architecture` |
| Curve Editor, Performance, Field Patcher, Drum, Terminal, Settings and others | `src/app/panels/` | skill `panels-sweep` |
