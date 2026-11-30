# Green & lean: what is left (written 2026-11-30)

Start here next session. Block A is done. Block B is done but not pushed. Block C is the last block, then the plan-end steps.

## Where the work is

| Block | Branch / worktree | State | Pushed |
|---|---|---|---|
| A | merged | done | yes |
| B (one UI kit) | `ui/one-kit` (tip `491c459b`) | done; goldens wait for plan end | no |
| C (AI-ready engine) | `feature/ai-engine` in `worktrees/ai-engine` (77 commits over `origin/main`) | C1-C4 done, C5 waits on the owner, C6 open | no |

## Block C: what is left

| # | Item | Done when | Next action | Needs owner? |
|---|---|---|---|---|
| C5 | Swarm (new feature) | Owner approves the design; kept only if it beats one agent on complex tasks | Show the design; build nothing before a yes | **yes, approval** |
| C6a | 3D parity | Probe shows 0 unresolved | **done** (468 done, 627 out) | - |
| C6b | Engine milestone 1, gate R1: engine raster >= 1.5x GL on B4 | B4 m: GL p50 / engine p50 >= 1.5 | **done**: 3.6x / 3.1x / 2.0x at s / m / l | - |
| C6c | Engine milestone 1, gate R3: 30 fps (33 ms) for 10 min, every feature on, 8 GB M2 | Soak p50 <= 33 ms, no leak, no audio drops | **done**: soak p50 25.8 ms, footprint flat, 0 deadline misses | - |
| C4+ | C4 context (`tools/field-coder/context.py`) reaches Field Coder's local model and the in-app agent | Both see node map, live state, example | wired; C1 re-run waits for the owner's OK (claude -p batch) | OK to run |

### C6 speed tries, in order (keep each only if B4 measures better)

1. **Surface shader variants.** The bisect found the engine slowdown: `df613773` (2026-11-11) grew the Metal surface shader `r_fs` (sheen lobe and tables, triplanar and bump map taps, hair and strand paths). Engine raster at m went 12.8 -> 21.2 ms though B4 uses none of those features. Compile `r_fs` variants with function constants (maps, sheen, hair), chosen from what the frame's instances use, the way `kMrt` / `kRay` already work. Expect most of the 8 ms back.
2. **Overlap CPU and GPU.** `Render` waits on the GPU every frame (`WaitChecked`), so encoding and GPU never overlap: GPU 10.5-17 ms inside a 14-23 ms render. Render into one of two images and show the other (one frame of latency), or wait only where the picture is read.
3. Re-measure R1 at s / m / l and RT reflections at m, then the 10-minute soak.

Today's numbers (quiet machine, release, M2 8 GB, p50 ms):

| | GL | Engine raster | Ratio (gate 1.5x) | Reflections m (gate 33) |
|---|---|---|---|---|
| s | 21.6 | 18.1 | 1.19x | |
| m | 26.5 | 24.3 | 1.09x | 42.8 -> soak p50 44.2 |
| l | 35.9 | 33.3 | 1.08x | |

GL itself also slowed (13.5 -> 26.7 ms at m since 2026-11-10) from GL-only quality features (raster probe GI, sheen, more through 2026-11-17). Not a bug; it only means the R1 ratio is measured against a heavier GL.

### Done this session (for context)

- Parity: the "1085 open rows" were a wrong map path; 10 real rows settled.
- Engine: ray clusters built only for copies that held still (reflections at m 172 -> 45 ms).
- Engine: autorelease pool per frame (leak +420 MB/min fixed; soak footprint 947 MB flat).
- `INFINITE_ENGINE_PROF` prints the live frame's GPU ms (`gpu=`).
- Bench scripts kept in `tools/perf/b4/` (`run.sh`, `mem.sh`, `bisect_step.sh`).

### Watch for

- One soak rerun exited 139 at frame ~4800 with no crash report; not seen again (lldb 9032 frames, plain 18032 frames). Likely the wrapper shell. If it repeats, fix it before any speed work.
- An Antigravity scheduled job runs headless `build/Infinite.app` every 6 hours; it loads the machine. Check `pgrep -fl Infinite` before benching.
- `INFINITE_EXITAFTER` counts frames, not seconds.

## Plan end (after C6, before any push)

1. One build (`python3 scripts/ibuild.py build`).
2. Mac muted, then CHATTEST, VIEW2DTEST, RPCBATCHTEST (C2's 13 new checks).
3. `headless_smoke.sh` (C3's 5 `--edit` checks).
4. `golden.py --update` (Block B's goldens), panel shots.
5. Merge `origin/main` into both branches; read the CI run history first: `main` was red on Build on every platform.
6. Re-run the C1 bench before / after (dev split, Haiku): baseline 20, C4 30 / 39.
7. Push `ui/one-kit` and `feature/ai-engine` only with the owner's OK. First push proves the C3 CI step (reference 39 / 39, replay >= 28 / 39).
8. Bench scripts: `tools/perf/b4/`.
