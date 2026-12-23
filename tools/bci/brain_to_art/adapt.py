# Idea 3: a quick re-teach at the start of each session (1 moment per state from day 2's first 10%), on top of day 1's teaching.
import numpy as np, sys, json
sys.path.insert(0, '.'); from exp import Translator, load, norm_fit
from bm import brain_model_classic
rng = np.random.default_rng(4)
TASKS = ['eyesopen', 'eyesclosed', 'mathematic']
LOOK3 = np.array([[0.58, 0.1, 0.6, 0.6], [0.08, 0.9, 0.2, 0.3], [0.33, 0.3, 0.95, 0.5]])
def feats(sub, tag):
    xs = [np.load(f'../ds/sub-{sub}{tag}_{t}.npy') for t in TASKS]; x = np.concatenate(xs); seg = len(xs[0])
    t, _, _, _ = load(f'X{sub}{tag}.bin'); nf = len(t); samp = np.minimum((np.arange(nf) + 1) * 12 - 1, len(x) - 1)
    return brain_model_classic(x, nf), samp // seg, (samp % seg) / seg
res = {}
for sub in ['01', '02', '03', '04', '05', '06']:
    B1, y1, p1 = feats(sub, ''); B2, y2, p2 = feats(sub, '_session2')
    teach1 = p1 > 0.1; warm = p2 < 0.1; test = p2 > 0.15
    nz = norm_fit(B1[teach1]); Z1, Z2 = nz(B1), nz(B2)
    out = {}
    for mode in ('day1_only', 'day1_plus_quick_reteach', 'quick_reteach_only'):
        acc3, acc2 = [], []
        for rep in range(30):
            i1 = np.concatenate([rng.choice(np.where(teach1 & (y1 == c))[0], 3, replace=False) for c in range(3)])
            i2 = np.concatenate([rng.choice(np.where(warm & (y2 == c))[0], 1, replace=False) for c in range(3)])
            Zt = {'day1_only': Z1[i1], 'day1_plus_quick_reteach': np.r_[Z1[i1], Z2[i2]], 'quick_reteach_only': Z2[i2]}[mode]
            yt = {'day1_only': y1[i1], 'day1_plus_quick_reteach': np.r_[y1[i1], y2[i2]], 'quick_reteach_only': y2[i2]}[mode]
            y, _ = Translator().fit(Zt, LOOK3[yt]).predict(Z2[test]); pred = np.argmin(((y[:, None] - LOOK3[None]) ** 2).sum(-1), 1); tt = y2[test]
            acc3.append(np.mean([(pred[tt == c] == c).mean() for c in range(3)]))
            m = tt < 2; q = np.argmin(((y[m][:, None] - LOOK3[None, :2]) ** 2).sum(-1), 1); acc2.append(np.mean([(q[tt[m] == c] == c).mean() for c in range(2)]))
        out[mode] = (round(float(np.mean(acc2)), 3), round(float(np.mean(acc3)), 3))
    res[sub] = out; print(sub, out, flush=True)
json.dump(res, open('adapt_results.json', 'w'), indent=1)
for mode in ('day1_only', 'day1_plus_quick_reteach', 'quick_reteach_only'):
    print('MEAN', mode, 'eyes %.3f  3 states %.3f' % tuple(np.mean([res[s][mode] for s in res], 0)))
