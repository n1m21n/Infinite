# Handoff: agent-friendly research, as of 2026-12-26

For the agent that carries this on in a fresh session. Branch `claude/amazing-hamilton-kxkruw` holds everything; nothing is merged to `main`, there is no pull request. Order and reasons: [AGENDA.md](AGENDA.md).

## The job, as the owner set it

- Take the topics below forward, highest first; go on to the next when a topic has a real result. After each: score the list again, add what is missing, end with a few plain lines on what was found.
- Written for agents first, foundational, useful commercially. Every claim needs evidence; say honestly what is new and what is not.
- Question, hypotheses and kill criteria are written before measuring. Held-out data and bars are never changed after being seen.
- Limits: one session, no subagents, test once at the end of each topic, push to a branch only. No release, tag, website change or pull request. No AI attribution in commits, no em dashes. Take routine decisions alone.
- Read first: `AGENTS.md`, `docs/project/DECISIONS.md`, skills `infinite-lifecycle` and `research-standard`.

## Where it stands now (26 December, second machine)

**`src/` is no longer the app of the cheap-looking run.** That run uses the app of `853e99b5`. To resume it on a new machine, build that commit in another folder.

| Topic | State | Next |
|---|---|---|
| Cheap looking | The bits of the second machine match the first (`templates/3d`, `effects`, `field`, `source`, all ways). `all again` is running, rows go to `held_out.jsonl` | When it is done: `score.py held_out`, write up |
| Relative goals (the weak spots of proof of done) | `proof.make` takes `"is": "more"` and `"less"`. Registered, practice done once, least step raised to 1 dB | Practice again on the new build, lock, then held-out T and U |
| Same twice | Sets and limit settled before the first row. Causes found on practice pieces and repaired in the engine. No row yet | Measure `before` with the app of `fc2b0a21` plus `everywhere`, then `after` |
| One meaning (one language) | Registered. Practice and held-out lines run on the old app. Repair written (`src/core/field/FieldRules.h`) | Build, run `measure.py ... after`, score |
| End-of-topic tests | Not run yet on the new engine | `test_proof.py`, `test_session.py`, `test_unseen.py`, `test_same_twice.py`, `headless_smoke.sh`; write `docs/api/commands.json` again |

## State of each topic

| Topic | State | Where |
|---|---|---|
| Proof of done | Closed, `validated`. 99.0 % of planted wrong edits caught, 18.9 % of good edits rejected (limit 10 %, so H2 is killed). User-made pieces: inconclusive, 2 of 20 judged | `proof-of-done/` |
| Agents and people editing one live piece | Closed, `validated`. Real in practice (7 of 7 repeat), no rate established held-out. The check has 13.5 % false alarms and repair fails (H4, H5 killed) | `clean-merge/` |
| Agents hearing and seeing cheaply | **Half measured, see below** | `cheap-looking/` |
| The same piece plays the same twice | Registered, scripts written, no rows | `same-twice/` |
| One language, safe live edits, reverbs, blame, flicker-free, impossible requests | Not started (`flicker-free-pixels/` is an earlier study) | `AGENDA.md` |

## Cheap looking: exactly where it stands

- `data/calibration*`: complete. 20 of 20 steady practice patches bit-identical, median speed-up 11.9 on the 9 slow ones.
- `data/held_out.jsonl`, 44 patches, three runs each:

| Run | Finished | Left |
|---|---|---|
| `seen` (new way) | 44 of 44 | 0 |
| `all` (old way) | 43 of 44; `blue-cube` went over the 60 minute cap and is recorded as such | 0 |
| `all again` (old way, second process) | 0 | 43 (`blue-cube` is skipped by rule) |

- **Without `all again` nothing can be said about H1:** a patch counts only if the old way agrees with itself.
- No score file is saved, because it would be partial. **Provisional** numbers from the finished rows, not results:

| | Provisional | Bar | Kill |
|---|---|---|---|
| H1 same bits | not judged. New and old differ on 5: `spectrum-slide`, `limited-stretch`, `glitch-feedback`, `pads-75-bpm`, `stretched-blend`. If one of them proves steady, look for the cause: a wrong declaration kills H1 | all steady patches same | one differs by our fault |
| H2 median speed-up, 16 slow patches | 4.5x (1.1 to 7.5) | 5x | under 2x |
| H3 checked in 30 s | 65.9 % against 63.6 % | 80 % | under 10 points gained, so heading for **killed** |
| H4 slower by 10 % and 0.5 s | 2 of 44 (`shifted-blend`, `lens-spectral`, 10 to 11 %) | none | over 10 % |

The times do not depend on `all again`; `score.py` uses that run only to decide whether a patch is steady.

### Build

The held-out app is the source of commit `30f43050`; `853e99b5` is the last commit that builds the same app.

```
apt-get update && bash tools/linux/deps-apt.sh
git submodule update --init --depth 1 external/vst3sdk
git -C external/vst3sdk submodule update --init --depth 1 pluginterfaces public.sdk base cmake
CC=clang CXX=clang++ cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --target Infinite -j3
```

If the ONNX Runtime package cannot be downloaded (it could not here), take the version named by `ONNXRUNTIME_DML_VERSION` in `CMakeLists.txt` from the project's GitHub releases (`onnxruntime-linux-x64-<version>.tgz`). Lay it out as `<dir>/build/native/include` (its `include`) and `<dir>/runtimes/linux-x64/native` (the files of its `lib`), and add `-DFETCHCONTENT_SOURCE_DIR_ONNXRUNTIME_LINUX=<dir>`.

### Machine it was timed on

Cloud container, Ubuntu 24.04, 4 cores (Intel Xeon 2.30 GHz, AVX-512), 16 GB, no graphics card: Mesa llvmpipe 25.2.8. 3 patches at once (`--jobs 3`), `LP_NUM_THREADS=1`. Nothing else heavy running.

### First, on a new machine: do the bits match?

Another processor or Mesa version can draw slightly different bits. Then `all again` would disagree with `all` for that reason alone, and steady patches would be thrown out wrongly. Try light patches in a separate file first (a few minutes):

```
export INFINITE_BIN=$PWD/build-linux/Infinite LP_NUM_THREADS=1
for p in templates/3d.inf templates/field.inf templates/effects.inf templates/source.inf; do
  xvfb-run -a python3 docs/research/cheap-looking/scripts/look.py calibration --only $p --out /tmp/new-$(basename $p).jsonl; done
python3 - <<'P'
import glob, json
old = {(r["patch"], r["way"]): r.get("measured") for r in map(json.loads, open("docs/research/cheap-looking/data/calibration.jsonl"))}
for f in glob.glob("/tmp/new-*.jsonl"):
    for r in map(json.loads, open(f)):
        print(r["patch"], r["way"], "match" if r.get("measured") == old[(r["patch"], r["way"])] else "DIFFERENT", r.get("error", ""))
P
```

- **All match:** resume with the command below.
- **Any different:** do not resume into `held_out.jsonl`. Keep it as `held_out_first_machine.jsonl`, run the whole set again without `--resume` on the new machine, and say so in README 3.2. On a machine like this one that took about 5 hours for `seen` and `all` together, plus `all again`.

### Resume

```
INFINITE_BIN=$PWD/build-linux/Infinite LP_NUM_THREADS=1 xvfb-run -a python3 docs/research/cheap-looking/scripts/look.py held_out --jobs 3 --resume
```

The 43 runs left add up to about 18,450 s of the old way, so at least 1.7 hours with 3 at once. Finished rows are kept; a run cut off halfway starts again. Commit `held_out.jsonl` as it grows.

## Pending, in order

1. Finish `all again`, then `score.py held_out`. Judge against README 3 as registered.
2. Write up cheap looking: README 4 and 5, `ARTIFACT.md`, a `run_all.sh`, front matter with status and commit, provenance (`python3 docs/research/proof-of-done/scripts/provenance.py <sha> cheap-looking`), then `python3 tools/research/research_lint.py docs/research/cheap-looking`. The lint fails today only because `provenance.json` is missing.
3. End-of-topic tests: `tests/headless/proof/test_proof.py`, `tests/headless/session/test_session.py`, then `scripts/headless_smoke.sh`. **None of these has been run since the engine change.** Only `tests/headless/session/test_unseen.py` has, and it passes.
4. Score `AGENDA.md` again. Worth weighing: the rejected good edits and the missing evidence on user-made pieces from proof of done matter more for the product than a new topic.
5. Same twice (`same-twice/README.md`). Its "before" is the engine before any fix; say that it now includes the cheap-looking change. Causes already seen:
   - Brain Source runs on the wall clock in offline runs (`BrainSourceNode::WorkerLoop`).
   - An offline run does not clear nodes that keep history, such as Trails (seen on `compositing`).
   - Field Pixel: the first `dt` after a jump back in time spans the jump, and `frame` is a counter that never restarts.
   - `spectrum-slide` differs by about 3 dB between openings, cause unknown.
   - `docs/headless/GUIDE.md` (copy in `src/core/AgentDocs.h`) promises more sameness than there is.
6. Then: one language, safe live edits, reverbs, blame, flicker-free, impossible requests.

Lead not followed: a session with no window still paints the whole editor on every frame.

## Not in the repo

Only throwaway debugging files and logs stayed behind. The one worth keeping is now `cheap-looking/scripts/where.py` (shows where a slow check spends its time). No result depends on the rest.

## Prompt to continue

> Work on the repo n1m21n/Infinite, branch `claude/amazing-hamilton-kxkruw`. Read `docs/research/HANDOFF.md` first, then the files it names, and carry on the research from "Pending, in order", starting with step 1. Keep to the limits written there. Do the check under "do the bits match?" before resuming the held-out run. Push to that branch if this session may, otherwise to a new branch made from it, and tell me which.
