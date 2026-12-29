# Handoff: agent-friendly research, as of 2026-12-26

For the agent that carries this on in a fresh session. Branch `claude/amazing-hamilton-kxkruw` holds everything; nothing is merged to `main`, there is no pull request. Order and reasons: [AGENDA.md](AGENDA.md).

## The job, as the owner set it

- Take the topics below forward, highest first; go on to the next when a topic has a real result. After each: score the list again, add what is missing, end with a few plain lines on what was found.
- Written for agents first, foundational, useful commercially. Every claim needs evidence; say honestly what is new and what is not.
- Question, hypotheses and kill criteria are written before measuring. Held-out data and bars are never changed after being seen.
- Since 26 December: studies worth finishing are brought to paper standard first (`PAPER_READINESS.md`); topics must set Infinite apart, matter in the industry and to the people who use it (`AGENDA.md`).
- Limits: one session, no subagents, test once at the end of each topic, push to a branch only. No release, tag, website change or pull request. No AI attribution in commits, no em dashes. Take routine decisions alone.
- Read first: `AGENTS.md`, `docs/project/DECISIONS.md`, skills `infinite-lifecycle` and `research-standard`.

## New direction, 29 December (replaces the order below)

Passed on from the owner by another session. The three studies (proof of done, same twice, heard and exported) and the order of `AGENDA.md` are **on hold**: what is written stays, nothing of them runs. Instead, in this order:

1. Get the One meaning paper ready to read: close the gaps the cloud can close, check every number and citation against its source, make it clear to someone outside the project, and write steps to repeat the pixel measurement on a Mac graphics card with the released 2.5.0 app, without building. **Do not submit or publish:** the owner sees the final text first; the author line and the note on AI use are the owner's.
2. Find new research areas as deep fundamentals, not checks on our own app: 3D (shading, reflection, materials, shaders, BSDFs, meshes), the audio engine, and the 2D view and tools. For each: the open problem in one plain sentence, closest work with links, what would be new, how to prove it, what could kill it. Rank by: a scientific or mathematical advance, relevant to industry today or felt by users, provable with our means. Drop what is solved.
3. Push the ranked list and show the owner the best two or three of each in everyday words. **Start no new study before the owner picks.**

**State, 29 December:** step 1 is done: `one-meaning/paper/paper.pdf` (third round in it) and `one-meaning/MAC_STEPS.md`. Step 2 and 3 are done: `AREAS_2026-12-29.md`. **Waiting for the owner to pick**, and to read the paper.

**Published, 29 December:** Technical Report 4 is live at `infinitedevices.org/research/one-meaning.html` (merge `793407a67` on `main`, the owner's yes). Its text is `docs/research/one-meaning/web/note.md` on `main` and supersedes `paper/`. Do not delete this branch: the page links commits on it. It says the pixel once-a-frame fault is in 2.5.0 and unreleased fixed: update the page when a release carries `40291b5fb`. **Seen on `main`, not from this merge:** the `Website lint` check has failed on every run since at least 26 December (brand colours: `website/piano/world.js`, `website/search-index.json`).

**Tests, 29 December, at `40291b5fb` and after:** the six Python files under `tests/headless` and `scripts/headless_smoke.sh` passed. Field self-tests: two still expected the answers from before the shared rules and now take the release's version (`FieldTests1.cpp`, `FieldTests2.cpp`, `Expression.cpp` from `1c2a0eb3`: a control refuses a number past `Field::Rule::kMost`), and pass. `FIELDGRAPHENCAPTEST` assertion 5 failed here **and on the released 2.5.0**: its made-up old save lacked `hasFlags`; fixed here (`FrameTests3.cpp`), passes. **For the release session:** take that line. Several graph, device, pin and pixel self-tests print no failure but were stopped by the time limit of 300 or 420 seconds, so they count as not finished.

## Under way again since 27 December, at the owner's word

The hold of 27 December was lifted the same day. Order: proof of done (final run on unseen pieces), same twice (cut-off final run again, whole), heard and exported (cut-off practice run again, lock, final run), then down `AGENDA.md`. Each study is brought to paper standard before a new topic is started. Nothing is submitted or published. Another session does the bug fixes and the next release on `bugfix/research-repairs`, `bugfix/release-2.5.0-prep` and `claude/magical-gates-v3sndq`: leave those branches alone.

## Where it stands

| Topic | State | Next step |
|---|---|---|
| Cheap looking | Closed, written up. Same bits on all 38 steady pieces; main aim (30 s) killed | nothing |
| One meaning | Closed, three rounds (third: vectors and noise, both bars failed), second graphics driver included, full paper draft `one-meaning/paper/paper.pdf` | only gaps from outside: a real graphics card, Metal, a second reader, the owner's name and note on AI use |
| Proof of done, relative goals | Practice done (0 of 193 good edits refused, 98 % of 347 wrong ones caught), **method locked**. No held-out row exists | app of `05ae0d5b`: `ask.py T`, then `ask.py U --jobs 3` (up to 45 minutes a piece), `score.py`, write up |
| Same twice | **Method locked.** Repaired app (`05ae0d5b`) on 36 practice pieces: 33 could be judged, all 33 the same in a second run and after another piece, all 30 measured on a busy machine too | `held_out_before.jsonl` holds 2 rows of a run that was cut off: run it again whole. `play.py held_out --tag before` (app of `fc2b0a21` plus the `everywhere` option), `--tag after` (`05ae0d5b`), `calibration --tag before`; score; write up; then correct the promise in `docs/headless/GUIDE.md` (lines 3 and 412, then `tools/gen-agent-docs.py`) |
| Heard and exported | Registered. `practice_before.jsonl` was cut off at 19 of 38 pieces (app of `0e62b989`): run it again whole. On the first 14 judged, 13 exports were not what was last heard. **Practice only, no evidence yet.** Repairs below | `run.py practice after`, leave out the two pieces with Brain Source (a stand-in for a live input), settle 3.1, lock, `run.py held_out before` and `after`, `score.py held_out after before` |
| Picture and sound in step | Prior art only (`docs/prior-art/2026-12-26-in-step.md`) | register a study |

After these, the order of `AGENDA.md`: old pieces after an update, edits that cannot hurt a running show, flash check. What each study lacks as a paper: `PAPER_READINESS.md`.

**Waits for the owner's word:** running older published releases of Infinite here, to check whether old pieces still sound the same. Without it, build the old tags from source.

**Rules while a study runs:** its app does not change; "quiet" in same twice means no more runs at once than cores.

## Repairs on this branch that a release may want

None of these is on `main`. Each was found by a study.

| What a user met | Commit | Checked |
|---|---|---|
| A menu choice written as a word (`i a.table Vocal`, `i scale natural minor`) was dropped when the app opened the file: another key, another sound, no warning. The command line export read it right. 7 of 922 pieces in the repo have such words | `0e679c3e` | `tests/headless/session/test_heard.py`, fails without it |
| Playing from the start a second time gave another take than the first and than the export: random notes went on where they were, voices and oscillators stood anywhere | `0938da69` | same test, fails without it. The timeline's sound-only export in this commit was read, not measured. Not tried on a Mac, in a DAW or with a real sound card |
| Predictive Notes, "movement" source: every note was as long as what was left of the sound card's buffer | `a402ef8b` | one piece, at 128 and 512 samples and exported. No test yet |
| Whole numbers, menus and switches moved by a cable or a gesture stood still in measurements of a session | `0a01335a` | one piece, by hand |
| Field: the same line meant other things for sound, picture and shape | `8d71c56e` | `tests/headless/field/test_one_meaning.py` and the study |
| Field Pixel: a line that does not depend on the pixel read as 0 for most functions (`fract`, `step`, `noise` and more) and `if` blocks there never ran, with no error. Lens Dirt + Flare drew no flare; `every` in Game of Life did nothing. In 2.5.0 too | `40291b5fb` | same test file, second test; 43 of 45 shipped pixel kernels draw as before, the other two are those |
| The function list (`field.docs`) said vector and noise functions work everywhere; sound has none, controls no vector ones. Words corrected, functions not added | `40291b5fb` | compiled one by one |
| Trails, feedback, Field Pixel, Brain Source, recorded movements carried something over from an earlier run | `8d71c56e`, `dcd20760`, `525352b4` | `tests/headless/session/test_same_twice.py` |

**Tests, exactly:** the five older Python files under `tests/headless` passed during 26 December, the last time on `05ae0d5b` for `test_same_twice`, `test_proof` and `test_session`. `test_heard` passed on `0e679c3e`. The whole smoke check ran before the last three repairs: 270 passed, one ran out of time and passed alone with more time (`tools/determinism-check.py tests/headless/patch_video.inf --times 0,1 --audio-seconds 1 --timeout 2400`). **The branch head has not been through the whole set.** Run all of it before taking anything over.

## Build

Every study names the commit of its app. To resume a run, build that commit in another folder, never the branch head.

```
apt-get update && bash tools/linux/deps-apt.sh
git submodule update --init --depth 1 external/vst3sdk
git -C external/vst3sdk submodule update --init --depth 1 pluginterfaces public.sdk base cmake
CC=clang CXX=clang++ cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --target Infinite -j3
```

If the ONNX Runtime package cannot be downloaded (it could not here), take the version named by `ONNXRUNTIME_DML_VERSION` in `CMakeLists.txt` from the project's GitHub releases (`onnxruntime-linux-x64-<version>.tgz`). Lay it out as `<dir>/build/native/include` (its `include`) and `<dir>/runtimes/linux-x64/native` (the files of its `lib`), and add `-DFETCHCONTENT_SOURCE_DIR_ONNXRUNTIME_LINUX=<dir>`.

## Known and left

- Proof of done counts a transparent background as black, exported pictures show the colour underneath.
- Without a graphics card six of the community pieces cannot be judged in five minutes.
- A session with no window still paints the whole editor on every frame.
- The timeline's sound-only export did not put nodes back to their beginning. Repaired by reading the source, not measured.
- No result depends on files outside the repo. Large raw grids of one meaning are left out and made again by its `run_all.sh`.

## Prompt to continue

> Work on the repo n1m21n/Infinite, branch `claude/amazing-hamilton-kxkruw`. Read `docs/research/HANDOFF.md` first, then the files it names, and carry on the research from the table "Where it stands". Keep to the limits written there. Push to that branch if this session may, otherwise to a new branch made from it, and tell me which.
