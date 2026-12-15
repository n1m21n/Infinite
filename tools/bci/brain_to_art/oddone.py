# Zero-teaching "odd one out": the system shows 4 candidates in turn; the one you want makes your brain react
# differently. Instead of learning what that reaction looks like (teaching), pick the candidate whose averaged
# response stands out most from the other three, in any direction. Real Muse, NeuroTechX P300 data.
import numpy as np, sys, json
sys.argv = ['x', sys.argv[1]]; exec(open('erp.py').read().split('res = {}')[0])
out = {}; rng = np.random.default_rng(3)
for name, (F, Y, G, E) in D.items():
    if Y.sum() < 20: continue
    F = np.array([[ep[(t >= 0.25) & (t < 0.55), c].mean() for c in range(4)] for ep in E]); Z = (F - F.mean(0)) / (F.std(0) + 1e-9)           # unsupervised scaling, no labels used
    i1, i0 = np.where(Y == 1)[0], np.where(Y == 0)[0]; r = {}
    for n in (5, 10, 15, 20):
        hit = []
        for _ in range(1000):
            av = [Z[rng.choice(i1, n)].mean(0)] + [Z[rng.choice(i0, n)].mean(0) for _ in range(3)]
            sc = [np.sum((av[k] - np.mean([av[j] for j in range(4) if j != k], 0)) ** 2) for k in range(4)]
            hit.append(int(np.argmax(sc)) == 0)
        r[f'4way_{n}each'] = round(float(np.mean(hit)), 3)
    out[name] = r; print(name, r, flush=True)
json.dump(out, open(f'oddone_{sys.argv[1]}_results.json', 'w'), indent=1)
