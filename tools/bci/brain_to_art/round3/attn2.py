# Rotation model: attended stream c adds a_h * exp(-2i pi h c / 3) at harmonic h of the 540 ms cycle.
# One pattern a (per sensor) serves all three choices. Train it on the person's other runs, or on OTHER people (zero calibration).
import sys, glob, os, json, numpy as np
from scipy.stats import binomtest
ALL = np.array([1, 2, 4, 5, 7, 8, 10])
C = {os.path.basename(f)[:-4]: dict(np.load(f)) for f in sorted(glob.glob(sys.argv[1] + '/sub-*.npz'))}
subs = sorted(C); H = np.array([int(h) for h in sys.argv[3].split(",")]) if len(sys.argv) > 3 else np.array([1, 2, 4, 5, 7, 8, 10])
def rot(c): return np.exp(-2j * np.pi * H * c / 3)  # (2,)
def runs(sid, v, so):
    out = []
    for k, E in C[sid].items():
        p = k.split('|')
        if p[0] == v and p[1] == f'so{so}': out.append((int(p[2][3:]), int(p[3][4:]), E[:, :, np.isin(ALL, H)]))
    return out
def pattern(rs):  # rs: list of (run, task, E); returns a (ch x 2) and base
    m = [(t, E.mean(0)) for _, t, E in rs]
    a = np.mean([M * np.conj(rot(t)) for t, M in m], 0)  # undo each run's rotation, average
    b = np.mean([M for t, M in m], 0)
    return a, b
def decide(z, a, b):
    return int(np.argmax([np.real(np.sum(np.conj(a * rot(c)) * (z - b))) for c in range(3)]))
def itr(p, n=3, sec=1):
    if p <= 1 / n: return 0.0
    bits = np.log2(n) + p * np.log2(p) + (1 - p) * np.log2((1 - p) / (n - 1)); return bits * 60 / sec
Ws = (1, 2, 3, 5, 10, 20)
out = {}
for v in ('muse4', 'all64', 'eog2'):
    for so in (1, 0):
        for mode in ('own_runs', 'other_people', 'other_people_base0'):
            acc = {W: [] for W in Ws}; cnt = {W: [0, 0] for W in Ws}
            for sid in subs:
                R = runs(sid, v, so)
                if mode != 'own_runs':
                    pats = []
                    for o in subs:
                        if o == sid: continue
                        a, b = pattern(runs(o, v, so)); pats.append(a / (np.linalg.norm(a) + 1e-12))
                    a_x = np.mean(pats, 0)
                for W in Ws:
                    n = max(1, int(round(W / 0.54))); h = t_ = 0
                    for run, task, E in R:
                        if mode == 'own_runs': a, b = pattern([r for r in R if r[0] != run])
                        else:
                            a = a_x
                            b = 0 if mode == 'other_people_base0' else np.mean([E2.mean(0) for _, _, E2 in R], 0)  # person's own unlabeled mean
                        for s in range(0, len(E) - n + 1, n):
                            h += decide(E[s:s + n].mean(0), a, b) == task; t_ += 1
                    acc[W].append(h / t_); cnt[W][0] += h; cnt[W][1] += t_
            for W in Ws:
                A = np.array(acc[W]); p = binomtest(cnt[W][0], cnt[W][1], 1 / 3, alternative='greater').pvalue
                out[f'{v}|standards_only={bool(so)}|{mode}|{W}s'] = dict(mean=float(A.mean()), min=float(A.min()), max=float(A.max()), n_above_45=int((A > .45).sum()), pooled_p=float(p), itr_bits_min=itr(A.mean(), sec=W), per_sub=[round(x, 2) for x in A])
for k, r in out.items():
    if 'standards_only=True' in k: print(f"{k:55s} {r['mean']*100:5.1f}%  [{r['min']*100:4.0f}-{r['max']*100:4.0f}]  >45%: {r['n_above_45']}/{len(subs)}  p {r['pooled_p']:.1e}  ITR {r['itr_bits_min']:.1f} b/min")
json.dump(out, open(sys.argv[2], 'w'), indent=1)
