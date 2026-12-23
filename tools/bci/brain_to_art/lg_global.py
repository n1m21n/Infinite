# Matched-sound surprise test on ds005429. Same five-tone pattern (11111 or 22222) is common in one block and rare (20%) in another.
# Label = rare vs common, sound identical. No teaching = trained on other people only. usage: python3 -I lg_global.py DIR
import warnings; warnings.filterwarnings('ignore')
import sys, glob, json, numpy as np
from sklearn.linear_model import LogisticRegression
from sklearn.preprocessing import StandardScaler
FS = 100; D = sys.argv[1]
SETS = {'muse4': ['AF7', 'AF8', 'TP9', 'TP10'], 'ears': ['TP9', 'TP10'], 'forehead': ['AF7', 'AF8'], 'forehead+Fp': ['AF7', 'AF8', 'Fp1', 'Fp2'], 'Cz+Pz (full cap ref)': ['Cz', 'Pz']}
def person(f, chans, pats=('11111', '22222')):
    z = np.load(f); names = list(z['names']); rows = z['rows']; idx = [names.index(c) for c in chans]
    # rows are in order of events: run1 epochs then run2 epochs
    X = []; t = np.concatenate([z['t1'], z['t2']]); xs = [z['x1'], z['x2']]; nr = [len(z['t1']), len(z['t2'])]
    for r, (x, tt) in enumerate(((z['x1'], z['t1']), (z['x2'], z['t2']))):
        for s in tt:
            a = int(round(s * FS)); seg = x[a - 20:a + 180][:, idx]
            X.append(seg if len(seg) == 200 else None)
    lab = []; 
    for i, (bi, ti, std, pat) in enumerate(rows):
        if X[i] is None or i >= len(X): lab.append(None); continue
        bi = int(bi); ti = int(ti)
        # rare = identical pattern 11111/22222 in block whose standard is the 'other' (…2 / …1); common = same pattern in block where it is the standard
        if ti < 10: lab.append(None)
        elif pat in pats and std == pat: lab.append(0)
        elif pat in pats and std != pat: lab.append(1)
        else: lab.append(None)
    keep = [i for i in range(min(len(X), len(rows))) if lab[i] is not None and X[i] is not None]
    E = np.array([X[i] - X[i][:20].mean(0) for i in keep]); y = np.array([lab[i] for i in keep])
    # features: 100 ms means from 0.6 s to 1.8 s after first tone
    F = E[:, 20 + 60:20 + 180, :].reshape(len(keep), 12, 10, -1).mean(2).reshape(len(keep), -1)
    ok = np.abs(E).max((1, 2)) < 150
    return F[ok], y[ok]
def auc(s, y):
    o = np.argsort(s); r = np.empty(len(s)); r[o] = np.arange(len(s)); n1 = y.sum(); n0 = len(y) - n1
    return (r[y == 1].sum() - n1 * (n1 - 1) / 2) / (n1 * n0)
files = sorted(glob.glob(D + '/sub-*.npz')); out = {}
for name, chans in SETS.items():
    P = [person(f, chans) for f in files]; per = []; grp = {n: [] for n in (1, 4, 8)}
    for k in range(len(P)):
        Xtr = np.vstack([P[j][0] for j in range(len(P)) if j != k]); ytr = np.concatenate([P[j][1] for j in range(len(P)) if j != k])
        sc = StandardScaler().fit(Xtr); m = LogisticRegression(C=0.01, class_weight='balanced', max_iter=500).fit(sc.transform(Xtr), ytr)
        s = m.decision_function(sc.transform(P[k][0])); y = P[k][1]; per.append(auc(s, y))
        rng = np.random.default_rng(k)
        for n in grp:
            acc = []
            for _ in range(300):
                a = rng.choice(np.where(y == 1)[0], n); b = rng.choice(np.where(y == 0)[0], n)
                acc.append(s[a].mean() > s[b].mean())
            grp[n].append(np.mean(acc))
    out[name] = {'auc_per_person': [round(float(p), 3) for p in per], 'auc_mean': round(float(np.mean(per)), 3), 'people_auc_over_0.5': int(sum(p > .5 for p in per)),
                 **{f'pair_acc_after_{n}': round(float(np.mean(v)), 3) for n, v in grp.items()}}
    print(name, out[name]['auc_mean'], out[name]['people_auc_over_0.5'], '/', len(per), {n: round(float(np.mean(v)), 3) for n, v in grp.items()}, flush=True)
# control: train on 11111/22222, test on the OTHER pair (11112/22221): rare there happens in the opposite block types,
# so a block-drift detector would score below 0.5 while a true surprise detector scores above.
P = [person(f, SETS['muse4']) for f in files]; Q = [person(f, SETS['muse4'], ('11112', '22221')) for f in files]; ctl = []
for k in range(len(P)):
    Xtr = np.vstack([P[j][0] for j in range(len(P)) if j != k]); ytr = np.concatenate([P[j][1] for j in range(len(P)) if j != k])
    sc = StandardScaler().fit(Xtr); m = LogisticRegression(C=0.01, class_weight='balanced', max_iter=500).fit(sc.transform(Xtr), ytr)
    ctl.append(auc(m.decision_function(sc.transform(Q[k][0])), Q[k][1]))
out['control_other_pair_auc_mean'] = round(float(np.mean(ctl)), 3); out['control_people_over_0.5'] = int(sum(c > .5 for c in ctl)); print('control', out['control_other_pair_auc_mean'], out['control_people_over_0.5'])
# counts
n_rare = [int(person(f, ['Cz'])[1].sum()) for f in files]; n_com = [int((person(f, ['Cz'])[1] == 0).sum()) for f in files]
out['counts_rare'] = n_rare; out['counts_common'] = n_com; out['n_people'] = len(files)
json.dump(out, open('results/lg_global_results.json', 'w'), indent=1)
