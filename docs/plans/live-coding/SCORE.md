# The live score

Every bar, an agent (and the person watching) gets what was played, what was heard and what was seen, each part
rated 0 to 100, and their mean. `live.score` returns it; the live screen shows it.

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

## Reading behind it

Found by web search only; **arxiv.org is blocked here, so none of these was read in full**: Libretto
(arXiv 2606.22708, 29 structural axes compared with a corpus; axis definitions not seen), PianoBench
(2611.03839, audio models at most 52.8 % on music questions), AudioGram (2612.22854, numbers beat sharper
spectrogram pictures), Agentic Music Post-Production (2610.29093, listening and revising does not reliably improve
a mix). A corpus comparison like Libretto's is the natural next step; it needs the paper and a corpus.
