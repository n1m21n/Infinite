# What went into 2.5.1, and what was measured

30 December 2026. Everything since the v2.5.0 tag (`1c2a0eb32`). Speed numbers are from one cloud Linux machine with
4 cores and no graphics card unless a line says otherwise, so they show direction, not what a given computer gets.

| Work | What users get | How we know |
|---|---|---|
| Render 3D on Macs | 3D pictures draw again where the program did not build in 2.5.0 (17 textures, Apple allows 16). No specular map there | All 5 failing checks pass on GitHub's virtual Mac. Not seen on a real Mac |
| Presets | 764 presets on 88 kinds of node, from 142 on 15 | Counted in the code. Tests render or play each one. Nobody has listened to them yet |
| Sample generator | New kick, snare, hat, clap and acid bass voices, cleaner mix | In the code. No listening test yet |
| Stereo, bass mono | The middle of the sound stays untouched | In the code |
| Field Pixel repair | Lines that depend only on time or a control no longer read as 0 when they use other functions | 2 of 45 shipped pixel programs were drawing wrongly. The same test passes on the 2.5.1 app and fails on 2.5.0. Older kernels that compiled still compile: checked by comparing the shader text of every pixel kernel in the repo from both versions |
| Waves 1 to 8 | Less work per sample in filters, drives and other effects, and in 2D and 3D drawing | In the code. No numbers kept |
| Waves 9, 10, 12 | Smaller savings in sand, 3D and 2D drawing, compressor, transient shaper and smoke | No clear gain measured |
| Wave 11, 3D passes | All passes of a Render 3D node drawn in one go with anti-aliasing on | 21 to 15 ms, as the engine session reported |
| Wave 14 | Nothing visible: the 2D test suite now finishes | Peak memory from over 14 GB to 5.3 GB |
| Wave 15, Terrain | 25 to 35 % faster | 820 to 575 ms, same result bit for bit. Virtual Mac: 535 to 418 ms |
| Wave 16, Liquid surface | Faster on Windows and Linux | 83 to 50 ms, same mesh. Mac unchanged |
| Wave 17, Sand and Snow | About 1.4 times faster on Windows and Linux | Same result. Liquid about 10 %. Mac unchanged |
| Wave 18, Displacement | Much faster with a picture driving it | 58 to 11 ms. Virtual Mac: 85 to 9 ms |
| Wave 19, first synth | A shorter pause when the first synth is added | 145 to 52 ms, same tables |
| Wave 20, Windows sound | Fading reverb and delay tails no longer slow the processor | Up to 1.7 times cost without it, measured on Linux. Not measured on Windows |
| Wave 21, 3D memory | Less graphics memory for each Render 3D node with passes | About 66 to 100 MB at 1920 x 1080, calculated, not measured |
| Damaged files | A broken 3D model file no longer crashes the app, broken WAV and AIFF files are read safely | The files that broke it are now in the test set |

## Builds

| Commit | What | Build |
|---|---|---|
| `0848ca5c7` | Waves 14 to 21 and the fixes together | run 52710163195, every job passed |
| `bb0705b16` | The same code in `main` | run 52728568449 |
| `3948680d5` | First candidate, not used: the Field repair stopped some older kernels from compiling, found by the agent bench | run 52726565290 |
| `23ffa0ace` | Release candidate 2.5.1 | run 52745229170, Mac tests in run 52761120683, every job passed |

## Why main's Linux build was red

The save and undo test for every node hit its own 40 minute limit. It takes 25 to 36 minutes on most of GitHub's Linux
machines and longer on the slowest ones. The new code finished in 25 and 28 minutes, so it is not slower. The limit is now 60 minutes. The picture and sound references that differ are report only, and differ by
the same amounts in builds from before 2.5.0.

## Not in 2.5.1

| Branch | Why |
|---|---|
| `claude/amazing-hamilton-kxkruw` | Research, kept as its own branch. Its Field Pixel repair is in 2.5.1 |
| `feature/pbr-hyperreal-upgrades` | Its engine part is in `main` since 26 December. Left: 4 blog posts and 18 pages of web visuals, which would go live |
| `ci/mac-checks` | Test tools for the virtual Mac |
| `claude/undo-keeps-everything-kwtqzu` | Replaced by the undo work already in 2.5.0 |
| `claude/project-thread-*` (website), `pkg/brew-winget-docs` | October website text, out of date |
| `motion-track-node` | Marked abandoned in September |
| Pull requests 24 and 56 | From other people, conflict with `main` |
