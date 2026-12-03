#!/usr/bin/env python3
"""Pick the fixed C5 test subset from VocalSet's member list (members.txt).

Rule: singers female1-5 and male1-5; for each, the alphabetically first clip of
excerpts/straight, excerpts/vibrato, scales/straight and scales/vocal_fry.
Usage: select_subset.py members.txt [--held-out] > subset.txt

--held-out: the singers the method was never tuned or measured on (female6-9, male6-11), same four
kinds; a singer missing a kind is skipped for that kind.
"""
import sys

held_out = "--held-out" in sys.argv
singers = ([f"female{i}" for i in range(6, 10)] + [f"male{i}" for i in range(6, 12)] if held_out else
           [f"female{i}" for i in range(1, 6)] + [f"male{i}" for i in range(1, 6)])
kinds = ["excerpts/straight", "excerpts/vibrato", "scales/straight", "scales/vocal_fry"]
names = sorted(l.split("\t")[0] for l in open(sys.argv[1])
               if l.split("\t")[0].endswith(".wav") and "__MACOSX" not in l)
for s in singers:
    for k in kinds:
        hit = [n for n in names if f"/{s}/{k}/" in n]
        if not hit:
            if held_out:
                print(f"skip {s} {k}", file=sys.stderr)
                continue
            sys.exit(f"missing {s} {k}")
        print(hit[0])
