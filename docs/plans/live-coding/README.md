# Live coding: agents and people on one running patch

An agent changes the patch while it plays, hears and sees the real output, and lands each change on the beat. A
person watches one screen that shows what is coming, what just happened, and can stop it.

## What the research says, and what follows from it

| Finding | Source | Rule for the screen and the engine |
|---|---|---|
| Sound ahead of picture is noticed from about 45 ms, behind it from about 125 ms. | ITU-R BT.1359-1 | The highlight of a change appears within 45 ms early to 125 ms late of the moment it is heard. Measure it. |
| Projected code promises insight, but whether an audience follows it in detail is open; code can also put people off. | McLean and Burland's audience questionnaire; Zmölnig 2016 | The picture is the stage. Code is a guest on it: one node, a few lines, removable with one key. |
| Comfortable subtitle reading is about 160-180 words a minute, slower for unfamiliar text. | BBC subtitle guidance, via secondary summaries | A changed line stays marked for at least two bars (4 s at 120 BPM). One change is shown at a time. Code reads slower than speech, so never scroll it. |
| No more than three flashes in any second; flashes are paired light-dark swings of 10 % or more. | WCAG 2.2, 2.3.1 | Nothing on the screen blinks or pulses. A mark appears once and fades once. The user's visuals are theirs and are not filtered. |
| People miss changes they were not looking for (change blindness). | Perception literature, not re-read here | Say what will change **before** it lands, then mark the same place when it does. |

The last row is the core idea. A change that arrives unannounced is hard to connect to what you hear. A change shown
waiting, with the beats counting down to it, is understood when it lands.

No study was found that tests highlighting of live code for audiences. The two-bar hold and the countdown are design
judgement, to be tried with people.

## Ears and eyes (agents)

- **Hear** (`live.hear`): the last 1 to 10 seconds of the real output, copied from a small rolling buffer the audio
  thread writes after the master. Loudness, peak, silence, clipping, broken values, the same numbers as
  `--audio-summary`, plus a spectrogram picture and a WAV. Nothing is re-rendered and the transport is not touched.
- **See** (`live.see`): the picture the output made last, as PNG, with its numbers, and the previous few taken half
  a second apart so movement shows.
- `measure.audio` and `picture.sound` stay what they are (an offline listen to one node). They are not "live".

## Edits on the beat (`live.edit`)

- A change is the same list of calls `propose` takes, plus `at`: `now`, `beat` or `bar`.
- It waits in a queue, visible to the person, and is applied on the first frame at or after the boundary, early by
  the audio buffer so that it is heard on it. Applying happens on the main thread, so it is frame-accurate (about
  17 ms at 60 fps), not sample-accurate. The measured lateness is returned with each edit.
- One edit is one undo step.

## Safe recovery

- Code that does not compile never reaches the sound: the last good program keeps playing and the edit is undone.
- For one bar after an edit lands the output is watched. Broken values, or silence where there was sound, take the
  edit back by itself and say so. Clipping and a black picture are reported, not reverted (both can be wanted).
- `live.back` takes back the last live edit. A changed value or line of code is put back as a value, so the sound
  does not restart; a change of nodes or cables uses undo.

## The screen

The app's own window, full: the picture behind, sound from the app as always. No video stream is encoded, so there
is no stream delay. Watching from another device is a later step and is not built.

```
+---------------------------------------------------------------+
| LIVE  bar 12 . 3    next change in 2 beats  [||||    ]        |
|                                                               |
|   (the patch's picture, full window)                          |
|                                     +----------------------+  |
|                                     | Field Synth 'pad'    |  |
|                                     |   cut = 400 + lfo    |  |
|                                     | > amp = env * 0.6    |  |  <- changed line, marked
|                                     +----------------------+  |
|  heard  -14 LUFS  [spectrogram]   saw [thumbnail]             |
|  [Pause changes]  [Take over]  [Go back]  [Hide code]  [Exit] |
+---------------------------------------------------------------+
```

- **Pause changes**: queued edits wait; the sound plays on.
- **Take over**: the agent's edits are refused until the person hands back. The canvas is theirs.
- **Go back**: `live.back`.
- Text sits on a solid scrim from the design tokens, never straight on the picture. Components only, from
  `src/app/ui/design/`; no blinking; eases under 200 ms and off with reduce-motion (design-system skill).

## Order of work

1. This document.
2. Ears and eyes: `live.hear`, `live.see`.
3. `live.edit`, the queue, watching and `live.back`.
4. The screen.

## Measured (Linux container, software graphics, silent audio device at 48 kHz)

| What | Result |
|---|---|
| Audio dropouts | 0 over 30 edits (15 of code), one a beat at 120 BPM, with listening calls between them |
| When an edit is applied, against the beat | 1 to 36 ms late, median 15 ms (one frame; the screen ran at 38 to 120 fps here) |
| `live.hear`, 4 s | about 100 ms; 150 ms with the spectrogram |
| `live.see` | about 200 ms |
| A heavy command just before a beat (a window screenshot) | pushed one edit 164 ms late |

These are the app's own clock and counters. Nobody listened: no speaker, no real sound card, no latency
measured from outside.

## Not tested

macOS and Windows (built and run on Linux only). A real sound device, so the lead time against real output
latency, and the highlight's 45/125 ms window, are unproven. Heavy 3D scenes, where a slow frame delays an edit.
Edits that add or remove nodes, beyond the silence and refusal checks. Whether people understand the screen.

## Screens

Headless captures: [change waiting](shots/1-change-waiting.jpg), [change landed](shots/2-change-landed.jpg),
[taken back](shots/3-taken-back.jpg), [paused](shots/4-paused.jpg).

## Not in this round

Sample-accurate edits, a network stream, plugins in the offline measures, several people editing at once.

Every bar also gets a score with what was played, heard and seen, for the agent: [SCORE.md](SCORE.md).

## When there is no picture

A patch with only code and sound gets layers in the middle of the screen instead of an empty stage, one an
instrument, on the beat grid, with the playhead two thirds across. Each layer has its own colour (the theme's
category colours), its name on the left, and two strips:

- **Notes:** its MIDI notes, higher note higher up, with the pitch range written at the left. A part nothing sends
  notes to has no notes strip.
- **Sound:** its real output as a waveform.

The name is the node's `id` if it has one (an agent that adds a node with `id: "bass"` gets a layer called bass),
else its title, numbered when two share it. Under it, what sends it notes.

- **Left of the playhead:** what has played.
- **Right of it:** outlines of the bar before, labelled as what plays if nothing changes. It is not a prediction
  from the code.
- **A waiting change:** its layers are tagged "about to change", and from the beat it lands on they are left empty.
  That sound does not exist yet and is not drawn. Rendering it ahead would need a second engine running beside
  the live one, which was not built.

Every layer that sounds is listed, up to 32. When they do not fit, the mouse wheel scrolls, a line says how many
are above and below, and a newly queued change is scrolled into view once. The card on the right shows the coming
change and what it aims for. The score is not drawn on either screen: it is the agent's (`live.score`).

Each waveform is scaled to its own loudest moment, so layers do not compare in loudness. Layers show an instrument
before the effects after it, and silent parts are hidden. Tested with 3 and 8 code-synth parts on Linux with a
silent audio backend and software rendering; not tested with samplers, drum kits, plug-ins, recorded audio, more
than 8 parts, macOS or Windows. The 8-part patch dropped audio a few times there with the screen closed as well as
open.

![Eight layers, a change on its way](shots/6-layers-change-coming.jpg)
![Scrolled to the layer about to change](shots/7-layers-scrolled.jpg)

## Layer names on the picture

With a picture, a small list at the top left names what it is made of, top layer first: a 2D View's layers, a 3D
View's objects, else the sources feeding the Output. The one the agent is changing is tagged "changing". A change
further down the chain (an effect, say) gets its own line.

## Recording

**Record** on the screen's button row, then **Stop recording**. Beside it, what to record: sound and picture
(`.mp4`), sound only (`.wav`) or picture only (`.mp4`). With no picture it is sound only. The file goes to the
Desktop as `Infinite live <date> at <time>`, never over another one, and the screen says where.

It records the master sound and the Output's own picture at its size, 30 frames a second, so none of the screen's
text or buttons are in it. Transparent parts of a picture come out black. Leaving the screen or quitting finishes
the take. It uses the movie recorder behind the Output node's Record and the audio file writer. Only the person's
button starts it; there is no agent command.

Measured in the same container: with eight synth parts and a picture, 4 audio dropouts in 90 s of recording and 4
in 90 s without; the frame rate fell from about 35 to about 24, as software encoding shares the processor. Not
tried: macOS, Windows, a real sound device, takes longer than half a minute, a full disk.

![3D layers](shots/8-3d-layer-names.jpg)
![2D layers](shots/9-2d-layer-names.jpg)
![Recording](shots/10-recording.jpg)

## Checklist: the screen, second round (owner, 2027-01-02)

Ticked only once it has been run and seen working.

Look
- [ ] No coloured dot before a layer's title, and none elsewhere on the screen
- [ ] A changed value or line reads without a highlight wash or a bar at the side; the same for where a change lands
- [ ] Layers scroll when there are many
- [ ] Design checks pass (tokens, kit parts, keys, wording)

Settings
- [ ] A Settings panel on the screen: layer size, notes, sound, bars of history, names, cards, code lines, video frame rate
- [ ] Settings are kept between launches

Any sound as a layer
- [ ] "Add sound" lists every node that makes audio, the person's patch included
- [ ] A microphone or line input can be added, its device chosen, and seen live
- [ ] One layer's sound can be recorded to the Desktop (a voice, say)
- [ ] A picture patch can switch between the picture and the layers

Person and agent together
- [ ] Clicking a layer opens it: its controls and code, edited live while the agent works elsewhere
- [ ] What the person holds, the agent cannot change; the rest it still can
- [ ] Mute, hide, and "open in patch" from the layer
