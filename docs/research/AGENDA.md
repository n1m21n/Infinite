# Research agenda

For agents: which topic is next, and why. Scores are 0 to 5 and are judgement, not measurement. The column "from" says what the score rests on. Order: sum of the scores, then what unblocks the others.

Scored: innovation (In), experimentality (Ex), practical use (Pr), business use (Bu), consumer use (Cu), consumer experience (Cx).

## After topic 1, 2026-12-24

| # | Topic | In | Ex | Pr | Bu | Cu | Cx | Sum | State | From |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Proof of done | 4 | 3 | 4 | 4 | 2 | 2 | 19 | measured: `proof-of-done/` | catches 99 % on templates, rejects 19 % of good edits, unknown on user pieces |
| 2 | Agents and people editing one live piece | 4 | 4 | 5 | 4 | 4 | 4 | 25 | running: `clean-merge/` | |
| 3 | The same piece plays the same twice | 3 | 3 | 5 | 5 | 3 | 4 | 23 | pre-registered: `same-twice/` | **added.** Every receipt, export and join rests on it. One user piece differed from itself by 3 dB |
| 4 | Agents hearing and seeing cheaply | 4 | 4 | 5 | 4 | 2 | 2 | 21 | next | 15 of 20 user pieces take over 30 s to check without a graphics card; one draws light probes on about 340 frames when 15 are looked at |
| 5 | Which change caused this (blame across sound, picture and 3D) | 4 | 4 | 4 | 3 | 3 | 3 | 21 | idea | **added.** A check that says no does not say which of ten edits did it |
| 6 | One language for sound, picture and 3D | 5 | 5 | 3 | 3 | 3 | 3 | 22 | after 4 | Field exists; what is new still has to be found |
| 7 | Edits that cannot hurt a running show | 3 | 3 | 5 | 4 | 4 | 5 | 24 | idea | **added.** Try an edit on a copy, let it in only when proved; needs 2, 3 and 4 first |
| 8 | Reverbs without metallic ringing | 3 | 3 | 4 | 3 | 4 | 5 | 22 | later | much earlier work outside |
| 9 | Flicker-free visuals | 3 | 3 | 4 | 3 | 3 | 4 | 20 | later | `flicker-free-pixels/` exists already |

Working order: 2, 3, 4, 7, 6, 8, 5, 9. Topic 7 scores higher than 3 and 4 but stands on them.

## After topic 2, 2026-12-24

What changed, and why:

| Topic | Before | Now | Why |
|---|---|---|---|
| Agents and people editing one live piece | 25, running | 21, measured: `clean-merge/` | The effect is real (7 of 7 practice losses repeat) but its rate is not established: 0 of 42 held-out pairs hold up. The check has 13.5 % false alarms, repair fails |
| The same piece plays the same twice | 23 | 25, **running** | One piece that wobbles made up the whole headline number of topic 2, and gave part of the false alarms |
| Agents hearing and seeing cheaply | 21 | 23, next | 16 of 44 held-out patches too slow to measure at all. Two leads: a session with no window still paints the whole editor for nobody; offline runs trace light probes again on every frame |
| Requests that cannot both be met | | 19, idea | **added.** 21 of 26 held-out losses were "louder than" against "quieter than" on one output. Can be seen before anything is rendered |
| Edits that cannot hurt a running show | 24 | 22 | It stands on a check that is not good enough yet |

Others keep their scores. Working order (names, since the numbers above are of the first table): same twice, cheap looking, one language, safe live edits, reverbs, blame, flicker-free, impossible requests.

**Order changed the same day:** cheap looking goes before same twice. One of the first pieces of same twice needed over 7 minutes for one of its five plays, and the 44 held-out patches need ten plays each. No row of same twice was written.

## After the owner's three questions, 2026-12-26

The owner asked for topics that set Infinite apart, matter in the industry and matter to the people who use it. Scored 0 to 5 on those three: apart (A), industry (I), users (U). The column "outside" is what was found outside this repo; one forum thread shows that a complaint exists, never how common it is.

| # | Topic | A | I | U | Sum | Outside | What is not proven |
|---|---|---|---|---|---|---|---|
| 1 | **What you hear is what you export.** Same piece, same result: played, exported, exported again | 5 | 5 | 5 | 15 | [FL Studio, 17 Dec 2026](https://forum.image-line.com/viewtopic.php?p=2088541): the exported loop is not what was heard, unsolved. [Ableton, 2016](https://forum.ableton.com/viewtopic.php?p=1711459): the same set exported again and again gives other audio; the advice is to freeze, or to export until you like one. A search gives a dozen more threads | That no other tool gives a checked promise: not found, not proof |
| 2 | **Your old piece still sounds and looks the same after an update** | 5 | 5 | 5 | 15 | [Cubase 15, Jan 2026](https://forums.steinberg.net/t/unprecedented-problems-opening-old-projects-in-cubase-15/1020352): older projects crash or lose plugin settings. [Production Expert, 2025](https://www.production-expert.com/production-expert-1/what-happens-when-audio-software-and-plugins-become-unavailable?format=amp): the advice is to print everything to audio | Whether Infinite is any better. Nobody has looked: about 25 releases since September, pieces saved along the way |
| 3 | **Picture and sound in step** in an exported film and while playing | 4 | 4 | 5 | 13 | [TouchDesigner with Ableton, Dec 2025](https://forum.derivative.ca/t/latency-in-video-export-tdableton-to-touchdesigner-with-midi-data-from-ableton/879576): in step live, out of step in the export. [Magic Music Visuals, 2016](https://magicmusicvisuals.com/forums/viewtopic.php?p=4377): pictures late on fast notes | By how much Infinite is off. One clock should help; not measured |
| 4 | **Edits that cannot hurt a running show** | 5 | 4 | 4 | 13 | [Resolume freezes on the first night of a tour](https://resolume.com/forum/viewtopic.php?p=94725), cause unknown. LivePilot tries edits in the set that is playing (`docs/prior-art/2026-12-26-safe-live-edits.md`) | How often an edit hurts at all |
| 5 | **An agent's edit you can trust** (proof of done, relative goals) | 5 | 4 | 3 | 12 | [Producers' survey, 1,194 answers](https://www.sonarworks.com/blog/research/future-music-production-human-producer-survey-2026): most see AI as a tool and want to keep control; loss of originality worries 77 %. A maker of a diff tool for Live sets checks agents' work [by hand](https://hn.svelte.dev/item/46428922) | That pieces made by people can be judged: 2 of 20 so far |
| 6 | One language for sound, picture and 3D | 5 | 3 | 2 | 10 | Nothing asks for it by name. Its use for a musician: a curve or a movement made for the picture can be used on the sound as it is | That anybody moves lines between places |
| 7 | Flash check: is this film safe for people with photosensitive epilepsy | 3 | 4 | 3 | 10 | **Added, takes the place of flicker-free visuals.** Broadcasters have a rule ([ITU-R BT.1702](https://www.itu.int/dms_pubrec/itu-r/rec/bt/R-REC-BT.1702-0-200502-I!!PDF-E.pdf)); tools for it exist ([PEAT](https://trace.umd.edu/?p=719)) | That music software lacks it: not searched well |
| 8 | Reverbs without metallic ringing | 2 | 3 | 4 | 9 | much earlier work outside | |
| 9 | Which change caused this (blame) | 4 | 3 | 2 | 9 | `docs/prior-art/2026-12-26-which-change.md` | |
| 10 | Requests that cannot both be met | 3 | 2 | 2 | 7 | none looked for | |

Closed as they are: clean joins, cheap looking. They helped us test and nobody outside asked for them. One lead of cheap looking is worth a repair of its own: Render 3D traces its light probes from nothing on every frame of an export when anything moves.

Working order: finish one language and proof of done to paper standard while their runs are under way, then 1 (`same-twice/` is its first half; the second half is export against what was heard), 3, 2, 4, 7.

- 2 needs the older releases. They can be built from their source here, an hour or two each; running the published files instead waits for the owner's yes.
- **1 in 5 of 1,097 producers** says the hardest thing is [knowing where to start](https://www.edmprod.com/music-production-struggles/). That is a matter of design more than of measurement, so it is not on the list, but it is the largest single complaint found.
