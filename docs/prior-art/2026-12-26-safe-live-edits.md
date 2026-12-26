# Prior art: edits that cannot hurt a running show

Searched 2026-12-26: two web searches, four pages read by summary, this repo. `OPENED (part)` = fetched and read by summary. Absence in a search is not proof of absence.

| Source | Status | What it shows | What it leaves open |
|---|---|---|---|
| [LivePilot](https://raw.githubusercontent.com/dreamrec/LivePilot/HEAD/README.md), agent tools for Ableton Live | OPENED (part) | The closest: applies a variant, records it, takes it back, "hear before committing"; measures before and after and flags what got worse; a `/perform` mode with "safety constraints" | The try-out happens in the set that is playing. No rates: how often an edit hurts, how often the check catches it |
| [TouchDesigner MCP, perform mode](https://glama.ai/mcp/servers/lucasmaher-hash/touch-designer-mcp/tools/set_perform_mode) | OPENED (part) | A flag that only stops preview captures: "Advisory" | Does not guard edits |
| [Hot swapping in Monolith](https://paulbatchelor.github.io/proj/monolith/wiki/hotswapping) | OPENED (part) | Build the new graph beside the old one, swap on the sound thread, mix the two over a short time | Nothing measured |
| [patches](https://github.com/poetix/patches) | OPENED (part) | Modules keep their state over a reload; only what changed is reset | Nothing measured; says a removal can still glitch |

## Already in Infinite

`propose` checks that an edit is valid before it goes in. `proof.make` measures it. A tail of the old piece can be faded out over a patch change at a beat (`AudioEngine::ArmTail`). None of these is joined up: an edit through the API goes straight into the piece that is playing.

## New here, stated narrowly

Not new: swapping a graph without a click, trying an edit out first, measuring before and after.
Not found: a measured rate of how often an agent's edits hurt a running piece (click, gap, frozen picture, an output that dies), and how much of that a rehearsal beside the show takes away.
