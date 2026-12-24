# Prior art: agents hearing and seeing results cheaply

Written 2026-12-24, before any study. Every paper below was read as an abstract only (`OPENED (abstract)`). Absence in a search is not proof of absence.

| Source | Finding | What it means here |
|---|---|---|
| arXiv 2608.28795, "The reach of a verification tool decides its value" | 1,116 web apps: one boot check removes nearly all launch failures at about 35 % of the cost of a full shell. Screenshots add nothing where a failure can only be measured | A cheap check is worth most when it covers the way the work really fails |
| arXiv 2611.40472, EcoVid | Checking the layout as numbers, with no picture sent to the model: 84 % fewer tokens, 57 % lower cost | Closest to the idea for pictures. Layout only |
| arXiv 2612.08556, GUI-Geass | A small view of the screen plus sharp crops: 40 % fewer tokens, 1.1 points less success | Where to look can be chosen by something cheaper than the model |
| arXiv 2612.16433, "Screenshot or Text Memory" | For look-alike items even the best captions trail the screenshot by about 20 points | Text cannot replace pixels everywhere |
| arXiv 2609.39142, "When Can Text Replace Vision?" | The true structure gives 87 %, seeing the picture under 30 %, on diagrams | An app that has the true structure should give it, not a picture of it |
| arXiv 2610.25344, TOMORI (mixing agent in REAPER) | Measuring the sound succeeded in all 28 cases and gave **no clear overall improvement**, with more tool calls | A warning: giving agents numbers is not enough by itself |
| arXiv 2601.11039, SonicBench | Most audio models are near random on pitch, loudness and place | Listening models cannot yet be trusted with simple facts a meter gives |
| arXiv 2612.38842 | A model that cannot hear, given measured residuals, beats models that listen (p = 0.005) | The strongest support for numbers over listening |

## Already in Infinite

`measure.*`, `why.*`, `picture.strip`, `picture.sound`, `verify`, and now `proof.make`.

## New here, stated narrowly

Not new: numbers instead of pictures, crops, audio measured for an agent.
Not found: for one and the same set of wrong edits across sound, picture and 3D, the smallest answer that still shows the damage.
Whether an agent then acts better needs a model in the loop. That part cannot be measured in this session.
