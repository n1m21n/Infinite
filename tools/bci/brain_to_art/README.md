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

## Round 3 (local, 2026-12-16): imagined music, attention to one of three loops, attention to one of two voices

Code in `round3/`. All data was public, downloaded to a borrowed external drive and deleted afterwards. Chance is given for every test.

**1. Imagined music** (OpenMIIR, public domain, 64-sensor EEG, 12 tunes with lyrics, without lyrics and instrumental; listening, imagining with a cue, imagining with no cue). Muse = nearest sensors to AF7 AF8 TP9 TP10, read against Fpz. Translator K = examples taught per class.

10 people.

| Test | Muse 4 | All 64 | Eyes only | Chance |
| --- | --- | --- | --- | --- |
| Imagining vs resting, eye stillness read at the Muse forehead | 66% (one person 99%) | | | 50% |
| Imagining vs resting, blink-free windows, eye signal removed | 54% | 61% | 58% | 50% |
| Same, new person, no calibration | 52% | | 62% | 50% |
| Which of 12 tunes, while listening | 12% | 15% | | 8% |
| Which of 12 tunes, while imagining | 9% | 8% | | 8% |
| 3/4 vs 4/4, fast vs slow, lyrics vs none, while imagining | 48 to 52% | 51 to 53% | 48 to 50% | 50% |
| Tempo found from the beat in the brain, no teaching, imagining | 12 to 13% | 12 to 14% | | 12.5% |

- The large imagining-vs-resting gap is mostly the eyes: people held their eyes still while imagining and blinked in the gaps. For one person a Muse forehead reading of eye stillness alone gives 99%.
- With blinks taken out, the brain part is small (54% Muse, 61% all sensors). This also weakens round 2's "imagining vs relaxing 61%".
- Which tune and its feel: readable a little while listening on 64 sensors (15% vs 8%), not while imagining, from 4 or 64 sensors.

**2. Choosing one of three loops by attention** (Harvard Dataverse doi:10.7910/DVN/MQOVEY, CC0, 11 people, 64 sensors including AF7 AF8 TP9 TP10). Three tone streams play interleaved, every run identical; the person attends one. The sound never changes, so earphone or wiring leak cannot fake the answer. Only plain tones were used (no odd-one-out tones, so no P300). Method: attention boosts one stream, which turns the cycle rhythm's phase by 120 degrees per stream; one pattern per person serves all three choices (`attn2.py`). Eye signal regressed out.

| Decision time | Muse 4 | All 64 | Eyes only | Chance |
| --- | --- | --- | --- | --- |
| 2 s | 40% | 47% | 36% | 33% |
| 10 s | 50% (best 71%) | 60% (best 84%) | 37% | 33% |
| 20 s | 53% (best 77%) | 66% (best 88%) | 34% | 33% |
| 20 s, new person, no calibration | 45% | 52% | 37% | 33% |
| 20 s, calibrated on one 5 min run only | 45% | 53% | | 33% |

- Real and not eyes, but slow: about 0.5 bits per minute on Muse, 1.3 on 64 sensors.
- The pattern differs a lot between people (similarity 0.16 to 0.34), so it needs per-person calibration over several runs.

**3. Choosing one of two voices by attention** (Ear-SAAD, Zenodo 16536441, CC BY 4.0, 15 people, scalp, around-ear and in-ear EEG recorded together; two talkers, one attended). Rebuild the attended voice's loudness from 0 to 250 ms of EEG after it, compare with both voices (`ear.py`).

| Decision time | Muse-like (Fp1 Fp2 M1 M2) | Behind ears only | Around ear (19) | In ear (12) | Scalp (29) | Chance |
| --- | --- | --- | --- | --- | --- | --- |
| 10 s | 55% | 57% | 58% | 55% | 68% | 50% |
| 30 s | 59% | 63% | 62% | 58% | 78% | 50% |
| 60 s | 63% | 65% | 66% | 62% | 85% | 50% |

- Scalp matches the published result, so the method holds. Muse-like spots lose most of it.

**What this means for Infinite**

- Not supported on a Muse: reading which music, or its feel, from imagination. Imagined-vs-rest on a Muse is an eye-stillness reading; use it as "focus / eyes still" and say so.
- Supported but slow: choosing what to hear by attention. On a Muse it takes 10 to 20 s and is right about half the time out of three choices. That is a background "drift toward what I am listening to" control, not a button.
- Stronger lead stays the one from round 2: tagged sounds (40/45 Hz) read behind the ears. Next test is two tagged loops at once and whether attention changes which tag wins, recorded on a real Muse with a leak check.
