# Odd-event brain reaction (P300) on a real Muse, many people. Within person (leave one recording out) and
# across people (no teaching at all for the new person: trained on everyone else).
import numpy as np, glob, json, sys
from scipy.signal import butter, sosfiltfilt
FS = 256; CH = [1, 2, 3, 4]
t = (np.arange(231) - 26) / FS; bins = [(a, a + 0.05) for a in np.arange(0.1, 0.7, 0.05)]
def epochs(folder):
    E, Y, G = [], [], []
    for gi, f in enumerate(sorted(glob.glob(folder + '/*/*.csv*'))):
        d = np.genfromtxt(f, delimiter=',', skip_header=1); x = d[:, CH]; m = d[:, -1]
        x = sosfiltfilt(butter(4, [1, 12], 'bandpass', fs=FS, output='sos'), x - x.mean(0), axis=0)
        for i in np.where(m > 0)[0]:
            if i - 26 > 0 and i + 205 < len(x):
                ep = x[i - 26:i + 205] - x[i - 26:i].mean(0)
                if np.abs(ep).max() > 100: continue
                E.append(ep); Y.append(int(m[i] == 2)); G.append(gi)
    E = np.array(E); F = np.array([[ep[(t >= a) & (t < b), c].mean() for c in range(4) for a, b in bins] for ep in E])
    return F, np.array(Y), np.array(G), E
def lda(X, y):
    mu0, mu1 = X[y == 0].mean(0), X[y == 1].mean(0); C = np.cov(X.T); C = 0.9 * C + 0.1 * np.trace(C) / len(C) * np.eye(len(C))
    w = np.linalg.solve(C, mu1 - mu0); return w, -w @ (mu0 + mu1) / 2
def choice_acc(s, y, navg, rng, n=400):
    a1 = np.where(y == 1)[0]; a0 = np.where(y == 0)[0]
    return np.mean([s[rng.choice(a1, navg)].mean() > s[rng.choice(a0, navg)].mean() for _ in range(n)])
kind = sys.argv[1]  # visual or auditory
subs = sorted(glob.glob(f'/home/user/ext/eegnb/data/{kind}/P300/subject*'))
D = {s.split('/')[-1]: epochs(s) for s in subs}
res = {}
for name, (F, Y, G, E) in D.items():
    r = {'events': int(len(Y)), 'odd': int(Y.sum())}
    diff = E[Y == 1].mean(0) - E[Y == 0].mean(0); win = (t > 0.25) & (t < 0.55)
    r['peak_uV_TP9_AF7_AF8_TP10'] = [round(float(diff[win, c][np.argmax(np.abs(diff[win, c]))]), 1) for c in range(4)]
    rng = np.random.default_rng(0)
    if len(np.unique(G)) > 1:
        for navg in (1, 5, 8):
            acc = []
            for g in np.unique(G):
                tr, te = G != g, G == g
                if Y[te].sum() < 2: continue
                w, b = lda(F[tr], Y[tr]); acc.append(choice_acc(F[te] @ w + b, Y[te], navg, rng))
            r[f'own_teaching_{navg}'] = round(float(np.mean(acc)), 3)
    # across people: train on all others
    Xo = np.concatenate([D[o][0] for o in D if o != name]); yo = np.concatenate([D[o][1] for o in D if o != name])
    w, b = lda(Xo, yo)
    for navg in (1, 5, 8): r[f'no_teaching_{navg}'] = round(float(choice_acc(F @ w + b, Y, navg, rng)), 3)
    res[name] = r; print(name, r, flush=True)
json.dump(res, open(f'erp_{kind}_results.json', 'w'), indent=1)
for k in ('own_teaching_8', 'no_teaching_1', 'no_teaching_5', 'no_teaching_8'):
    v = [r[k] for r in res.values() if k in r]; print('MEAN', k, round(float(np.mean(v)), 3), 'n', len(v))
