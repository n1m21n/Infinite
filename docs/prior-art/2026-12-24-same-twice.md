# Prior art: does the same piece play the same twice

Searched 2026-12-24: arXiv index, web, this repo. Abstracts and search extracts were read, not full papers or source code.

## What exists

| Source | What it shows | What it leaves open |
|---|---|---|
| [vst-bench-ml, arXiv 2610.20465](https://arxiv.org/abs/2610.20465) | audio plugins rendered twice in fresh processes, eight output hashes the same, evidence sealed in a manifest | one test plugin, sound only, the author says it does not establish portability |
| [arXiv 2408.05148](https://arxiv.org/abs/2408.05148) | parallel float sums vary from run to run; cost of deterministic versions | number crunching, not media |
| [SamePath, arXiv 2612.11575](https://arxiv.org/abs/2612.11575), [arXiv 2609.25624](https://arxiv.org/abs/2609.25624), [arXiv 2511.17826](https://arxiv.org/abs/2511.17826) | a whole 2025-26 line of work makes language models give the same bits on different GPUs, and gives verification as a reason | the same question for pictures, 3D and sound tools |
| [TAO, arXiv 2510.16028](https://arxiv.org/abs/2510.16028) | accept results inside a measured tolerance instead of equal bits | neural networks only |
| [arXiv 2410.09172](https://arxiv.org/abs/2410.09172) | the same GPU program differs between NVIDIA and AMD | small numeric tests |
| [Replayable portrait studio, arXiv 2611.08994](https://arxiv.org/abs/2611.08994) | one drawing recompiled four times, the same bytes, one machine | one study |

## Evidence that people are hurt by it

- Music: [Sound On Sound](https://www.soundonsound.com/sound-advice/q-why-arent-my-rendered-and-live-plugin-sounds-nulling?amp) and threads at [KVR](https://www.kvraudio.com/forum/viewtopic.php?p=5493407), [Ableton](https://forum.ableton.com/viewtopic.php?p=1711459) and [Image-Line](https://forum.image-line.com/viewtopic.php?p=1966986): exports of one project differ because modulation starts anywhere in its cycle.
- 3D: [Maxon support](https://support.maxon.net/hc/en-us/articles/1500006438241-Why-does-my-dynamics-and-or-MoGraph-simulation-appear-to-stutter-or-look-jittery-when-using-Team-Render) tells farm users to cache simulations; [Blender 113443](https://projects.blender.org/blender/blender/issues/113443) is a simulation that renders unstably without its cache.
- Live visuals (added 2026-12-26): a [Notch user](https://forum.notch.one/t/request-determinism-monitor-toggler/2948) asked in 2023 for a panel that shows and switches what keeps a project from running the same way every time, after a stalled export could not be taken up again and had to start over. Notch staff answered that some nodes had been reworked for it and that a dropped frame can still cause drift.
- These are complaints and support pages. No figure for what it costs anyone was found, and nobody was found saying they would pay for a fix.

## In this repo

- `docs/engine/determinism-audit.md` (R504, R516): a text search for clocks and random numbers, and two renders of five fixtures, identical. Sound across processes only.
- `docs/headless/GUIDE.md` section 9 tells users the output is deterministic, with one exception (Field Notes with a modulation cable).
- The proof-of-done study met a counterexample: Shape Resonator works out its sound in the background, and a reading taken too early was different. A text search for clocks cannot find that, and neither can rendering twice on a quiet machine.

## What would be new

Not the question, and not hashing outputs. What was not found: the same measurement over a whole set of pieces with sound, picture and 3D together, under conditions an agent or a render farm really has (a process that already played something else, a machine that is busy), with the usual render-it-twice test scored against them.
