# Brain to art: first no-headset experiment (Dec 15, 2026)

Experiment only. Nothing here is wired into the app.

Two pieces from the plan "Brain to art nodes for Infinite":

- **Brain Model (classic)** `bm.py`: relative log band power (delta, theta, alpha, beta, gamma) per sensor over the last 2 s, from the raw 4-sensor stream. 20 numbers, updated at the engine's frame rate (every 12 samples).
- **Translator** `exp.py` `Translator`: Brain Sculpt's own rule (Gaussian blend of taught examples with a ridge pull), on any embedding, driving 4 picture settings (hue, softness, speed, density).

Compared against today's Brain Sculpt input (6 values: arousal, valence, entropy, coherence, brow, jaw).

## Results

Simulated brain (SyntheticCortex, 4 moods, teach on one session, test on another seed and order):

| Examples per mood | Today (6 values) | New Brain Model | Time to follow a switch (today / new) |
| --- | --- | --- | --- |
| 1 | 61% | 92% | 6.5 s / 1.3 s |
| 3 | 78% | 98% | 3.4 s / 1.3 s |
| 10 | 86% | 99% | 1.2 s / 1.2 s |

Real people: OpenNeuro ds004148 (CC0), 6 people, the exact Muse positions AF7 AF8 TP9 TP10 re-referenced to Fpz, eyes open / eyes closed / mental maths, 5 min each. Teach on the first half, test on the second half, same person:

| Examples per state | Today: eyes | New: eyes | Today: 3 states | New: 3 states |
| --- | --- | --- | --- | --- |
| 3 | 61% | 70% | 49% | 61% |
| 10 | 61% | 71% | 51% | 63% |

Chance is 50% (eyes) and 33% (3 states). New wins for 5 of 6 people; person 04 is worse. Each state is a separate recording, so part of the gain may come from telling recordings apart rather than states.

UCI eye-state (Emotiv, 1 person, 117 s): no method beats chance with few examples; even fully trained, the best held-out AUC is 0.63.

Image pin as an embedding (adaptive z) fails (about chance): its running normalisation recentres after each switch.

## Run

```
I=<repo>; g++ -std=c++20 -O2 -w -I$I/src -o dump dump.cpp $I/src/core/bci/{BciDspEngine,BciTypes,SyntheticCortex}.cpp
./dump syn 1 A.bin 0:45 1:45 2:45 3:45; ./dump syn 7 B.bin 1:45 0:45 3:45 2:45
python3 -I fetch_ds004148.py ../ds 01 02 03 04 05 06   # ~13 MB kept, 660 MB streamed
python3 real.py    # real people
python3 exp.py     # simulated moods (expects A/B/E .bin and *_bm.npy, see script)
python3 render.py  # 56 s visual driven by the brain
```

## Round 2 (Dec 15, 2026)

**Catch check, different day** (`cross.py`): teach on day 1's recordings, test on day 2's recordings of the same 6 people (ds004148 session 2). Different recordings, so telling recordings apart cannot help.

| Examples per state | Today: eyes | New: eyes | Today: 3 states | New: 3 states |
| --- | --- | --- | --- | --- |
| 3 | 59% | 74% | 44% | 56% |
| 10 | 58% | 77% | 47% | 59% |

New wins for 5 of 6 people (person 04 again worse).

**Imagined emotions** (`emo.py`, OpenNeuro ds003004 "Imagined Emotion Study", CC0, eyes closed throughout, 15 emotions and relaxing breaks inside one 75 min recording; channels nearest AF7 AF8 TP9 TP10 within 2 to 16 degrees, re-referenced to a forehead channel at Fpz). Taught 3 moments per block, tested on blocks never taught, 6 people:

| Test | Today | New | Chance |
| --- | --- | --- | --- |
| Positive vs negative feeling, on unseen emotions | 54% | 55% | 50% |
| Imagining a feeling vs relaxing, on unseen blocks | 52% | 61% (best person 84%) | 50% |

The best person's signal is mostly 30 to 45 Hz at the forehead, which points to face muscle tension during strong feeling, not only brain activity.

## Round 3 (Dec 15, 2026): offbeat ideas

**Frequency tagging** (`ssvep.py`, `ssvep_aux.py`, `ssaep.py`). Each art layer or instrument pulses at its own rate and the brain echoes it. Real Muse recordings from NeuroTechX eeg-notebooks (BSD-3).

| Test | Sensors | No training | 5 taught trials | People |
| --- | --- | --- | --- | --- |
| Which flicker is on screen (20 vs 30 Hz), 1 s | Muse's own 4 | 52% | 56% (67% best) | 3 |
| Same, 1 s | 1 extra back-of-head sensor (AUX) | 79% | 89% | 1 (others had no AUX signal) |
| Which tone is playing (40 vs 45 Hz wobble), 2 s | Muse's own 4 | 84% | 84% | 1 |
| Same, 2 s | TP9 alone | 86% | | 1 |

Caveats: one person for the strong results; the tone result could partly be electrical leak from earphones near TP9/TP10; these test which stimulus is on, not which of two the person chooses to attend to (untested).

**Quick re-teach at the start of a day** (`adapt.py`): adding 1 fresh moment per state to day 1's teaching moves day 2 from 75% to 75% (eyes) and 55% to 59% (3 states). Day 1's teaching already carries over.

Heartbeat idea dropped: Brain Source already reads the Muse pulse sensor (heart_pulse pin).

## Round 4: choose with your brain's "that one" reaction (real Muse data, NeuroTechX eeg-notebooks, BSD-3)

| Test | Script | Result |
|---|---|---|
| Odd note reaction (auditory P300), 1 person, own teaching | p300.py | choice right 63% after 1 note, 76% after 5, 80% after 8 |
| Odd picture reaction (visual P300), 4 people, own teaching | erp.py visual | person 1: 76% / 93% / 96% after 1 / 5 / 8; people 2, 3, 5: 50-57% |
| Same, no teaching (model from other people) | erp.py visual | about chance for everyone; reaction shape differs between people |
| Brain search: find an imagined target among 256 candidates (4 rounds of 4) | search.py | person 1 visual: found 80% of the time in about 96 s; others near 0 |
| Zero-teaching "odd one out" (pick the candidate whose response stands out) | oddone.py | near chance (25%) for all; does not work |
| Attend left or right without moving (cueing, 49 people, two sessions) | cueing.py | 50% own teaching, 49% across people; does not work on Muse |
| Sound echo: brain or earphone leak? | leak.py | inconclusive; no phase lock to the markers in this data, so a speaker test is needed |

Reading: on a 4-sensor Muse the "that one" reaction works well for some people after teaching and not at all for
others. Signal sits at the ear sensors (TP9/TP10), which is where earbud EEG would sit.

## Round 5: 50 people, lab sensors read only at the Muse spots (OpenNeuro ds003490, CC0)

Wet-gel lab recordings of a 3-sound task (plain tone, rare target tone, rare striking sound), cut down to TP9 AF7 AF8
TP10 against a forehead reference like a Muse. Scripts: fetch_ds003490.py, odd_lab.py, odd_chan.py, odd_habit.py.

| Test | Result |
|---|---|
| Striking sound vs plain tone, no teaching (model from other people), after 8 sounds | 79% on average over 38 people; half above 80% |
| Same with own teaching | 80%; 61% of people above 80% |
| Which spots carry it (no teaching) | ears TP9+TP10 74%, forehead AF7+AF8 63%, all four 78%: mostly not eye blinks |
| Rare target tone vs plain tone | 62% at the Muse spots, and only 60-65% at the classic lab spot (Pz) too: weak in this task |
| Reaction fades as striking sounds repeat (boredom) | yes for the group (23 of 32 people, p = 0.03), too small to read per person |

Caveats: gel sensors, not a dry Muse; the striking sounds are physically different from the tone, so part of the
reaction may be the ear hearing a different sound rather than surprise.

## Round 6: no headset. Do body signals follow feelings? (OpenNeuro ds004892 + ds004872 Emo-FilM, CC0)

30 people watched 14 short films with a finger pulse sensor (like a phone camera or watch), a breathing belt (like
Wi-Fi or radar sensing) and skin sweat sensors (like some watches). Feelings come from separate raters, second by
second. Scripts: fetch_film.py, film.py (argument picks the signals). Physio shifted 5 s, both sides detrended.

| Signals | One person, no teaching: intense vs calm moments | Fear | Happy vs not |
|---|---|---|---|
| Pulse + breathing (phone, Wi-Fi) | 56% | 53% | 51% |
| Skin sweat only (some watches) | 59% | 60% | n/a |
| All | 60% | 61% | 54% |

Crowd level (average of 30 people per film): sweat level vs fear r = 0.34, vs calm r = -0.33; breathing rate vs
intensity r = 0.23. Chance is 50%. Caveat: people lay still in an MRI scanner.
For comparison, the Muse spots read imagined happy vs sad at 55% (round 2).

## Round 7: two sounds at once, and is the tagged-sound echo brain or earphone? (OpenNeuro ds003516 + ds003800, both CC0)

**Choose between two sounds playing together** (`fetch_ds003516.py`, `aad516.py`). 21 people heard two audiobooks at
once (left and right ear) and listened to one; the question is which one, from the brain's tracking of that book's loudness
rhythm. Same decoder, same windows, sensors cut down to the nearest spots to a Muse (AF7 AF8 TP9 TP10) against the
whole 45-sensor lab cap. Equal-loudness blocks, after teaching on the person's own other blocks:

| Window | Muse spots | Whole cap | Chance |
|---|---|---|---|
| 10 s | 53% | 59% | 50% |
| 30 s | 55% | 67% (95% of people above 50%) | 50% |

With no teaching (decoder from other people): Muse spots 52%, whole cap 61% at 30 s. That is about 0.01 bits per minute at
the Muse spots: dead. Even the full lab cap needs 30 s per choice. Audiobook loudness tracking does not survive going down
to 4 sensors. (Found on the way: the audio starts about 0.5 s after the file's trigger, and people told "right"
decode book 2 about 3 times better than book 1, so book 1 is the left ear.)

**Earphone leak, answered with loudspeakers** (`speaker40.py`, `speaker40_coherent.py`). Free data where the 40 times a
second sound comes from two speakers 50 cm away (no earphone wires near the head), 13 older adults, 19 sensors, 6 x 40 s
of sound with 20 s of silence between.

| | Result |
|---|---|
| Echo locked to the sound's 40 Hz beat (phase lock; 0.08 is pure chance, silence reads 0.14) | 5 of 13 people clearly (0.31 to 0.57), 1 more weakly; the rest nothing |
| Control frequencies next door (36, 38, 42, 44 Hz) | at chance (0.08) |
| Where it sits | strongest middle and back (Fz 0.30, back of head 0.29 to 0.31); weakest at the temples T7 and T8 (0.15, 0.13), the nearest to the ears |
| Sound on vs silence in 2 s, Muse-like spots | 53% by power, 57% with a taught phase (whole cap: 56%, 61%) |

Reading: the 40 Hz echo of a speaker sound is real brain activity (and is not an earphone leak), but it is
patchy between people, and it is weakest exactly where a Muse sits. So the earlier 84% on real Muse recordings, where the ear
sensor TP9 alone gave 86%, was most likely helped by earphone leak. Do not build on tagged sounds read at the ears. Caveats:
older adults, low volume, 6 trials each, 19-sensor average reference; speakers do not rule out all electrical pickup, but
the head map and the silence control both point to brain.

**Dropped without running** (no free data exists in the open mirrors): pupil size to surprising music notes (the only
pupil sets are rest, digit span and a reaction-time task, no music), and silent humming in jaw muscle (no free jaw-muscle
recording during humming). A phone-grade pupil reading would also be far noisier than the eye trackers in those sets.

## Round 8: surprise jolt with the sound matched (ds005429, CC0, 14 people, 64-ch cap, Muse spots AF7 AF8 TP9 TP10)

Test: the same five-tone pattern (11111 or 22222) is common (80%) in one block and rare (20%) in another, so the sound is identical and only
expectation differs. Read rare vs common with no teaching (trained on other people only, leave-one-person-out), 0.6-1.8 s after the first tone.
Files: `fetch_ds005429.py`, `lg_global.py`, `results/lg_global_results.json`. Person 5 skipped (3 runs). People were counting the rare patterns (active task).

| Spots | Single event AUC | People above chance | Right after 4 events | Right after 8 events |
|---|---|---|---|---|
| 4 Muse spots | 0.58 | 13 of 14 | 66% | 69% |
| forehead only (AF7 AF8) | 0.57 | 12 of 14 | 65% | 66% |
| ears only (TP9 TP10) | 0.55 | 11 of 14 | 59% | 60% |
| Cz + Pz (centre cap) | 0.55 | 11 of 14 | 59% | 62% |

Control: trained on 11111/22222, tested on 11112/22221 (rare in the opposite blocks): AUC 0.505. So the read does not carry over to a different
pattern; some of it may be block-specific. Verdict: with the sound matched, the jolt is far weaker than the 79% in round 5 (which compared a
different, striking sound). Real but small, needs the person to be paying attention, and not a base for a product on its own.
