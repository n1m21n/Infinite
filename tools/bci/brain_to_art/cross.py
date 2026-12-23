# Catch check: teach on day 1's recordings, test on day 2's (different recordings, so telling recordings apart can't help).
import numpy as np, sys, subprocess, json, os
sys.path.insert(0, '.'); from exp import Translator, load, emb_lat6, norm_fit
from bm import brain_model_classic
rng = np.random.default_rng(2)
TASKS = ['eyesopen', 'eyesclosed', 'mathematic']
LOOK3 = np.array([[0.58, 0.1, 0.6, 0.6], [0.08, 0.9, 0.2, 0.3], [0.33, 0.3, 0.95, 0.5]])
def run(sub, ses_tag):
    xs = [np.load(f'../ds/sub-{sub}{ses_tag}_{t}.npy') for t in TASKS]; x = np.concatenate(xs); seglen = len(xs[0])
    csv = f'/tmp/c_{sub}{ses_tag}.csv'; np.savetxt(csv, x, fmt='%.3f', delimiter=','); out = f'X{sub}{ses_tag}.bin'
    subprocess.run(['./dump', 'csv', csv, out], check=True); os.remove(csv)
    t, _, pins, _ = load(out); nf = len(t); samp = np.minimum((np.arange(nf) + 1) * 12 - 1, len(x) - 1)
    return emb_lat6(pins), brain_model_classic(x, nf), samp // seglen, (samp % seglen) / seglen
res = {}
for sub in ['01', '02', '03', '04', '05', '06']:
    L1, B1, y1, p1 = run(sub, ''); L2, B2, y2, p2 = run(sub, '_session2')
    teach = (p1 > 0.1); test = p2 > 0.05
    r = {}
    for name, Z1, Z2, sig in [('today', L1, L2, 0.35), ('new', B1, B2, None)]:
        if sig is None: nz = norm_fit(Z1[teach]); Z1, Z2 = nz(Z1), nz(Z2)
        for K in (3, 10):
            a3, a2 = [], []
            for rep in range(20):
                idx = np.concatenate([rng.choice(np.where(teach & (y1 == c))[0], K, replace=False) for c in range(3)])
                y, _ = Translator(sig).fit(Z1[idx], LOOK3[y1[idx]]).predict(Z2[test])
                pred = np.argmin(((y[:, None] - LOOK3[None]) ** 2).sum(-1), 1); yt = y2[test]
                a3.append(np.mean([(pred[yt == c] == c).mean() for c in range(3)]))
                m = yt < 2; q = np.argmin(((y[m][:, None] - LOOK3[None, :2]) ** 2).sum(-1), 1)
                a2.append(np.mean([(q[yt[m] == c] == c).mean() for c in range(2)]))
            r[f'{name}_K{K}_3way'] = round(float(np.mean(a3)), 3); r[f'{name}_K{K}_eyes'] = round(float(np.mean(a2)), 3)
    res[sub] = r; print(sub, r, flush=True)
json.dump(res, open('cross_results.json', 'w'), indent=1)
keys = list(next(iter(res.values())).keys()); print('MEAN', {k: round(float(np.mean([res[s][k] for s in res])), 3) for k in keys})
