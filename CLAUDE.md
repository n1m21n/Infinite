# Infinite

@AGENTS.md

## On the MacBook Pro: write code and research only

Owner rule (2026-12-02). On this 8 GB Mac, sessions only write code and do research.

- **No local builds, benchmarks or test suites.** This includes `scripts/ibuild.py`, `cmake --build`, single-file compiles, self-tests and `tools/ci/preflight.py` without `--fast`.
- **GitHub Actions builds and tests.** Commit on a branch, push the branch (or dispatch the workflow) and read the results there. Pushing a branch for CI does not allow merging or pushing `main`.
- **Quick checks that don't build are fine:** `tools/ci/preflight.py --fast`, the lint scripts in `tools/design/` and similar.
- **This overrides** the local build and test steps in any skill, agent or doc, including `run-infinite-hygiene`, `build-discipline` and `ci-preflight`. Where they say to build or test locally, use CI instead.
