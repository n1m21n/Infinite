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

Naman said yes to publishing on 30 December: the GitHub release with its files, the Homebrew update it starts, and the
website version text. Not npm, other stores, blog or social posts. The cloud session tried step 1 once and GitHub's
proxy refused it (403), so this runs on the Mac, from an up to date `main`. Nothing is built on the Mac.

1. Create the draft:
   `gh release create v2.5.1 --draft --title v2.5.1 --target 23ffa0ace9349db3c95a11eda808273c3c54b89b --notes-file docs/release/release-notes-2.5.1.md -R n1m21n/Infinite`
2. Attach the files on GitHub's side, then wait until that run is green:
   `gh workflow run attach-release-assets.yml -R n1m21n/Infinite -f run_id=52745229170 -f mac_run_id=52745226460 -f tag=v2.5.1`
   `gh run watch -R n1m21n/Infinite $(gh run list -R n1m21n/Infinite -w attach-release-assets.yml -L 1 --json databaseId --jq '.[0].databaseId')`
3. The draft must have 10 files: Infinite.dmg, Infinite.pkg, Infinite-windows-x64.zip, Infinite-windows-ARM64.zip,
   Infinite-Setup-windows-x64.exe, Infinite-Setup-windows-ARM64.exe, Infinite-x86_64.AppImage, Infinite-aarch64.AppImage,
   Infinite-linux-x86_64.tar.gz, Infinite-linux-aarch64.tar.gz.
   `gh release view v2.5.1 -R n1m21n/Infinite --json assets --jq '.assets[].name'`
4. Download Infinite.dmg from the draft, open the app and add a Render 3D node with a shape. If it draws nothing, stop.
5. Publish, which also starts the Homebrew update: `gh release edit v2.5.1 --draft=false --latest -R n1m21n/Infinite`
6. Only then put the version text live: `git merge --no-ff origin/website/v2.5.1 && git push origin main`. If the day is no
   longer 30 December, change the date in `tools/website/releases.json` and run `python3 tools/website/gen_releases.py`.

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
