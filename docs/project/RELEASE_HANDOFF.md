# Release handoff, Dec 27 2026

Where the "merge everything, review the instruments, get main release ready" work stopped, for whoever picks it up.
Check anything that may have moved (main, open pull requests) before relying on it.

## Where things are

| What | State |
|---|---|
| Branch | `claude/release-ready-yjzn3k` |
| Last tested commit | `a5c559e4e`: Build run 51964710238, every job green (Mac, Windows x64 and ARM64, Linux gcc, clang, sanitizers, RealtimeSanitizer, AppImages, distro smoke) |
| This file | the only change after that commit |
| main | `f76c0a851`. Its last Build was on `eaa5f898d`: Mac, both Windows and all Linux jobs green except Linux clang, which failed PATCHFILETEST |
| main since then | three website and blog commits only, no code |

## Already in main

- The physical modelling fixes and their test (`INFINITE_PHYSMODELTEST`); STRINGTEST and PHYSMODELTEST now run in CI.
- The unused `kPi` in MembraneNode.cpp and an uninitialised array in GeometryOpNodes.cpp that stopped the Mac and Linux builds from Dec 25.
- The 8 Membrane translations, 38 Chinese and 31 Japanese characters missing from the bundled fonts, and the glyph check that had stopped running.
- The Metal shader fix after #112 (the shadow catcher called `ptPickLight` without the normal, so no 3D scene rendered on a Mac).

## On the branch, not in main yet

1. **Modulation link on the wrong knob** (`cd1b119d1`). This is the cause of the Linux clang failure. A patch file that
   names controls by key (`mod node highThresh ...`) used a list of controls read off whichever node of that type drew
   first. A node in another state (a Logic Gate with a cable in A) numbers its controls differently, so the next patch
   opened lost or misplaced a link. Bindings by name now wait for their own node. Regression files:
   `tests/headless/keyed/gate_1_fed.inf` and `gate_2_free.inf` (they fail without the fix).
2. **3D part limit 256 to 1,024** (`89aec798f`, from `bugfix/render3d-part-limit`) with a 300 and 1,100 part test.
   No fixed size in the renderer depends on the old number. The model importer still joins a file's smallest parts past
   224, on purpose: saved patches move and colour parts by name and number. Past 1,024 the 3D View says how many objects
   are over the limit; a Render 3D node on its own still says nothing.

Neither was merged because the work was paused, not because a check failed.

## Left out of main

| Branch or pull request | Why |
|---|---|
| `claude/amazing-hamilton-kxkruw` | Research, kept separate at the owner's ask |
| `feature/pbr-hyperreal-upgrades` | Its engine work is in main as #112. The other 18 commits are website posts, patches and embeds, with 46 conflicts; publishing them is the owner's call |
| `motion-track-node` | Its own last commit calls it abandoned |
| `gh-pages` | The old site's separate history |
| #56, #24 | From outside contributors, conflicting, and already answered by the owner |

Every other branch is in main; squash merges were compared change by change.

## Instrument review

Measured offline from rendered notes. Nobody has listened to any of it.

| Instrument | Fixed |
|---|---|
| Piano | Silent with tone at 1. Octaves and unisons at full decay grew louder by themselves |
| String | 168 of 810 bow settings silent at heavier pressure. Soft picks and strikes 20 to 45 dB down above about C6. Level fell as the sample rate rose |
| Clarinet | Tone acted as volume. Soft notes silent. High notes died at tone 0 |
| Sax | Soft notes silent; 4 to 5 dB quieter since Dec 25 |
| Flute | Swelled up by itself after release and never stopped. Low notes up to 69 cents sharp |
| Brass | Two pitches at once on every note. Low notes up to 82 cents sharp |
| Membrane | Notes above C5 20 to 30 dB down. A bend past the band left a stuck voice. Rolls clicked |
| Metallic | Notes started at the top of the block, not on their own sample. Pitch bend ignored. Low notes 14 cents flat at 192 kHz |
| All | A stolen voice clicked |

Electric pianos, aliasing, CPU cost and denormals measured fine.

Open, for the owner's ears (matters of taste, not changed):

- Saved patches will sound different where the list above changed, brass most of all (clean where it growled), then
  clarinet with tone away from 0.5, high strikes and soft picks, and the bow.
- Membrane's low drums are 8 to 10 dB quieter than C4.
- Metallic with drive at 1 peaks to about 1.8, the Wurlitzer to about 1.6 at extreme settings.

## Steps left to release ready

1. Merge main into the branch (website and blog files only, so far) and fast-forward main to it. Every push to main redeploys the
   website as it stands. If main has gained code by then, run Build on the branch first:
   `gh api -X POST repos/n1m21n/infinite/actions/workflows/build.yml/dispatches -f ref=<branch>`. Linux clang takes
   about two and a half hours, Windows about 95 minutes.
2. Watch main's own Build go green.
3. The owner listens to brass, clarinet, string and Membrane, and opens a 3D scene on a Mac. CI compiles the Metal
   shaders but has no GPU to run them, so #112 and the part limit have not been rendered on a Mac from here.
4. Website lint is red on main: brand colours in `website/piano/world.js` and `website/search-index.json`. Website only;
   the owner asked for no website work until he says so.
5. For the release itself: bump `INFINITE_VERSION` (still 2.4.0), write the notes, run the macOS installers workflow, and
   publish from a Mac (creating a release from the cloud gets a 403).

Known noise, not regressions: in a cloud container GPUPOINTSTEST and VIEW2DTEST are too slow in software GL,
GENSAMPLETEST misses its time budget, PREDBINDTEST only exists in debug builds, SHOWSETTEST, SHOWSAFETYTEST and
ARRANGESAMPLEEXPORTTEST need a sound device, and SYNTHAUDIT flags PaulStretch's level spread.
