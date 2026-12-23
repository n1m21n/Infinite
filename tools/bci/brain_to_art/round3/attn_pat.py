# Is the attention pattern the same across people? Complex correlation of per-person patterns (harmonic 1 and 2).
import sys, glob, os, numpy as np
ALL = np.array([1, 2, 4, 5, 7, 8, 10])
C = {os.path.basename(f)[:-4]: dict(np.load(f)) for f in sorted(glob.glob(sys.argv[1] + '/sub-*.npz'))}
def pat(sid, v):
    acc = []
    for k, E in C[sid].items():
        p = k.split('|')
        if p[0] == v and p[1] == 'so1':
            t = int(p[3][4:]); acc.append(E.mean(0) * np.conj(np.exp(-2j * np.pi * ALL * t / 3)))
    return np.mean(acc, 0)  # ch x harm
for v in ('muse4', 'all64'):
    P = {s: pat(s, v) for s in C}; S_ = sorted(P)
    for h in (0, 1):
        M = np.array([[np.real(np.vdot(P[a][:, h], P[b][:, h])) / (np.linalg.norm(P[a][:, h]) * np.linalg.norm(P[b][:, h])) for b in S_] for a in S_])
        off = M[~np.eye(len(S_), dtype=bool)]
        print(v, 'harmonic', ALL[h], 'mean cross-person similarity %.2f (1 = identical, 0 = unrelated, -1 = flipped); share positive %.0f%%' % (off.mean(), 100 * (off > 0).mean()))
    if v == 'muse4':
        for s in S_: print(s, 'h1 per sensor (amp, phase deg):', [(round(abs(z), 2), int(np.degrees(np.angle(z)))) for z in P[s][:, 0]])
