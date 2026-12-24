# Prior art: proof of done (checking an agent's edit across sound, picture and 3D)

Written 2026-12-24 for `docs/research/proof-of-done`. `OPENED` = page, abstract or passages read. `Seen in search only (do not cite as verified)` = title or search summary only. Absence in a search is not proof of absence.

## Closest work

| Source | Status | Has | Does not have |
|---|---|---|---|
| StraySpark Unity MCP Server, "Verify AI changes in the Unity editor", 2026-10-21 (sold product, vendor's own claims) | OPENED | A receipt per edit: before/after values read back, new console errors, one undo step, a no-change verdict | Says itself: "A correct value on the wrong object reads back as" a pass, and the receipt does not prove behaviour. Reads values, not the resulting sound or picture |
| StraySpark, "Verification beats vision", 2026-09-14 | OPENED | Deterministic pass/fail scene checks for Blender, headless | Checks the caller lists; no search for damage elsewhere |
| LivePilot, github.com/dreamrec/livepilot v1.31.1 | OPENED (README) | Captures sound before and after in Ableton Live; `listen_ab` | Sound only; no receipt another agent re-runs described |
| arXiv 2611.10063, "Done Is Not Correct" (CAD) | OPENED (abstract) | Agents claimed done on 98 % of attempts and were silently wrong on 14.1 %; measure-then-claim cut it to 3.2 % | One domain; checks the spec, not collateral damage to an existing piece |
| arXiv 2612.32764, "Agentic Verification for Faithful Image Editing" | OPENED (passages) | Recipe fixed before seeing the edit; must fail on the unedited image; checks unintended changes | Still pictures; needs a model to write and tools to run the recipe |
| arXiv 2610.04381, VeriEdit-Bench | OPENED (abstract) | Deterministic scoring of fidelity, preservation, localization, magnitude | Benchmark with known answers, not a check on open work |
| arXiv 2609.14899 (3D edits), 2609.04253 and 2607.24821 (audio-video edits) | OPENED (abstracts) | "Change this, keep the rest" as a measured property | Benchmarks for generative models |
| arXiv 2607.14890 Proof-or-Stop, 2611.23335 Truthgate, 2610.39109 PCM, 2606.04193 Notarized Agents, 2609.35659 Tracekit, 2603.10060 Tool Receipts | OPENED (abstracts) | Evidence gates, host re-runs, signed logs and receipts for agent actions | Code and tool calls. A signature shows who said it, not that the picture or sound is right |
| arXiv 2607.16200 agrepl; determs 0.1.0 | OPENED (summaries) | Deterministic replay of agent runs or decisions | Replays the decision, not a judgement of a creative result |
| TD MCP `build_and_verify` (TouchDesigner) | Seen in search only (do not cite as verified) | Black/flat picture check after building | |
| draft-stone-vcap-02 (individual IETF draft) | OPENED (summary) | A payment protocol with a slot for an independent verification engine | No engine for sound, picture or 3D found |

## Already in Infinite

`verify`, `check.add` (checks saved with a patch), `measure.*`, `why.*`, `tree.diff`, `moment.keep`. All look only at what the caller names, only after the edit.

## New here, stated narrowly

Not new: receipts, before/after checks, re-running, "keep the rest" scoring, black/flat checks.
Not found together in any one tool: (1) one deterministic engine measuring sound, picture and 3D of the same piece, (2) the area an edit may affect worked out from the piece's own graph, with everything else measured for change, (3) goals that must fail before and pass after, (4) a receipt that holds both versions, so a stranger re-runs it instead of believing a signature.

## Would anyone pay

| Evidence | Reading |
|---|---|
| StraySpark sells receipts for agent edits in Unity | One vendor thinks buyers care. No sales figures found |
| Three public bug reports of "success" with nothing changed, in three Unity MCP servers (quoted by StraySpark; trackers not opened) | The problem is real in creative tools |
| Agent testing startups raised money in 2026: Patronus 50 M$, Coval 28 M$, e2e 8 M$, Lemma 2.3 M$ (search summaries of press) | Investors pay for checking agents in code, voice and business work. None is creative work |
| Sonar 2026 survey: 96 % do not fully trust AI code, 48 % always check (vendor survey, search summary) | Code only |
| Broadcast QC products (Vidchecker, Baton) are sold today (search summary) | Studios already pay for automatic checks of finished sound and picture files, against delivery specs, not against an edit request |

Not found: any studio or agency saying it would pay for a check of agent edits to sound, picture and 3D together. **Demand for this exact thing is unproven.**
