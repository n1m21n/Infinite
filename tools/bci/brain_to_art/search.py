# "Brain search": the system plays candidate sounds/looks; the one matching what you have in mind makes the brain
# react like to an odd event (P300). Using REAL Muse reaction scores (held-out recordings), how fast and how often
# does a 4-way tree search land on the imagined target among 256 candidates?
import numpy as np, sys, json
sys.argv = ['x', sys.argv[1]]; exec(open('erp.py').read().split('res = {}')[0])
out = {}
for name, (F, Y, G, E) in D.items():
    if len(np.unique(G)) < 2: continue
    S1, S0 = [], []
    for g in np.unique(G):
        tr, te = G != g, G == g; w, b = lda(F[tr], Y[tr]); s = F[te] @ w + b
        S1 += list(s[Y[te] == 1]); S0 += list(s[Y[te] == 0])
    S1, S0 = np.array(S1), np.array(S0); rng = np.random.default_rng(1)
    r = {}
    for reps in (2, 4, 6, 10):
        hits = []
        for trial in range(2000):
            ok = True
            for level in range(4):  # 4 levels x 4 options = 256 candidates
                sc = [rng.choice(S1, reps).mean()] + [rng.choice(S0, reps).mean() for _ in range(3)]
                if int(np.argmax(sc)) != 0: ok = False; break
            hits.append(ok)
        secs = 4 * 4 * reps * 0.6
        r[f'{reps}x'] = {'found_target_pct': round(100 * float(np.mean(hits)), 1), 'seconds': round(secs)}
    out[name] = r; print(name, r, flush=True)
json.dump(out, open(f'search_{sys.argv[1]}_results.json', 'w'), indent=1)
