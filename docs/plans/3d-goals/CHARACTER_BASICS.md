# One character, a few basics, any world

2026-12-23. Replaces "a separate training run for each situation". Training is stopped until the owner has read this.

## 1. Goal

A 3D figure that lives in the scene: it walks on whatever is there, pushes what is light, goes round or leans on what
is heavy, braces in wind and water, falls and gets up. Nobody scripts the meeting. It works because the figure has a
body, feels contact, and knows four basics: **balance, contact, stepping, reaching**.

## 2. What is wrong with today's walker

| Today | Why it does not expand |
|---|---|
| Four sets of numbers: flat, uphill, downhill, stairs | A new kind of ground needs a new run |
| The ground is a formula (one slope, one staircase) | It cannot stand on a real object in the scene |
| The foot lands where a tuned number says | On stairs it hits the edge and falls (after 4.3 s in the last run) |
| Getting up is a posed sequence | Unreliable on hills: 3 of 8 |
| Arms and hands are drawn, not simulated | It cannot touch anything |

More training does not fix these. They are missing senses and missing physics.

## 3. Approach

Physics decides what happens. The figure only chooses where to put its feet and hands, and how hard to push.

| Basic | The idea | Trained? |
|---|---|---|
| Contact | Feet, hands, knees and trunk touch the scene's real objects. Every push goes both ways, so a box moves and the figure feels it | No, physics |
| Balance | One quantity, from position and speed: the point where it would have to step to come to rest. Inside the feet: lean from the ankles and hips. Outside: step there | No, a formula. A few strengths are tuned |
| Stepping | Look at the ground ahead, pick the nearest flat enough spot to the balance point, swing the foot over what is in between | The leg muscles' numbers, **one set for all ground** |
| Reaching | A hand goes to a point and pushes with a chosen force, through elbow and shoulder | A few strengths |

Everything else is those four together:

| Situation | Made from |
|---|---|
| Stairs, rubble, moving floor | Stepping on what it sees |
| Shove, wind, water | Balance; the outside force is simply felt |
| Push a box | Reach and step. The box's weight decides whether it moves |
| Heavy thing in the way | It pushed, nothing moved, so it steps round |
| Fall, then get up | Reach to the ground, bring a foot under, balance |

**No cheating** means: no invisible hand holding it up, no recorded motion, no switch that names the situation, and any
helper that has to stay is written in section 7.

## 4. Steps and what each costs the Mac

One heavy job at a time: a build, a training run or a render, never two. Training uses 2 of the 8 cores, at most 10
minutes a run, started by hand, nothing queued behind it.

| Step | Build | Training | Memory |
|---|---|---|---|
| 1 | Ground from the scene: height and tilt under any point, from the real objects | none | under 50 MB for the scene's shapes |
| 2 | Foot placement that looks ahead, balance point | none | under 1 MB |
| 3 | One set of leg numbers for all ground | 3 to 5 short runs on mixed random ground | about 2 MB a run (measured today) |
| 4 | Two-way contact with Rigid Bodies, wind and water | none | under 10 MB |
| 5 | Arms as real bones; reach, push, lean | 1 or 2 short runs | about 3 MB a run |
| 6 | Getting up from reach, step and balance | 1 or 2 short runs | about 3 MB a run |
| 7 | Curiosity: goes to what is near and new, tries it, moves on | none | under 1 MB |

A build is the heaviest item: about 2 to 3 GB while it runs.

### Where it stands (2026-12-23)

Step 1 is built: the Walker has a **ground** input. Any shape or terrain wired there is cut into a small height map
around the feet (5 m wide, 3.5 cm cells, under 100 KB) and the feet press on that. The sole also tilts sideways under
the ankle, which it could not do before.

Six starts each, 12 seconds, no training, the leg numbers tuned on flat ground:

| Ground | Still standing | Falls after (mean) |
|---|---|---|
| Flat | 6 of 6 | - |
| Flat, then 6 degrees up | 3 of 6 | 10.5 s |
| 4 degrees to the side | 1 of 6 | 9.2 s |
| Rolling, 5 cm | 1 of 6 | 7.0 s |
| Kerbs, 8 cm | 0 of 6 | 4.1 s |
| Rubble, 6 cm | 0 of 6 | 3.9 s |
| Stairs, 5 / 10 / 15 cm | 0 of 6 | 3.5 / 2.6 / 1.7 s |

Step 2 was tried three ways and taken out again, because none of them helped: aiming the foot at the nearest flat
spot, folding the leg higher over an edge, and leaning against slow drift. The legs' reflexes were tuned for one kind
of ground and any push on top of them upsets the balance they found. So step 3 comes first: tune one set of numbers
with varied ground underfoot, then add looking ahead as an input to that tuning and not as a correction on top.

Step 4 is built for boxes: Rigid Bodies has a **walker** input, and pushes go both ways. A 4 kg box is kicked ahead for
metres. A 300 kg box does not move: the figure bumps it, stumbles, and is stood back at its start. It does not yet
walk round it (steps 5 and 7). Wind and water do not touch the figure yet.

## 5. Risks

| Risk | What happens then |
|---|---|
| One set of numbers walks less nicely than the tuned flat walk | Keep the flat walk as the starting point and as the default for old patches |
| Stairs still fail after step 2 | The fault is then in the leg's reach or strength, and is measured there, not trained around |
| Arms make balance harder | Arms hang loose until step 5 passes standing and walking |
| Getting up stays unreliable | The posed version remains, named as posed |

## 6. Proof

One world it was never tuned on: uneven ground, stairs, a light box, a heavy box, wind, a moving floor. One set of
numbers. A clip, and a count of falls out of 20 starts.

## 7. Decisions

- Agent: walking speeds and moods already found (0.6 to 1.65 m/s, slumped, proud) are in the app. Asked for any speed in between, 212 of 215 tries stay up for 20 seconds on flat ground; a mood fades out away from the speed it was tuned at.
- Agent: running, and the queue of running and stairs-only training, are dropped until step 3 passes.
- Helpers in use today: getting up is posed; with nothing wired the ground is a formula; hands and arms are drawn.
