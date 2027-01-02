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

The bottom bar is icons with a tooltip each: record (R), pause changes, take over, go back, add sound, show layers
(only when there is a picture), settings, exit.

- **Pause changes**: queued edits wait; the sound plays on.
- **Take over**: the agent's edits are refused until the person hands back. The canvas is theirs.
- **Go back**: `live.back`.
- No dots and no highlight washes. Components and tokens only, from `src/app/ui/design/`.

## Person and agent at the same time

Each layer has **M** (mute), **S** (solo), **R** (record that sound) and a lock. Clicking a layer's name opens it
along the bottom: its knobs, its code (or, for an Audio In, its inputs), hide, and open in patch. Changing a knob or
the code locks the layer to the person: the agent's edits to it, and undo, load and new, are refused, while its edits
to every other layer still land on the beat. The lock opens it again. A line of code that does not compile shows the
error beside **Apply code** and the sound keeps playing.

**Add sound** lists the patch's nodes that make audio, and **Mic / line in**, which makes an Audio In.

**Settings**: layer size, bars of history, what a take records, notes, sound waves, names on the picture, change
card, code in the card, the agent's view, video frame rate, and hidden layers. Kept between launches.

## Change list, and hearing one layer

One list holds the agent's edits and what the person did on the screen (values and code changed, input chosen, mute,
solo, hide, lock, pause, take over).

- **Agents** read it with `live.status`; pass `since` (the `seq` from last time) to get only what is new. `muted`,
  `soloed` and `held` say how things stand now.
- **The person** opens **History** on the bottom bar: who (hand: you, spark: agent), which layer, what. Pressing a row
  puts the patch back as it was just after it; **Before all of these** goes further. Mutes and solos are not listed,
  they change nothing in the patch.
- **`live.back {"to": id}`** does the same for an agent, which may not take back the person's changes.
- Values and code go back without restarting anything. Going back past an added or removed node uses undo, which
  also takes back anything else done to the patch since.
- **`live.hear {"layer": "bass"}`** gives one layer's own sound, before mute, solo and the effects after it. The sound
  that plays is not touched. About 10 s are kept per layer, from the first `live` command.

Only changes made on the Live screen or through `live.edit` are listed: edits on the canvas after leaving the screen
are not. The list keeps the last 64 and is not saved with the patch.

![History](shots/13-history.jpg)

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
more there are, and a newly queued change is scrolled into view once. The card on the right shows the coming
change and what it aims for. The score is not drawn on either screen: it is the agent's (`live.score`).

Each waveform is scaled to its own loudest moment, so layers do not compare in loudness. Layers show an instrument
before the effects after it, and silent parts are hidden. Tested with 3 and 8 code-synth parts on Linux with a
silent audio backend and software rendering; not tested with samplers, drum kits, plug-ins, recorded audio, more
than 8 parts, macOS or Windows. The 8-part patch dropped audio a few times there with the screen closed as well as
open.

![Many layers](shots/6-layers.jpg)
![Scrolled](shots/7-layers-scrolled.jpg)

## Layer names on the picture

With a picture, a small list at the top left names what it is made of, top layer first: a 2D View's layers, a 3D
View's objects, else the sources feeding the Output. The one the agent is changing is tagged "changing". A change
further down the chain (an effect, say) gets its own line.

## Recording

**R** on the bottom bar starts and stops a take. Settings says what it records: sound and picture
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
![A layer opened](shots/11-layers-and-knobs.jpg)
![A microphone layer](shots/12-microphone-layer.jpg)

## Checklist: the screen, second round (owner, 2027-01-02)

Ticked only once it has been run and seen working.

Look
- [x] No coloured dot before a layer's title, and none elsewhere on the screen
- [x] A changed value or line reads without a highlight wash or a bar at the side; the same for where a change lands
- [x] Layers scroll when there are many
- [x] Design checks pass (tokens, kit parts, keys, wording)

Settings
- [x] A Settings panel on the screen: layer size, notes, sound, bars of history, names, cards, code lines, video frame rate
- [x] Settings are kept between launches

Any sound as a layer
- [x] "Add sound" lists every node that makes audio, the person's patch included
- [x] A microphone or line input can be added, its device chosen, and seen live
- [x] One layer's sound can be recorded to the Desktop (a voice, say)
- [x] A picture patch can switch between the picture and the layers

Person and agent together
- [x] Clicking a layer opens it: its controls and code, edited live while the agent works elsewhere
- [x] What the person holds, the agent cannot change; the rest it still can
- [x] Mute, hide, and "open in patch" from the layer

Run on Linux in a container with software graphics and a silent audio device. The microphone layer was seen with an
empty input only: no real signal has gone through it. Not tried: macOS, Windows, real speakers or a real microphone.

## Checklist: third round (owner, 2027-01-02)

- [x] An agent sees what the person holds, mutes, solos and changes, and what is new since it last looked
- [x] An agent can hear one layer alone, muted or not, while the set plays unchanged
- [x] History on the screen, and going back to a chosen change (values, code, an added node)
- [x] An agent reads the same history, goes back in it, and is refused across the person's changes
- [x] Polish: popup rows start at one edge, no tooltip over an open popup, whole numbers on large knobs, layer names in history

Run on Linux with a silent audio device. Not tried: macOS, Windows, real speakers or a microphone; going back past a
removed node; an Audio In's input in the history (no second real device).

## Mixing while the agent plays (owner, 2027-01-02)

The agent plays the instruments; the person mixes, and may sing over it.

- **Volume and pan** on every layer, under M and S. The level runs inside the volume strip. Double click resets. They
  are the person's mix: no value of the patch changes, no hold, and they reset on leaving the screen, as mute and solo
  do. They sit on the instrument's output, before the effects after it. A take of a layer is before the fader.
- **A turned knob** is held on its own (a lock on the knob gives it back). The agent may change everything else on that
  layer, but not that knob, and may not delete the node. Hand-edited code holds the code the same way. The layer's lock
  button still holds all of it.
- **Play, stop, tempo** and a level of the whole mix are top left. Red at the end of a strip: it clipped.
- **Singing:** Add sound, Mic / line in. **R** records the layer to a file. The **loop button** beside it records a bar
  from the next grid line into a Looper that then plays in time as its own layer (the mic is not played back).
- **Chat:** the chat button slides the same chat in at the side; Escape closes it before it leaves the screen. The
  chat panel has a button to the Live screen once the patch makes sound.
- **First visit:** the empty screen says what it is for and has one button: connect an agent, or open the chat.
- **Agents** read `mix` and `held_knobs` in `live.status`.

![First visit](shots/14-first-visit.jpg)
![Mixing, one knob held](shots/15-mix-and-held-knob.jpg)
![Chat beside the layers, microphone and loop](shots/16-chat-and-mic-loop.jpg)

## Checklist: final round (owner, 2027-01-02)

- [x] Volume and pan on every layer, heard, readable by the agent, no patch edit
- [x] Level per layer and for the whole mix
- [x] Turning a knob holds only that knob
- [x] Microphone layer, and a loop of it that comes back in time
- [x] Play, stop and tempo on the screen
- [x] Chat beside the layers; typing there fires no shortcuts; Escape closes it first
- [x] First visit has one thing to press; the chat has a way to the Live screen

Run on Linux with a silent audio device and no agent signed in. Not tried: macOS, Windows, real speakers, a real
microphone (so a loop with actual singing in it, and its timing), clipping's red mark, a reply from a real agent in the
side chat.
