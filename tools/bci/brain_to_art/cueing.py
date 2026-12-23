# "Attend left or right without moving": covert attention on a real Muse, 69 people (NeuroTechX cueing, BSD-3).
# Cue 1 = left, 2 = right. Window 0.4-1.4 s after cue, before the target. Separate brain (alpha/beta power)
# from eye (slow front-sensor drift, a glance) so we know which one carries it.
import numpy as np, glob, json
from scipy.signal import butter, sosfiltfilt, welch
FS = 256; ROOT = '/home/user/ext/eegnb/data/visual/cueing'
def feats(folder):
    B, Eye, Y, S = [], [], [], []
    for f in sorted(glob.glob(folder + '/*/*.csv*')):
        d = np.genfromtxt(f, delimiter=',', skip_header=1)
        if d.ndim < 2 or len(d) < FS * 10: continue
        x = d[:, 1:5] - d[:, 1:5].mean(0); m = d[:, -1]; ses = 1 if 'session1' in f else 2
        xb = sosfiltfilt(butter(4, [1, 40], 'bandpass', fs=FS, output='sos'), x, axis=0)
        xs = sosfiltfilt(butter(2, [0.2, 4], 'bandpass', fs=FS, output='sos'), x, axis=0)
        for i in np.where((m == 1) | (m == 2))[0]:
            a, b = i + int(0.4 * FS), i + int(1.4 * FS)
            if b >= len(x): continue
            seg = xb[a:b]
            if np.abs(seg).max() > 150: continue
            fr, P = welch(seg, FS, nperseg=128, axis=0)
            band = lambda lo, hi: np.log(P[(fr >= lo) & (fr < hi)].mean(0))
            al, be, th = band(8, 13), band(13, 30), band(4, 8)
            B.append(np.r_[al, be, th, al[3] - al[0], be[3] - be[0]])          # brain power + right-left difference
            e = xs[a:b] - xs[i - int(0.2 * FS):i].mean(0) if i > FS else xs[a:b]
            Eye.append(np.r_[e.mean(0), e[:, 2].mean() - e[:, 1].mean()])     # slow front drift = eye turn
            Y.append(int(m[i] == 2)); S.append(ses)
    return np.array(B), np.array(Eye), np.array(Y), np.array(S)
def lda(X, y):
    mu0, mu1 = X[y == 0].mean(0), X[y == 1].mean(0); C = np.cov(X.T); C = 0.8 * C + 0.2 * np.trace(C) / len(C) * np.eye(len(C))
    w = np.linalg.solve(C, mu1 - mu0); return w, -w @ (mu0 + mu1) / 2
def z(X, ref): return (X - ref.mean(0)) / (ref.std(0) + 1e-9)
D = {}
for s in sorted(glob.glob(ROOT + '/subject*')):
    B, E, Y, S = feats(s)
    if len(Y) > 40 and len(np.unique(S)) == 2 and min(Y.sum(), len(Y) - Y.sum()) > 10: D[s.split('/')[-1]] = (B, E, Y, S)
print('usable people', len(D))
res = {'people': len(D)}
for kind, k in (('brain', 0), ('eye', 1), ('both', None)):
    own, cross = [], []
    for name, v in D.items():
        X = np.c_[v[0], v[1]] if k is None else v[k]; Y, S = v[2], v[3]
        tr, te = S == 1, S == 2
        if min(Y[tr].sum(), (1 - Y[tr]).sum()) < 5: continue
        w, b = lda(z(X[tr], X[tr]), Y[tr]); p = (z(X[te], X[tr]) @ w + b) > 0
        own.append(np.mean([(p[Y[te] == c] == c).mean() for c in (0, 1)]))
        Xo = np.concatenate([z(np.c_[o[0], o[1]] if k is None else o[k], np.c_[o[0], o[1]] if k is None else o[k]) for n2, o in D.items() if n2 != name])
        yo = np.concatenate([o[2] for n2, o in D.items() if n2 != name]); w, b = lda(Xo, yo)
        p = (z(X, X) @ w + b) > 0; cross.append(np.mean([(p[Y == c] == c).mean() for c in (0, 1)]))
    own, cross = np.array(own), np.array(cross)
    res[kind] = {'own_teaching_day1_to_day2': round(float(own.mean()), 3), 'own_people_over_65pct': int((own > 0.65).sum()), 'own_n': len(own),
                 'no_teaching_other_people': round(float(cross.mean()), 3), 'cross_over_65pct': int((cross > 0.65).sum())}
    print(kind, res[kind], flush=True)
json.dump(res, open('cueing_results.json', 'w'), indent=1)
