# The live score

Every bar, an agent (and the person watching) gets what was played, what was heard and what was seen, each part
rated 0 to 100, and their mean. `live.score` returns it. It is the agent's to work towards and is not drawn on the live screen (owner, 2027-01-02).

**It does not judge taste.** It says whether things are inside ordinary working ranges and whether an edit did what
it set out to do. A dull loop can score high. A deliberately harsh, silent-heavy or black piece scores low and may
be exactly right. The person's ear and eye decide.

## Where each number comes from

- **Notes:** copied as they are sent to instruments, so nothing is guessed from audio. Sounds a node sequences
  inside itself (a drum machine's own steps) do not appear as notes; they are only heard.
- **Sound:** the real output of that bar, through the app's own analyser (ITU-R BS.1770 loudness, crest factor,
  spectral centroid, six bands).
- **Picture:** the output, shrunk to 64 x 36 and read back about 30 times a second. A 2D or 3D patch is the same
  here: only the finished picture is looked at.

## Parts and ranges

Full marks inside the range, falling straight to 0 at the outer value. The ranges are **engineering choices, not
research results**: nothing we could read establishes numbers for "good".

| Part | Measure | Full marks | Zero at | Why |
|---|---|---|---|---|
| timing | notes within 0.06 beat of a sixteenth | 95 to 100 % | 50 % | loose playing shows; triplets and heavy swing will be marked down |
| key | notes inside the best-fitting major or minor scale | 90 to 100 % | 60 % | chromatic writing will be marked down |
| pitch variety | distinct pitches, if 4 or more notes | 3 or more | (1: 30, 2: 65) | one repeated note scored 100 before this |
| level | integrated loudness | -24 to -9 LUFS | -45, -5 | usual band for music |
| headroom | sample peak | below -0.3 dB | +1 dB | clipping |
| punch | crest factor | 7 to 18 dB | 2, 28 | squashed against spiky |
| balance | share of power in bass, middle or treble | none above 85 % | 100 % | one third holding everything |
| movement in the music | notes and brightness changed from the last bar | up to 60 % | falls to about 40 at 100 % | repeating is how music works: it costs only after 8 identical bars |
| brightness | mean light | 12 to 85 % | 0, 100 % | black or washed out |
| contrast | spread of light | 8 to 45 % | 0, 60 % | flat or harsh |
| motion | share of the picture changing per beat | 0.5 to 50 % | 0, 100 % | still against strobing |
| on the beat | change near beats against change between them | 1.15 x or more | 0.5 x | only rated when the picture moves |

Chords are named per half bar from the notes sounding in it, when three or more fit a known shape.

## Before and after

`live.edit` takes `want`, for example `["brighter", "more movement"]`. The last whole bar before the change is
compared with the first whole bar after it. Each answer is yes, no change, or the other way, with both numbers.
A move smaller than these is "no change": 1 LU, 8 % of the spectral centre, 1 dB of punch, 4 points of bass or
width or colour, 3 points of light, 20 % of motion, 1 note, 8 points off the beat.

Words: louder, quieter, brighter, darker, punchier, smoother, heavier, lighter, wider, busier, sparser, more
syncopated, higher, brighter picture, darker picture, more colourful, more movement, less movement, on the beat.

## What it cannot tell

Whether it is good, moving or original. Which instrument masks which (bands are of the whole mix). Anything longer
than a bar except "nothing new for 8 bars": no sense of sections, build or release. What is in the picture.

## With the score and without it

Six goals on one small patch (sequencer, code synth, code picture): brighter, a melody in C minor, a sparser
rhythm, a picture that flashes on the beat, 6 dB quieter, a darker picture. Each was run in the real app under both
conditions and judged from the app's own measurements, with up to two tries.

| | first try | after a second try |
|---|---|---|
| with the score | 5 of 6 | 6 of 6 |
| without it | 5 of 6 | 6 of 6 |

**The score made no difference here.** Both missed "brighter" the same way and fixed it the same way.

How weak this test is: the agent was the one that built the score and already knew the patch, there was one run,
the goals were simple, and "without" still had `live.hear`, whose picture prints loudness and spectral centre. It
does not show the score is useless; it shows nothing either way about a fresh agent, a bigger patch or a long set.
A fair test needs agents that have never seen the code, several patches, and goals about notes that cannot be read
off the code. The judge also shares measurements with the score, so it cannot say whether anything sounded better.

What the score did add in use: the notes and chords as text, and an automatic yes or no for each stated aim.

## Measured

Linux, software rendering, silent audio backend. Rating a bar takes about 20 ms on the main thread, once a bar
(one longer frame). 30 edits at 120 BPM: no audio dropouts, applied 1 to 33 ms late.

Not tested: macOS and Windows, a real sound device, movement in a 3D scene (a still one was rated), whether a
person reads the card at a glance.

## Reading behind it

Libretto (arXiv 2606.22708, passages read): 29 measures of symbolic music, each a percentile against 314 real
songs, the outer 5 % at each end flagged. That is a better idea than fixed ranges and is the natural next step;
it needs a corpus we may use. Seen only as search summaries (arxiv.org is blocked here): PianoBench (2611.03839,
audio models at most 52.8 % on music questions), AudioGram (2612.22854, numbers beat sharper spectrogram
pictures), Agentic Music Post-Production (2610.29093, listening and revising does not reliably improve a mix).
