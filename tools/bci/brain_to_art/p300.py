# Does a real Muse catch the brain's reaction to an odd note (auditory P300)? NeuroTechX eeg-notebooks (BSD-3), 1 person.
import numpy as np, glob, json
from scipy.signal import butter, sosfiltfilt
FS = 256; CH = [1, 2, 3, 4]
E, Y, G = [], [], []
for gi, f in enumerate(sorted(glob.glob('/home/user/ext/eegnb/data/auditory/P300/*/*/*.csv*'))):
    d = np.genfromtxt(f, delimiter=',', skip_header=1); x = d[:, CH]; m = d[:, -1]
    x = sosfiltfilt(butter(4, [1, 12], 'bandpass', fs=FS, output='sos'), x - x.mean(0), axis=0)
    for i in np.where(m > 0)[0]:
        if i - 26 > 0 and i + 205 < len(x):
            ep = x[i - 26:i + 205] - x[i - 26:i].mean(0)
            if np.abs(ep).max() > 100: continue  # drop blink/move epochs
            E.append(ep); Y.append(int(m[i] == 2)); G.append(gi)
E, Y, G = np.array(E), np.array(Y), np.array(G); t = (np.arange(E.shape[1]) - 26) / FS
print('epochs', len(Y), 'odd', Y.sum())
diff = E[Y == 1].mean(0) - E[Y == 0].mean(0)
for c, n in enumerate(['TP9', 'AF7', 'AF8', 'TP10']):
    k = np.argmax(np.abs(diff[:, c] * (t > 0.2))); print(n, 'largest odd-minus-normal %.1f uV at %.0f ms' % (diff[k, c], t[k] * 1000))
# features: mean amplitude in 50 ms bins from 100 to 700 ms, 4 sensors
bins = [(a, a + 0.05) for a in np.arange(0.1, 0.7, 0.05)]
F = np.array([[ep[(t >= a) & (t < b), c].mean() for c in range(4) for a, b in bins] for ep in E])
res = {}
for navg in (1, 3, 5, 8):
    acc = []
    for g in np.unique(G):
        tr, te = G != g, G == g
        X, y = F[tr], Y[tr]; mu0, mu1 = X[y == 0].mean(0), X[y == 1].mean(0)
        C = np.cov(X.T); C = 0.9 * C + 0.1 * np.trace(C) / len(C) * np.eye(len(C)); w = np.linalg.solve(C, mu1 - mu0); b = -w @ (mu0 + mu1) / 2
        s = F[te] @ w + b; yt = Y[te]; rng = np.random.default_rng(g)
        # a "choice": which of two streams holds the odd notes, after hearing navg notes of each
        for _ in range(300):
            a1 = rng.choice(np.where(yt == 1)[0], navg); a0 = rng.choice(np.where(yt == 0)[0], navg)
            acc.append(s[a1].mean() > s[a0].mean())
    res[f'notes_{navg}'] = round(float(np.mean(acc)), 3)
print(res); json.dump(res, open('p300_results.json', 'w'))
