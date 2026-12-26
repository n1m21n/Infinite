# Handoff: agent-friendly research, as of 2026-12-26

For the agent that carries this on in a fresh session. Branch `claude/amazing-hamilton-kxkruw` holds everything; nothing is merged to `main`, there is no pull request. Order and reasons: [AGENDA.md](AGENDA.md).

## The job, as the owner set it

- Take the topics below forward, highest first; go on to the next when a topic has a real result. After each: score the list again, add what is missing, end with a few plain lines on what was found.
- Written for agents first, foundational, useful commercially. Every claim needs evidence; say honestly what is new and what is not.
- Question, hypotheses and kill criteria are written before measuring. Held-out data and bars are never changed after being seen.
- Since 26 December: studies worth finishing are brought to paper standard first (`PAPER_READINESS.md`); topics must set Infinite apart, matter in the industry and to the people who use it (`AGENDA.md`).
- Limits: one session, no subagents, test once at the end of each topic, push to a branch only. No release, tag, website change or pull request. No AI attribution in commits, no em dashes. Take routine decisions alone.
- Read first: `AGENTS.md`, `docs/project/DECISIONS.md`, skills `infinite-lifecycle` and `research-standard`.

## Where it stands now (26 December, evening)

| Topic | State | Next |
|---|---|---|
| Cheap looking | Closed, written up. Same bits on all 38 steady pieces; main aim (30 s) killed | nothing |
| One meaning | Closed, two rounds, full paper draft `one-meaning/paper/paper.pdf` | only gaps from outside: a real graphics card, Metal, a second reader, the owner's name and note on AI use |
| Proof of done, relative goals | Practice done (0 of 193 good edits refused, 98 % of wrong ones caught), **method locked** | held-out: `ask.py T --jobs 1..3`, then `ask.py U --jobs 3`, app of `05ae0d5b`; then `score.py`, write up |
| Same twice | **Method locked.** Practice pieces play on the repaired app (`05ae0d5b`), all the same so far | `play.py held_out --tag before` (app of `fc2b0a21` plus `everywhere`), `--tag after` (app of `05ae0d5b`), `calibration --tag before`; score; causes; write up; correct the promise in `docs/headless/GUIDE.md` (lines 3 and 412, then `tools/gen-agent-docs.py`) |
| Heard and exported (agenda 1, second half) | Registered, 38 practice pieces running on the unrepaired app (`0e62b989`). Repair written: play from the start starts over (`src/app/graph/StartOver.h`, `AudioTopology.cpp`) | `run.py practice after`, settle 3.1, lock, `run.py held_out before` and `after`, `score.py held_out after before` |
| End-of-topic tests | All pass on `05ae0d5b`: five Python files, 271 smoke checks. The 40-node check needs up to 15 minutes a run without a graphics card, so run it alone: `tools/determinism-check.py tests/headless/patch_video.inf --times 0,1 --audio-seconds 1 --timeout 2400` | again at the end, after the start-over repair |

After these, the order of `AGENDA.md`: picture and sound in step, old pieces after an update, edits that cannot hurt a running show, flash check.

**Waits for the owner's word:** running older published releases of Infinite here, to check whether old pieces still sound the same. Without it, build the old tags from source.

**Rules while a study runs:** its app does not change; "quiet" in same twice means no more runs at once than cores, so nothing heavy beside it.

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

> Work on the repo n1m21n/Infinite, branch `claude/amazing-hamilton-kxkruw`. Read `docs/research/HANDOFF.md` first, then the files it names, and carry on the research from the table "Where it stands now". Keep to the limits written there. Push to that branch if this session may, otherwise to a new branch made from it, and tell me which.
