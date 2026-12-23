# 3D goals: where to resume (2026-12-23, 05:45)

Branch `feature/3d-goals`, local only. Last finished step: B3-B5 "light follows".

1. **L5, lighter far trees.** Code written, never run. Bench build was under way (`/tmp/ibuild_bench.log`).
   Before it, 1,600 trees at 1024 took 136-171 ms on the graphics chip; goal 33 ms. Measure off and on, check that
   off is pixel-identical, look at one picture, commit.
2. **M4, 3D walker.** `src/core/Walker3.*` is not in CMake. The node's 3D mode is in `wip/` (WalkerNode.h/.cpp to
   src/nodes, ParamBodies2.cpp to src/app/bodies, Walker.h to src/core); syntax-checked only.
   Fix first: time is divided by sqrt(size) in Cook and Landed(), which changes saved patches with size other than 1.
   Make that apply only with a new option on.
   Last report: passes flat, downhill 10 deg, pushes from behind and the side, both turns.
   Falls uphill 10 deg, on 10 cm stairs, and with a 100 N forward push.
   Training results land in /tmp/claude-501: w1, w2, w3 (3D), y_stairs (2D), then a* (speeds and moods for M5).
3. **M6, body.** `src/core/Figure.*`: one skin grown from muscles, no download. Not in CMake or the app.
   36k points, 6 ms a pose, 2.2 s to grow once. View: build `wip/figlook.cpp` with Figure.cpp.
   Wrong: neck too long, gaps at armpits and collarbones, mouth broken, waist narrow, crease in front of the bent knee.
4. Then M5, A9, M7, M8, A10.
