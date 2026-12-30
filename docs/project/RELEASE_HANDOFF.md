# Release 2.5.1 handoff, 30 Dec 2026

Nothing is published. What went in and what was measured: `docs/release/results-2.5.1.md`. The release needs Naman's yes, then the steps below on the Mac (a cloud session gets a 403 when it
creates a GitHub release).

## Before publishing

| Check | State |
|---|---|
| Version 2.5.1 in `CMakeLists.txt`, above every published release | done |
| Notes: `docs/release/release-notes-2.5.1.md` | done |
| Build green on the release commit | 23ffa0ace9349db3c95a11eda808273c3c54b89b: Windows and Linux in run 52745229170, Mac in run 52761120683 |
| macOS installers built from the same commit | run 52745226460 |
| Website text on branch `website/v2.5.1` | ready, not merged |

## Publish, in order

1. Create the release as a draft:
   `gh release create v2.5.1 --draft --title v2.5.1 --target 23ffa0ace9349db3c95a11eda808273c3c54b89b --notes-file docs/release/release-notes-2.5.1.md -R n1m21n/Infinite`
2. Attach the files on GitHub's side:
   `gh workflow run attach-release-assets.yml -R n1m21n/Infinite -f run_id=52745229170 -f mac_run_id=52745226460 -f tag=v2.5.1`
3. When that run is green, check the draft has the same 10 files as v2.5.0:
   `gh release view v2.5.1 -R n1m21n/Infinite --json assets --jq '.assets[].name'`
4. Open the Mac app from that draft once and render a 3D scene (the Render 3D fix was only seen on a virtual Mac).
5. Publish: `gh release edit v2.5.1 --draft=false --latest -R n1m21n/Infinite`. This also starts the Homebrew update.
6. Merge `website/v2.5.1` into `main` and push. That puts the new version text live.

## Still open, not blocking

- Undo inside Ableton: record notes in Note Capturer, delete the plugin, press undo, press Play.
- Nobody has listened to the new presets or the new sample generator drums yet.
- On Macs with 16 textures the specular map is ignored.
- The website lint is red on `main` (brand colours in a few pages), as before 2.5.0.

## Known noise, not regressions

- The Linux clang job's picture and sound references (`render-check.py`, report only): `render3d`, `voice-spread` and
  `envelope-per-voice` differ by the same amounts in builds from before 2.5.0; the two sounds pass in some runs.
- In a cloud container: SHOWSETTEST, SHOWSAFETYTEST and ARRANGESAMPLEEXPORTTEST need a sound device; SYNTHAUDIT flags
  PaulStretch; COMPAUDIT flags fluid divergence; TEXTMOVETEST, AUDIOPARAMSWEEPTEST (16 Video and VMPC params) and
  VIDEOEXACTTEST (1 seek of 7) fail.
