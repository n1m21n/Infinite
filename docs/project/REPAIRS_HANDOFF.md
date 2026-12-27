# Research repairs, 27 Dec 2026

Branch `bugfix/research-repairs`, from main. Repairs only, no studies. Merged into main on 27 Dec with the owner's yes.

| Repair | Checked (Linux) |
|---|---|
| Menu choices written by name are set when a piece opens | `tests/headless/session/test_repairs.py` passes |
| A measurement or second render starts clean (carried-over state) | same test passes |
| Predictive Notes note length no longer follows the audio buffer | `INFINITE_NOTEAUDIT=1 INFINITE_NOTEAUDIT_ONLY=LENGTH`: 9600 samples at block 128, 512, 2048 |
| Field: one line means the same as control, sound, point, picture | `tests/headless/field/test_one_meaning.py` passes; all Field self-tests pass |
| Play from the start starts over, as an export does | second play matched the first for 9 of 13 practice pieces (see below) |

Play from the start: measured with the research branch's take recorder, added for the run only and not committed. The
pieces that still differ are the two BCI ones (random signal) and `first-sound` and `utility`, whose second play is not
quite the export.


Behaviour changes to know: some saved Field patches now look or sound different (that is the repair), and Field sound
kernels cost about 7 % more. A control's expression still refuses a result that is too big, as before.
