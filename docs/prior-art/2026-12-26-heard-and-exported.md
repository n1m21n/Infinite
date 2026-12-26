# Prior art: is the export what was heard

Searched 2026-12-26: five web searches. `OPENED` = fetched and read by summary; forum pages show their first page only. Absence in a search is not proof of absence. No published measurement of this was found, only users' own tests.

| Source | Status | What it shows | What it leaves open |
|---|---|---|---|
| [Sound on Sound, April 2025](https://www.soundonsound.com/sound-advice/q-why-arent-my-rendered-and-live-plugin-sounds-nulling?amp), Matt Houghton answers why a rendered and a live plug-in do not null | OPENED | Modulation that does not start again with the transport, randomness, samples picked at random. The advice: if it sounds good, stop looking | How often, how much |
| [Cubase, November 2025](https://forums.steinberg.net/t/rendered-in-place-track-doesnt-null/1016548) | OPENED | Renders null with each other but not with live playback; the same test nulls in FL Studio and Bitwig, says the writer. No answer after 25 days | Cause |
| [FL Studio, 17 December 2026](https://forum.image-line.com/viewtopic.php?p=2088541) | OPENED | An exported loop looks and sounds different from the playback | Cause |
| [Ableton Live, 2016](https://forum.ableton.com/viewtopic.php?p=1711459) | OPENED | One set exported again and again gives other audio. Cures offered: freeze, play the song through first, export until you like one | |
| [Four DAWs, one project](https://discuss.cakewalk.com/topic/57073-4-daws-4-renders-4-results) | OPENED | Loudness of the renders from 17.1 to 20.0 LUFS; the writer calls it not scientific | Lengths differed, which alone changes the number |
| [TouchDesigner with Ableton, December 2025](https://forum.derivative.ca/t/latency-in-video-export-tdableton-to-touchdesigner-with-midi-data-from-ableton/879576) | OPENED | In step live, out of step in the exported film | |

## Already in Infinite

An export runs on the piece's own clock, one step for each picture, with the same nodes as live. `docs/research/same-twice` makes two exports equal. Nobody has compared an export with what the sound device was given.

## A reason to expect a difference here (read in the source, not measured)

Live, controls that follow a cable, an expression or a recorded movement are worked out once for each frame of the window. An export works them out at its own fixed rate. So what is heard may depend on how fast the window draws, and that on the machine.

## New here, stated narrowly

Not new: the complaint, the null test, the usual causes.
Not found: a measured rate over many pieces of how far an export is from what was played, compared with how far two playings are from each other, and a program that promises and checks the first.
