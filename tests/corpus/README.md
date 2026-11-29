# Regression corpus

Every new bug signature a fuzz lane finds (chain, param) is shrunk with
`tools/hunt/shrink.py` and kept here as `<lane>/<sig>.inf` (`<sig>.audio.inf`
for a sound patch). `tools/hunt/hunt.py run corpus` replays all of them in the
push tier: validate, then two renders or two audio summaries, failing on a
crash, timeout, NaN, a peak over 1000 or two runs that differ.

When the bug is fixed the file stays: it is now the test that keeps it fixed.
Add one by hand with `hunt.py corpus add FILE --lane L --kind audio|frame`.
