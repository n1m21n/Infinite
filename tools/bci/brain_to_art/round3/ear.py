# Which of two talkers is attended? Linear backward decoder (rebuild the attended voice's loudness from EEG, 0-250 ms lags),
# leave-one-trial-out per person, then compare the rebuilt envelope with both voices in short windows.
# Leak check by design: both voices always play, so pickup of the audio cannot favour the attended one.
import sys, glob, json, numpy as np, scipy.io as sio
FS = 20; LAGS = np.arange(0, 6)  # 0..250 ms
SETS = {'muse_like(Fp1,Fp2,M1,M2)': ['Fp1', 'Fp2', 'M1', 'M2'], 'behind_ears(M1,M2)': ['M1', 'M2'],
        'around_ear(19)': [f'cE{s}{i}' for s in 'LR' for i in range(1, 11)], 'in_ear(12)': [f'E{s}{x}' for s in 'LR' for x in 'ABCEIT'],
        'scalp(29)': None, 'eog_like(Fp1-cr)': ['Fp1-cr']}
def lag(X):
    return np.concatenate([np.r_[X[l:], np.zeros((l, X.shape[1]))] for l in LAGS], 1)  # EEG 0-250 ms AFTER the sound
out = {}
for f in sorted(glob.glob(sys.argv[1] + '/dataSubject*.mat'), key=lambda s: int(s.split('Subject')[1][:-4])):
    m = sio.loadmat(f, squeeze_me=True); ch = list(m['channels']); sid = f.split('data')[1][:-4]
    att = m['attSpeaker'].astype(int) - 1; vid = m['videoCondition'].astype(int)
    for name, sel in SETS.items():
        nanf = np.mean([np.isnan(t).mean(0) for t in m['eegTrials']], 0)  # rejected data is NaN in this release
        want = list(range(29)) if sel is None else [ch.index(c) for c in sel if c in ch]
        idx = [i for i in want if nanf[i] < 0.3]
        if not idx or (name.startswith(('muse', 'behind')) and len(idx) < len(want)): continue
        Xs, Ys, Us = [], [], []
        for k, t in enumerate(m['eegTrials']):
            X = t[:, idx].astype(float)
            if name.startswith('muse'):  # Muse reads against a forehead reference: use the mean of Fp1, Fp2 as Fpz
                ref = X[:, :2].mean(1, keepdims=True); X = np.c_[X[:, 0:1] - X[:, 1:2], X[:, 2:] - ref]  # Fp1-Fp2 and mastoids vs forehead
            X = (X - np.nanmean(X, 0)) / (np.nanstd(X, 0) + 1e-9); X = np.nan_to_num(X); env = m['envelopes'][k].astype(float); env = (env - env.mean(0)) / env.std(0)
            Xs.append(lag(X)); Ys.append(env[:, att[k]]); Us.append(env)
        for W in (5, 10, 30, 60):
            n = W * FS; res = {0: [0, 0], 1: [0, 0]}
            for k in range(len(Xs)):
                A = np.vstack([Xs[j] for j in range(len(Xs)) if j != k]); y = np.concatenate([Ys[j] for j in range(len(Xs)) if j != k])
                R = A.T @ A; lam = 1e-2 * np.trace(R) / len(R); w = np.linalg.solve(R + lam * np.eye(len(R)), A.T @ y)
                rec = Xs[k] @ w
                for s in range(0, len(rec) - n + 1, n):
                    c = [np.corrcoef(rec[s:s + n], Us[k][s:s + n, i])[0, 1] for i in (0, 1)]
                    res[vid[k]][0] += int(np.argmax(c) == att[k]); res[vid[k]][1] += 1
            out.setdefault(sid, {})[f'{name}|{W}s'] = {'crosshair': res[0][0] / res[0][1], 'video': res[1][0] / res[1][1], 'n': [res[0][1], res[1][1]]}
    print(sid, {k: round(v['crosshair'], 2) for k, v in out.get(sid, {}).items() if k.endswith('|30s')}, flush=True)
json.dump(out, open(sys.argv[2], 'w'), indent=1)
subs = sorted(out)
print('\nMEAN over', len(subs), 'people (chance 50%). crosshair = no face on screen; video = attended talker\'s face shown')
keys = sorted({k for s in subs for k in out[s]}, key=lambda k: (k.split('|')[0], int(k.split('|')[1][:-1])))
for key in keys:
    have = [s for s in subs if key in out[s]]
    a = np.array([out[s][key]['crosshair'] for s in have]); b = np.array([out[s][key]['video'] for s in have])
    print(f'{key:34s} crosshair {a.mean()*100:5.1f}% [{a.min()*100:3.0f}-{a.max()*100:3.0f}]  video {b.mean()*100:5.1f}%  people {len(have)}')
