# One-shot calibration: the person listens to ONE known loop for one run (~5 min here; we also try only its first 20/60 s).
# Variant own1: pattern from that run alone. Variant mix: other people's pattern, re-turned to this person's timing per harmonic.
import sys, glob, os, numpy as np
ALL = np.array([1, 2, 4, 5, 7, 8, 10])
C = {os.path.basename(f)[:-4]: dict(np.load(f)) for f in sorted(glob.glob(sys.argv[1] + '/sub-*.npz'))}
subs = sorted(C)
def rot(c): return np.exp(-2j * np.pi * ALL * c / 3)
def runs(sid, v): return [(int(k.split('|')[2][3:]), int(k.split('|')[3][4:]), E) for k, E in C[sid].items() if k.startswith(v + '|so1')]
def decide(z, a, b): return int(np.argmax([np.real(np.sum(np.conj(a * rot(c)) * (z - b))) for c in range(3)]))
for v in ('muse4', 'all64'):
    others = {s: np.mean([E.mean(0) * np.conj(rot(t)) for _, t, E in runs(s, v)], 0) for s in subs}
    for cal_s in (20, 60, 'full'):
        for variant in ('own1', 'mix'):
            res = {W: [] for W in (2, 5, 10, 20)}
            for sid in subs:
                R = runs(sid, v); b = np.mean([E.mean(0) for _, _, E in R], 0)  # unlabeled mean of all listening
                ax = np.mean([others[o] / np.linalg.norm(others[o]) for o in subs if o != sid], 0)
                for cal_run, cal_t, cal_E in R:  # each run in turn serves as the calibration run
                    n_cal = len(cal_E) if cal_s == 'full' else int(cal_s / 0.54)
                    a1 = (cal_E[:n_cal].mean(0) - b) * np.conj(rot(cal_t))
                    if variant == 'mix':  # keep the crowd's shape, take this person's timing (phase) per harmonic
                        ph = np.angle(np.sum(np.conj(ax) * a1, 0)); a = ax * np.exp(1j * ph)
                    else: a = a1
                    for W in res:
                        n = int(round(W / 0.54)); h = t_ = 0
                        for run, task, E in R:
                            if run == cal_run: continue
                            for s in range(0, len(E) - n + 1, n): h += decide(E[s:s + n].mean(0), a, b) == task; t_ += 1
                        res[W].append(h / t_)
            print(v, f'calibration {cal_s}s', variant, {f'{W}s': f'{np.mean(x)*100:.0f}%' for W, x in res.items()})
