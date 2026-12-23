import numpy as np, sys, subprocess, json, os
sys.path.insert(0, '.'); from exp import Translator, load, emb_lat6, norm_fit
from bm import brain_model_classic
rng = np.random.default_rng(1)
TASKS = ['eyesopen', 'eyesclosed', 'mathematic']
LOOK3 = np.array([[0.58, 0.1, 0.6, 0.6], [0.08, 0.9, 0.2, 0.3], [0.33, 0.3, 0.95, 0.5]])
res = {}
for sub in ['01', '02', '03', '04', '05', '06']:
    xs = [np.load(f'../ds/sub-{sub}_{t}.npy') for t in TASKS]
    x = np.concatenate(xs); seglen = len(xs[0])
    csv = f'/tmp/real_{sub}.csv'; np.savetxt(csv, x, fmt='%.3f', delimiter=',')
    subprocess.run(['./dump', 'csv', csv, f'R{sub}.bin'], check=True); os.remove(csv)
    t, _, pins, _ = load(f'R{sub}.bin'); nf = len(t)
    samp = np.minimum((np.arange(nf) + 1) * 12 - 1, len(x) - 1)
    lab = samp // seglen; pos = (samp % seglen) / seglen
    teach_ok = (pos > 0.1) & (pos < 0.5); test = pos > 0.55
    bm = brain_model_classic(x, nf)
    r = {}
    for name, Z, sig in [('today', emb_lat6(pins), 0.35), ('new', bm, None)]:
        if sig is None: Z = norm_fit(Z[teach_ok])(Z)
        for K in (3, 10):
            a3, a2 = [], []
            for rep in range(20):
                idx = np.concatenate([rng.choice(np.where(teach_ok & (lab == c))[0], K, replace=False) for c in range(3)])
                y, _ = Translator(sig).fit(Z[idx], LOOK3[lab[idx]]).predict(Z[test])
                pred = np.argmin(((y[:, None] - LOOK3[None]) ** 2).sum(-1), 1); yt = lab[test]
                a3.append(np.mean([(pred[yt == c] == c).mean() for c in range(3)]))
                m2 = yt < 2; p2 = np.argmin(((y[m2][:, None] - LOOK3[None, :2]) ** 2).sum(-1), 1)
                a2.append(np.mean([(p2[yt[m2] == c] == c).mean() for c in range(2)]))
            r[f'{name}_K{K}_3way'] = round(float(np.mean(a3)), 3); r[f'{name}_K{K}_eyes'] = round(float(np.mean(a2)), 3)
    res[sub] = r; print(sub, r, flush=True)
json.dump(res, open('real_results.json', 'w'), indent=1)
keys = list(next(iter(res.values())).keys())
print('MEAN', {k: round(float(np.mean([res[s][k] for s in res])), 3) for k in keys})
