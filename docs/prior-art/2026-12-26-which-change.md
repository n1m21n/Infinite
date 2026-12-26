# Prior art: which of several edits caused it

Searched 2026-12-26: web search and arXiv index, this repo. `OPENED (part)` = fetched, abstract and first pages read, by summary. `Seen in search only (do not cite as verified)` = title only. Absence in a search is not proof of absence.

| Source | Status | What it shows | What it leaves open |
|---|---|---|---|
| Zeller and Hildebrandt, delta debugging (ddmin), 2002 | Known method, not opened today | Split the changes, test the halves, shrink to a minimal failing set | Needs a test that says pass or fail; blind to what depends on what |
| C2D2, ISSTA 2024 | OPENED (part) | Dependencies between changes steer the search: 4.6 test runs a bug instead of 6.9 on Defects4J, 16 instead of about 43 on regressions, for 22 more compilations | Program source and compile errors. Dependencies are guessed, not known |
| Probabilistic delta debugging, arXiv 2408.04735, 2506.11614 | Seen in search only (do not cite as verified) | Fewer tests by estimating each change's part | Code |
| failmin (PyPI) | Seen in search only (do not cite as verified) | Minimises failing agent runs | Prompts and logs |

## New here, stated narrowly

Not new: delta debugging, using dependencies to shorten it.
Not found: the same for a piece of sound, picture and 3D, where the cables say exactly which edit can reach which output, and where one measured run shows every node, so the first node that differs already rules most edits out before anything is tried again.
