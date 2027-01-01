---
title: "Proof of Done: headless session harness and verification framing"
slug: "proof-of-done"
status: "phase-0-framing"
owner: "namansoni"
date: "2026-12-29"
prior_art: "docs/research/one-meaning/README.md"
commit_sha: "pending-measurement"
---

# Proof of Done (framing & shared headless session harness)

This folder currently holds the shared headless RPC session helper (`scripts/session.py`) used by `docs/research/one-meaning` to run isolated headless Infinite instances (`--edit --serve`) over local sockets without colliding with interactive sessions. The standalone Proof-of-Done study itself is in `phase-0-framing`; no standalone experiments have been run yet.

## 1. Problem

Automated experiments that drive Infinite headless need deterministic, isolated sessions that do not attach to an already-open user window and do not truncate large JSON-RPC payloads. `scripts/session.py` provides that harness while the full verification study is being framed.

## 2. Hypotheses and Kill Criteria

*(Pre-registration pending; no experiments have been run in this folder.)*

- **H1 (planned):** Automated evidence checks (`verify` / `measure.*`) catch regressions with zero false passes on a held-out patch corpus.
- **Kill criterion (planned):** Any false pass on a known-broken held-out patch after rig-bug triage.

## 3. Threats to Validity and Caveats

- **Internal validity:** No standalone study data exists yet; `scripts/session.py` is currently exercised only via `docs/research/one-meaning`.
- **External validity:** Local socket RPC behavior on macOS may differ from headless Linux (EGL/Xvfb) and Windows sessions.
- **Construct validity:** Harness stability does not by itself validate end-to-end verification metrics; those require pre-registration and held-out evaluation.
