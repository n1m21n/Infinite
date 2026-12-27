# Release 2.5.0 handoff, 27 Dec 2026

## Branches

| Branch | State |
|---|---|
| `main` | has the 1,024 part limit and the modulation link fix (merged 27 Dec) |
| `claude/magical-gates-v3sndq` | undo keeps everything. Built and tested on Linux. See `docs/plans/undo-keeps-everything/HANDOFF.md` |
| `bugfix/research-repairs` | bug repairs from the research. Tested on Linux. See `docs/project/REPAIRS_HANDOFF.md` |
| `bugfix/release-2.5.0-prep` | version 2.5.0 and `docs/release/release-notes-2.5.0.md` |

## Order to finish

1. Done: Build green on all three branches (Mac, Windows, Linux), 27 Dec. The three merge with no conflicts, and the
   combined tree adds no self-test failures to the noise listed below.
2. The owner's yes, then merge undo, repairs and this branch into main. Check the release notes against what was merged.
3. Watch main's own Build go green.
4. On the Mac:
   - run the macOS installers workflow, then publish the v2.5.0 release with the notes (a cloud session gets a 403);
   - test undo in Ableton: record notes in Note Capturer, delete the plugin, press undo, press Play;
   - check Live asks to save after an edit inside Infinite;
   - listen to brass, clarinet, string and Membrane;
   - open a 3D scene (no cloud machine can run the Metal shaders or the 1,024 part limit on a GPU);
   - try the Draw node and a recording node, save, close, open.

Website: left alone at the owner's ask. Its lint is red on main (brand colours).

## Known noise, not regressions

In a cloud container, the same on plain main: SHOWSETTEST, SHOWSAFETYTEST and ARRANGESAMPLEEXPORTTEST need a sound
device; SYNTHAUDIT flags PaulStretch; COMPAUDIT flags fluid divergence; VIEW2DTEST runs out of memory; TEXTMOVETEST,
AUDIOPARAMSWEEPTEST (16 Video and VMPC params) and VIDEOEXACTTEST (1 seek of 7) fail.
