# Lab recordings (wet gel, 50 people incl. Parkinson's) read only at the 4 Muse spots, re-referenced to forehead
# (Fp1+Fp2)/2 like a Muse. Question: is the "that one" reaction readable for most people when contact is good?
import numpy as np, glob, json, sys
from scipy.signal import butter, sosfiltfilt
FS = 256; t = (np.arange(231) - 26) / FS; bins = [(a, a + 0.05) for a in np.arange(0.1, 0.7, 0.05)]
ODD = int(sys.argv[1]) if len(sys.argv) > 1 else 200
def load(f, montage):
    z = np.load(f); x = z['x'].astype(np.float64); ch = list(z['chans'])
    ref = (x[:, ch.index('Fp1')] + x[:, ch.index('Fp2')]) / 2
    if montage == 'muse': X = np.stack([x[:, ch.index(c)] - ref for c in ('TP9', 'AF7', 'AF8', 'TP10')], 1)
    else: X = (x[:, ch.index('Pz')] - (x[:, ch.index('TP9')] + x[:, ch.index('TP10')]) / 2)[:, None]   # classic lab spot
    X = sosfiltfilt(butter(4, [1, 12], 'bandpass', fs=FS, output='sos'), X - X.mean(0), axis=0)
    Ep, Y = [], []
    for o, c in zip(z['onset'], z['code']):
        if c not in (ODD, 201): continue
        i = int(round(o * FS))
        if i - 26 < 0 or i + 205 > len(X): continue
        ep = X[i - 26:i + 205] - X[i - 26:i].mean(0)
        if np.abs(ep).max() > 100: continue
        Ep.append(ep); Y.append(int(c == ODD))
    Ep = np.array(Ep); F = np.array([[ep[(t >= a) & (t < b), c].mean() for c in range(Ep.shape[2]) for a, b in bins] for ep in Ep])
    return F, np.array(Y), Ep
def lda(X, y):
    mu0, mu1 = X[y == 0].mean(0), X[y == 1].mean(0); C = np.cov(X.T); C = 0.8 * C + 0.2 * np.trace(C) / len(C) * np.eye(len(C))
    w = np.linalg.solve(C, mu1 - mu0); return w, -w @ (mu0 + mu1) / 2
def choice(s, y, n, rng, k=400):
    a1, a0 = np.where(y == 1)[0], np.where(y == 0)[0]
    return float(np.mean([s[rng.choice(a1, n)].mean() > s[rng.choice(a0, n)].mean() for _ in range(k)]))
files = sorted(glob.glob('/home/user/bcitest/odd/sub-*.npz'))
res = {}
for montage in ('muse', 'lab_Pz'):
    D = {f.split('/')[-1][:7]: load(f, montage) for f in files}
    D = {k: v for k, v in D.items() if v[1].sum() >= 15}
    own, cross, peaks = {}, {}, []
    for name, (F, Y, Ep) in D.items():
        rng = np.random.default_rng(0); folds = np.arange(len(Y)) % 5; s = np.zeros(len(Y))
        for k in range(5):
            w, b = lda(F[folds != k], Y[folds != k]); s[folds == k] = F[folds == k] @ w + b
        own[name] = [choice(s, Y, n, rng) for n in (1, 4, 8)]
        Fo = np.concatenate([v[0] for k2, v in D.items() if k2 != name]); yo = np.concatenate([v[1] for k2, v in D.items() if k2 != name])
        w, b = lda(Fo, yo); cross[name] = [choice(F @ w + b, Y, n, rng) for n in (1, 4, 8)]
        d = Ep[Y == 1].mean(0) - Ep[Y == 0].mean(0); peaks.append(d[(t > .25) & (t < .55)].mean(0))
    O, C = np.array(list(own.values())), np.array(list(cross.values()))
    res[montage] = {'people': len(D), 'own_teaching_mean_1_4_8': O.mean(0).round(3).tolist(), 'own_share_over_80pct_at_8': round(float((O[:, 2] > .8).mean()), 2),
                    'no_teaching_mean_1_4_8': C.mean(0).round(3).tolist(), 'no_teaching_share_over_80pct_at_8': round(float((C[:, 2] > .8).mean()), 2),
                    'mean_reaction_uV': np.mean(peaks, 0).round(2).tolist(), 'per_person_own_8': {k: round(v[2], 2) for k, v in own.items()}}
    print(montage, {k: v for k, v in res[montage].items() if k != 'per_person_own_8'}, flush=True)
json.dump(res, open(f'/home/user/bcitest/odd/odd_lab_{ODD}.json', 'w'), indent=1)
