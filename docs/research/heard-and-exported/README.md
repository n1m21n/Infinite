---
title: "Heard and exported: is the file the sound that was playing"
slug: "heard-and-exported"
status: "pre-registered"
owner: "naman"
date: "2026-12-26"
prior_art: "docs/prior-art/2026-12-26-heard-and-exported.md"
---

# Heard and exported

## 1. Problem and execution model

- **Question:** someone presses play, likes what they hear and exports. Is the file what they heard? And would they have heard the same on a slower machine or with another buffer size?
- **Why it matters:** users of Ableton Live, Cubase and FL Studio report exports that are not what they heard, and get the advice to export again until one is right (prior art). An agent that listens to an export judges a sound its user may never have heard.
- **Model:** *live* is the app playing in real time, with a sound device that takes blocks at the pace of a sound card and throws them away; what it was given is recorded at the Audio Output (`take.start`). *Exported* is `infinite --audio-summary --wav`. Both from second 0, 6 seconds.

## 2. Definitions

| Term | Meaning |
|---|---|
| first | the piece is opened in a fresh app and play is pressed; 512-sample blocks, window at most 60 frames a second |
| repeat | the same once more in another fresh app: the floor of the method |
| again | in the app of `first`: stop, play from the start again. What a person at work does |
| slow | as first, window at most 15 frames a second |
| small | as first, 128-sample blocks |
| same | after lining both up, what is left when one is taken from the other is 80 dB under the sound |
| alike | not the same, but in 95 of 100 looks (16 bands from 60 Hz to 16 kHz, 43 ms, bands within 50 dB of the loudest) the level is within 1 dB |
| apart | neither |

1 dB is about the smallest difference in level a listener notices. *Alike* is a number, not a listening test.

## 3. Pre-registered hypotheses and kill criteria

Written 2026-12-26 before any row of this study. Seen before: one template (`first-sound`), taken apart while the recorder was built. Its first play and its export had the same melody; the second, third and fourth play each had another one. The first note was louder in the export. `slow` and `small` were the same as `first`.

| ID | Hypothesis | Bar on held-out pieces | Kill criterion |
|---|---|---|---|
| H1 | The export is often not what was last heard | export against `again` is apart for at least 25 % | under 5 % |
| H2 | It is what the app did before that makes the difference, not the export | of the pieces apart in H1, at least 80 % are the same or alike in export against `first` | under 50 % |
| H3 | What is heard depends on the machine | `slow` or `small` is apart from `first` for at least 10 % of the pieces whose `repeat` is not | under 2 % |
| H4 | A repair of the causes found on the practice pieces carries over | after it, export against `again` is the same or alike for at least 95 % | under 85 % |
| H5 | The repair does not change exports | every export has the same samples before and after | under 95 % |

Intervals: 95 %, bootstrap over pieces. Pieces: `data/corpus.json`, 38 to practise on and 111 held out, fixed by seed before any row; no live input, no outside file. A piece that is silent in the export and in `first` is left out and counted. A piece that fails in one condition counts as apart there.

### 3.1 Changed before the first row (2026-12-26)

- **The recorder.** It started the sound device with the take, so the first note of a live play was cut to 2 ms and the export looked too loud beside it. That was the recorder's fault and not the export's. Now the sound device runs before the piece is opened, as in the app.
- **`first` is the first play.** The app starts to play as soon as a piece is opened. Here the clock is stopped before opening, so that `first` really is the first time. A person who opens a piece and later presses play from the start hears an `again`.
- **A shift of the whole take counts as nothing.** The first text asked for less than 10 ms. But a take can begin one sound block early, live plays through the delay a plug-in needs (up to 150 ms for Key-Snap) while an export cuts it off, and nobody hears either. Up to half a second is lined up.
- **Under 5 frames a second is not judged.** Without a graphics card a few pieces draw so slowly that their controls barely move. They are left out and counted.

### 3.2 Before the practice run is made again (2026-12-29)

No complete practice run exists and no held-out row. The bars and sets do not change.

- **Two practice pieces are left out:** `bci_percussive_semg` and `bci_symphonic_patch`. They play from a Brain Source, a stand-in for a live input, and section 3 says no live input. No held-out piece has one. `score.py` leaves them out, which makes 36 practice pieces.

## 4. Results

Not measured yet.

## 5. Held-out validation

Not measured yet.

## 6. Threats to validity (known in advance)

- No sound card. The null device keeps time and loses nothing; a real one adds drop-outs, which are another fault.
- No listeners. *Alike* can hide a difference someone hears and *apart* can name one nobody does.
- 100 of the 111 held-out pieces are templates by one maker with one layout. The rest are few.
- Six seconds from the start. What drifts apart later is missed.
- No graphics card: pieces with heavy pictures play at fewer than 60 frames a second in `first` too. The rate reached is in every row.
- Nobody records what a person last heard; `again` is one play before it, not a working day.
