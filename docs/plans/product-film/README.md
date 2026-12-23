# Product film: the 3D engine without workarounds

Started 2026-12-23, branch `feature/product-film`, on top of `release/everything-2026-12-23` (it holds all of
`main` and `feature/engine-10x-main`).

1. **Goal.** The next product film needs no workaround outside the engine: one process for all shots, brand colours
   kept, real softboxes, grain and edges that hold in close-up, CAD files opened directly.
2. **Scope.** The twelve items of the owner's brief of 2026-12-23. Not in it: a second path tracer, new nodes where an
   existing node can carry the setting, releases.
3. **Approach.** Extend what exists: `--frame --batch/--serve`, Render 3D's tone map and bloom, Material, Environment,
   Model 3D, Camera. Shader maths lives in shared `Render3D*.h` headers, so the software Vulkan driver on Linux can
   draw what Metal will draw.
4. **Steps.** 1, 2, 3, 5, 4, 6, then 7 to 12. One commit per item.
5. **Risks.** Metal shader text is compiled when the app runs, not when it is built, so the macOS build alone does not
   prove a shader. No Mac here, so no Metal timings.
6. **Proof.** One before/after picture or time per item on the same frame. Every new setting at its default gives
   today's picture.
7. **Decisions.** Recorded in `docs/project/DECISIONS.md`.

`movie.py` and `steady.py` are not in this repository (they live in the Creative Studio kit on the Mac).
