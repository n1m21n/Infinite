# Engine waves after 13: working notes

Base: `origin/main` 596142005. One `feature/<wave>` branch per wave. Nothing goes into `main` without the owner's go-ahead.
Method: profile first, keep a change only when an A/B measurement shows a real gain and parity checks pass.

## Profile, round 1 (cloud Linux, 4 cores, llvmpipe; GPU times here are not representative)

| Area | Measured | Verdict |
|---|---|---|
| Load / save / undo, 600 nodes | 12 / 5 / 11 ms | Not worth changing |
| Graph edit, 600 nodes with 200 synths | about 8 ms (first build on open: about 400 ms) | Not worth changing. Corrects the earlier "85 to 390 ms per edit" reading: that was the first build |
| Canvas editor, 300 nodes | app code about 3% of samples, no hot spot | Dropped |
| Audio render of shipped patches | 20 s of audio in 1 to 2 s; slow patches are 88% software GL | Dropped |

## Waves

| Wave | Branch | Result |
|---|---|---|
| 14 | `feature/wave14-view2dtest-memory` | Done. `VIEW2DTEST` ran out of memory because retired nodes are only freed at a frame boundary and the suite runs in one frame. Test-only fix: peak over 14 GB to 5.3 GB; 1244 pass, 4 expected timing fails, 3 macOS gaps. |
| 15 | `feature/wave15-terrain-build` | Done. Terrain water filling uses a radix heap. 25 to 35% faster (default 820 to 575 ms), output bit-identical over 400 random settings. |
| 16 | `feature/wave16-surface-splat` | Done (Windows/Linux path). Particle surface splat uses plain adds, one thread per slab: Liquid cook 83 to 50 ms, meshes bit-identical. Metal unchanged. |
| dropped | Forest | Trees already grow on all cores (15 to 27 ms each); no single hot spot. |
| 17 | `feature/wave17-sim-scatter` | Done (Windows/Linux path). Particle-to-grid in slabs, no atomic adds: Sand and Snow about 1.4x faster, Liquid about 10%, identical output. Metal unchanged. |
| 18 | `feature/wave18-texture-hash` | Done. Displacement/Set Color texture change check: 47 to 3 ms per 1080p read; Displacement cook 58 to 11 ms. GEOTEST passes. |
| dropped | Smoke sampling | Already vectorized by the compiler; no result-preserving gain found. |
| 19 | `feature/wave19-wavetable-build` | Done. Factory wavetables built on several cores (first synth added): about 145 to 52 ms, bit-identical. |
| dropped | FM inline floor | Slower (0.56 to 0.81 ms a block): the library floor is already one instruction. Reverted. |
| dropped | Field Synth, Analog, Spectrum Slide blocks | Already threaded or vectorized; no hot spot that keeps the sound identical. |
| dropped | Liquid pressure solve | Would need a second processor-only copy of the kernel for about 5%. |

## Verification of waves 14 to 19 together (llvmpipe)

DSPTEST, ALIASTEST, SYNTHSIMDTEST, FXAUDIT, GEOTEST, RENDER3DCACHESWEEPTEST pass. VIEW2DTEST: 1244 pass, only M3 to M6
timing fail, 3 macOS-only gaps. All 20 SIMSPEED cases hash the same as main. Changed files also compile with gcc.
Not built: macOS and Windows (CI runs when the feature branches are pushed).
| 20 | `feature/wave20-windows-flush` | Done. Windows never set flush-to-zero on the audio threads (MSVC macro names). Fading effect tails cost up to 1.7x without it. Needs the Windows CI build. |
| dropped | Node creation time | Only Oscillator (38 ms, once) pauses; the rest are under 5 ms. |
| dropped | Graphics memory | Image nodes keep only their output (15.8 MB at 1080p, 16F); scratch buffers are already shared. |

## Not done

- Windows on ARM: `ReverbKernel`, `ReverbKernelLegacy` and `ProximityLinesNode` test `__ARM_NEON`, which MSVC may not
  define, so they would run the plain code there. Needs a Windows ARM build to change and check.

## Waiting for Naman

- Nothing is merged into `main`. The `feature/wave14` to `wave20` branches are pushed.
- `bugfix/gltf-empty-buffer` and `ci/mac-checks` are pushed too.

## Second part of the night (from 22:30 UTC)

- CI for waves 14 to 20 together was started by hand (run 52628476833). macOS never got a machine there.
  Every Windows (x64, ARM64) and Linux job passed, including sanitizers and the realtime check.
- Mac checks on hosted virtual Macs: branch `ci/mac-checks`, `tools/ci/maccheck/` (probe, then old `d31d15e4`
  against new). Results to be added.
- `bugfix/gltf-empty-buffer`: a model file with a buffer of no length and an empty file name crashed the app.
  Found by the gltf fuzzer, fixed, crash file kept in `tools/bughunt/fuzz/seeds/gltf/`.
- `feature/wave21-msaa-buffer-share` (local branch, merged into the working branch): the MRT pass borrows the
  image's multisampled colour and depth, so each Render 3D node with passes holds two fewer buffers. By size at
  1920x1080, 4x: about 66 MB less (8-bit), 100 MB (float). Calculated, not measured on a graphics card.
  Passes byte-identical to pass-by-pass in 12 sample/shading combinations; GEOTEST and the cache sweep pass
  (llvmpipe). Applies to Windows, Linux and the Mac's OpenGL 3D path.
- Nightly hunt also reported a Field reader crash (not reproduced: 40 minutes of fuzzing, no crash) and a leak.
  The same headless tests with leak detection, run here at `596142005`, found only 320 bytes held by the system
  font library (fontconfig). A suppression entry would quiet it; not added.

## Mac checks, round 1 (run 52632075235, hosted virtual Mac, old `d31d15e4` against new)

- Metal works there (a virtual Apple GPU runs compute kernels). OpenGL only through Apple's software renderer, so
  no OpenGL speed or graphics-card claims from it. Both versions build.
- New code: DSPTEST, SYNTHSIMDTEST, FXAUDIT pass. GEOTEST passes on both.
- CPU times (one run each, both on the Mac): Terrain 535 -> 418 ms cold, 557 -> 355 forced; Displacement
  85 -> 9 ms cold, 52 -> 5.5 forced. Liquid unchanged (Metal path).
- Simulations: cloth, rigid bodies, smoke, liquid hashes identical. Fire, sand, snow differ by rounding (same
  totals, positions and counts; snow mesh 28200 vs 28140 triangles) - from waves 9 to 13. Times within noise.
- Not judged yet, so round 2: ALIASTEST fails on the new code (no old result), the 3D cache sweep fails 5 checks on
  old and new alike and saved no pass pictures, VIEW2DTEST ran out of time.

- `bugfix/wav-header-overflow`: two faults in the WAV/AIFF reader found by the audio fuzzer (merged here).

## Mac checks, round 2 (run 52644647472): old and new identical, so none of it is from these waves

- ALIASTEST: one case over its gate on the Mac only, old and new: Cycle Shaper sine at 500 Hz, -90.2 dB (gate -105).
- VIEW2DTEST: 264 pass, the same 16 failures on both (software renderer), stopped at 90 minutes.
- 3D cache sweep: Render 3D's program does not link - 17 fragment samplers, Apple's OpenGL allows 16. From the
  specular map (`0d2b3437a`, in the v2.5.0 tag). Fixed in `bugfix/render3d-mac-texture-limit` (merged here): such a
  chip builds it without the specular map. Not seen on a real Mac; round 3 (run 52668496241) checks the virtual one.

## Mac round 3 (run 52676966472)

With the fix the program links on the virtual Mac (16 units): all five 3D sweep checks that failed now pass, and
GEOTEST passes. The sweep takes about 52 minutes there in software. Not seen on a real Mac.

## Next step (handed over 2026-12-30, 09:51 UTC)

Naman asked for the rest (merging and preparing v2.5.1) to be done in Claude Duet. `main` has nothing from this work.
To merge, in order: `feature/wave14` to `wave21`, `bugfix/gltf-empty-buffer`, `bugfix/wav-header-overflow`,
`bugfix/render3d-mac-texture-limit` - all on GitHub, and they merge cleanly onto `1f40a5bf0`. Merge these, not this
working branch. Build run 52710163195 (`0848ca5c7`, the same code): check Windows and Linux passed before merging.
