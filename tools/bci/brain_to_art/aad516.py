# Choose between two sounds playing at once, read from the Muse spots only (OpenNeuro ds003516, CC0).
# usage: python3 -I aad516.py E516DIR STIMDIR   (STIMDIR holds sig1_k.mat sig2_k.mat, k=1..5, and participants.tsv)
import sys, glob, json, numpy as np, scipy.io as sio, csv
from scipy.signal import hilbert, butter, sosfiltfilt, resample_poly
E, S = sys.argv[1], sys.argv[2]
FS = 62.5; LAGS = np.arange(0, 20)  # 0 to ~300 ms
part = {r['participant_id']: r for r in csv.DictReader(open(f'{S}/participants.tsv'), delimiter='\t')}
def env(x):
    e = np.abs(hilbert(x)); e = sosfiltfilt(butter(3, 8, 'low', fs=500, output='sos'), e)
    e = resample_poly(e, 125, 1000)  # 500 -> 62.5 Hz
    return (e - e.mean()) / e.std()
ENV = {(s, k): env(sio.loadmat(f'{S}/sig{s}_{k}.mat')[f'sig{s}'][:, 0]) for s in (1, 2) for k in range(1, 6)}
# Muse proxies: nearest cap electrodes to AF7 AF8 TP9 TP10 (cap: x front, y unknown sign; unit sphere)
EL = {}
for r in csv.DictReader(open(f'{S}/electrodes.tsv'), delimiter='\t'): EL[r['name']] = np.array([float(r['x']), float(r['y']), float(r['z'])])
import mne
mont = mne.channels.make_standard_montage('standard_1005').get_positions()['ch_pos']
def target(n):
    p = np.array(mont[n]); p = p / np.linalg.norm(p); return np.array([p[1], -p[0], p[2]])  # mne: x right, y front -> cap x front, y left/right
MUSE = {}
def near(t): return min(EL, key=lambda e: np.linalg.norm(EL[e] / np.linalg.norm(EL[e]) - t))
for n, m in (('AF7', 'AF8'), ('TP9', 'TP10')):
    t = target(n); MUSE[n] = near(t); MUSE[m] = near(t * np.array([1, -1, 1]))  # left/right sign of the cap is unknown; only the pairing matters
print('Muse-spot proxies', MUSE, flush=True)
def lagmat(X):  # (T, C) -> (T, C*L)
    T, C = X.shape; out = np.zeros((T, C * len(LAGS)), np.float32)
    for i, l in enumerate(LAGS): out[l:, i * C:(i + 1) * C] = X[:T - l]
    return out
subs = []
for f in sorted(glob.glob(f'{E}/sub-*.npz')):
    sid = f.split('/')[-1][:-4]
    if part[sid]['incl'] != 'incl': continue
    d = np.load(f); subs.append((sid, part[sid]['attended_ch'], part[sid]['cond_order'], d['x'], d['names'], d['start']))
print(len(subs), 'people', flush=True)
def cond_of(order, b): return 'O' if b == 0 else order[b - 1].replace('O', 'O')  # block 1 omni, then the order string (first four letters)
def blocks(sub, chans, sig_att):
    sid, att, order, x, names, st = sub; idx = [list(names).index(c) for c in chans]; out = []
    for b in range(5):
        a = int(round((st[b] + 0.5) * FS)); n = len(ENV[(1, b + 1)]) - 200  # audio starts ~0.5 s after the trigger (found by scanning shifts)
        seg = x[a:a + n][:, idx]
        n = min(n, len(seg)); seg = (seg[:n] - seg[:n].mean(0)) / (seg[:n].std(0) + 1e-9)
        ea, eu = ENV[(sig_att, b + 1)][:n], ENV[(3 - sig_att, b + 1)][:n]
        out.append((cond_of(order, b), lagmat(seg), ea, eu))
    return out
def ridge(XtX, Xty, lam): return np.linalg.solve(XtX + lam * np.trace(XtX) / len(XtX) * np.eye(len(XtX)), Xty)
def wins(pred, ea, eu, W):
    n = int(W * FS); acc = []
    for a in range(0, len(pred) - n + 1, n):
        p = pred[a:a + n]; ca = np.corrcoef(p, ea[a:a + n])[0, 1]; cu = np.corrcoef(p, eu[a:a + n])[0, 1]; acc.append(ca > cu)
    return acc
def bits(p, N=2):
    p = min(max(p, 1e-6), 1 - 1e-6); return np.log2(N) + p * np.log2(p) + (1 - p) * np.log2((1 - p) / (N - 1))
WIN = (10, 20, 30, 60); res = {}
def run(setname, chans, mapping):
    def blk(sub):
        sig = mapping if sub[1] == 'left' else 3 - mapping; return blocks(sub, chans, sig)
    XX, Xy = {}, {}
    for sub in subs:
        bl = blk(sub); XX[sub[0]] = [l.T @ l for _, l, _, _ in bl]; Xy[sub[0]] = [l.T @ a for _, l, a, _ in bl]
    TX = sum(sum(v) for v in XX.values()); Ty = sum(sum(v) for v in Xy.values())
    for sub in subs:
        s = sub[0]; bl = blk(sub); own = (sum(XX[s]), sum(Xy[s]))
        for mode in ('other_people', 'own_teaching'):
            for bi, (c, L, ea, eu) in enumerate(bl):
                if mode == 'other_people': w = ridge(TX - own[0], Ty - own[1], 1.0)
                else: w = ridge(own[0] - XX[s][bi], own[1] - Xy[s][bi], 1.0)
                pred = L @ w
                for W in WIN: res.setdefault((setname, mapping, mode, c, W), {}).setdefault(s, []).extend(wins(pred, ea, eu, W))
# audiobook 1 is the left ear: people told 'left' have sig1 as the attended book (confirmed: right-attenders decode sig2 3x better)
for setname, chans in (('muse4', list(MUSE.values())), ('lab45', [str(n) for n in subs[0][4]])):
    LAGS = np.arange(0, 20) if setname == 'muse4' else np.arange(0, 20, 2)
    run(setname, chans, 1)
out = {}
for k, d in res.items():
    per = np.array([np.mean(v) for v in d.values()]); out['|'.join(map(str, k))] = [round(float(per.mean()), 3), round(float(np.median(per)), 3), round(float((per > 0.5).mean()), 2), len(per)]
    if k[4] in (10, 30): print(k, out['|'.join(map(str, k))], flush=True)
json.dump(out, open('results/aad516_results.json', 'w'), indent=1)
