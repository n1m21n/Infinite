# Prior art: two edits of one live piece that join without a conflict

Written 2026-12-24 for `docs/research/clean-merge`. `OPENED` = page or abstract read. `Seen in search only (do not cite as verified)` = title or search summary only. Absence in a search is not proof of absence.

## Closest work

| Source | Status | Has | Does not have |
|---|---|---|---|
| arXiv 2609.25396, "Passes Alone, Fails Together" (the `stale` benchmark), 2026-09-21 | OPENED (abstract) | The same question for code: patches that pass alone, join as text and fail together. 1 of 834 runs on real Django pairs; 97 % on tasks built to interfere | Code with tests. Nothing that is seen or heard |
| arXiv 2606.15376, CoAgent, v2 2026-12-15 | OPENED (abstract) | Concurrency control for agents on live systems, with repair by the agent and serializable results for ideal agents | A conflict is two calls touching one object, not a result that no longer sounds or looks right |
| arXiv 2608.23740, AgentRoom (NeurIPS 2026) | OPENED (abstract) | Several coding agents in one shared folder; "Coordination, not parallelism or CRDT-merge, is the key design choice" | Files of code |
| arXiv 2604.03551, AgenticFlict | OPENED (abstract) | 27.67 % of agent pull requests conflict as text (107K processed) | Counts text conflicts only |
| Brun, Holmes, Ernst, Notkin, "Proactive detection of collaboration conflicts", 2011 | Seen in search only (do not cite as verified) | The first counts of clean joins that break build or tests | |
| Unity Smart Merge; Simulink three-way merge | Seen in search only (do not cite as verified) | Joining scenes and block diagrams by structure | No check of the result found |
| Ableton "Merging Live Sets" help page | Seen in search only (do not cite as verified) | Dragging tracks from one set into another by hand | No joining of two versions of one set |

## Already in Infinite

`tree.diff`, `moment.*`, `watch` (what changed since and whether a person or an agent did it), `tree.set was:` (refuses to write over a value that moved), `undo` that takes back only an agent's step. There was no way to join two versions of one piece.

## New here, stated narrowly

Not new: three-way joining by structure, the idea that a clean join can be wrong, agents repairing their own conflicts.
Not found: how often it happens in a piece made of sound, picture and 3D, and a check of the joined piece against what both sides asked for.

## Would anyone pay

No evidence was found of anyone paying for this in creative tools. Shared editing itself sells (Figma), and agents sharing a canvas with people is a crowded 2026 pitch (search summaries). **Demand for this exact thing is unproven.**
