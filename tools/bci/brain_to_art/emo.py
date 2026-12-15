# Imagined emotions (CC0 ds003004, eyes closed the whole time, all states inside ONE recording).
# Strict test: teach "positive vs negative feeling" on some emotions, test on emotions never taught.
import numpy as np, sys, subprocess, json, os, io, itertools
sys.path.insert(0, '.'); from exp import Translator, load, emb_lat6, norm_fit
from bm import brain_model_classic
POS = ['awe', 'joy', 'happy', 'love', 'compassion', 'content', 'relief', 'excite']
NEG = ['frustration', 'anger', 'sad', 'grief', 'fear', 'jealousy', 'disgust']
LOOK = np.array([[0.62, 0.2, 0.5, 0.4], [0.08, 0.8, 0.5, 0.7]])  # 0 = negative (cold, sharp), 1 = positive (warm, soft)
rng = np.random.default_rng(5)
def segments(ev):
    rows = [l.split('\t') for l in ev.strip().split('\n')[1:]]; rows = [(float(r[0]), r[6]) for r in rows if r[6] != 'press']
    seg = {}
    for i, (t, v) in enumerate(rows):
        if v in POS + NEG:
            nxt = [(tt, vv) for tt, vv in rows[i + 1:] if vv in ('press1', 'exit', 'postbase_instruct')]
            start = next((tt for tt, vv in nxt if vv == 'press1'), t + 60)
            end = next((tt for tt, vv in nxt if vv in ('exit', 'postbase_instruct') and tt > start), start + 60)
            seg[v] = (start, end)
    rel = []
    for i, (t, v) in enumerate(rows):
        if v == 'exit':
            nxt = next((tt for tt, vv in rows[i + 1:] if vv == 'enter'), None)
            if nxt and nxt - t > 25: rel.append((t, nxt))
    return seg, rel
res = {}
for f in sorted(os.listdir('../emo')):
    sub = f[4:6]; z = np.load('../emo/' + f); x = z['eeg']; seg, rel = segments(str(z['events']))
    csv = f'/tmp/e_{sub}.csv'; np.savetxt(csv, x, fmt='%.3f', delimiter=','); subprocess.run(['./dump', 'csv', csv, f'EM{sub}.bin'], check=True); os.remove(csv)
    t, _, pins, _ = load(f'EM{sub}.bin'); nf = len(t)
    bm = brain_model_classic(x, nf)
    emo = np.full(nf, '', object)
    for k, (a, b) in seg.items(): emo[(t >= a + 5) & (t < b)] = k
    relax = np.full(nf, -1)
    for j, (a, b) in enumerate(rel): relax[(t >= a + 5) & (t < b)] = j
    names = [e for e in POS + NEG if (emo == e).sum() > 200]
    pos_n = [e for e in names if e in POS]; neg_n = [e for e in names if e in NEG]
    r = {}
    for name, Z, sig in [('today', emb_lat6(pins), 0.35), ('new', bm, None)]:
        if sig is None: Z = norm_fit(Z[emo != ''])(Z)
        accs = []
        for rep in range(40):
            hp = list(rng.choice(pos_n, 2, replace=False)); hn = list(rng.choice(neg_n, 2, replace=False)); held = hp + hn
            idx = np.concatenate([rng.choice(np.where(emo == e)[0], 3, replace=False) for e in names if e not in held])
            ylab = np.array([1 if emo[i] in POS else 0 for i in idx])
            tr = Translator(sig).fit(Z[idx], LOOK[ylab])
            m = np.isin(emo, held); y, _ = tr.predict(Z[m]); truth = np.array([1 if e in POS else 0 for e in emo[m]])
            pred = np.argmin(((y[:, None] - LOOK[None]) ** 2).sum(-1), 1)
            accs.append(0.5 * ((pred[truth == 1] == 1).mean() + (pred[truth == 0] == 0).mean()))
        r[name + '_valence_unseen'] = round(float(np.mean(accs)), 3)
        # imagining a feeling vs the relaxing breaks between them, tested on blocks never taught
        L2 = np.array([[0.08, 0.9, 0.2, 0.3], [0.9, 0.1, 0.9, 0.9]])  # 0 relax, 1 imagining
        acc2 = []
        for rep in range(40):
            he = list(rng.choice(names, 4, replace=False)); hr = list(rng.choice(len(rel), 4, replace=False))
            ie = [rng.choice(np.where(emo == e)[0], 3, replace=False) for e in names if e not in he]
            ir = [rng.choice(np.where(relax == j)[0], 3, replace=False) for j in range(len(rel)) if j not in hr and (relax == j).sum() > 50]
            idx = np.concatenate(ie + ir); yl = np.r_[np.ones(3 * len(ie), int), np.zeros(3 * len(ir), int)]
            tr = Translator(sig).fit(Z[idx], L2[yl])
            me = np.isin(emo, he); mr = np.isin(relax, hr)
            ye, _ = tr.predict(Z[me]); yr, _ = tr.predict(Z[mr])
            pe = np.argmin(((ye[:, None] - L2[None]) ** 2).sum(-1), 1); pr = np.argmin(((yr[:, None] - L2[None]) ** 2).sum(-1), 1)
            acc2.append(0.5 * ((pe == 1).mean() + (pr == 0).mean()))
        r[name + '_imagine_vs_relax_unseen'] = round(float(np.mean(acc2)), 3)
    r['emotions'] = len(names); r['picked'] = list(map(str, z['picked'])); r['angle_deg'] = [round(float(a)) for a in z['angle']]
    res[sub] = r; print(sub, r, flush=True)
json.dump(res, open('emo_results.json', 'w'), indent=1)
for k in ['today_valence_unseen', 'new_valence_unseen', 'today_imagine_vs_relax_unseen', 'new_imagine_vs_relax_unseen']:
    print('MEAN', k, round(float(np.mean([v[k] for v in res.values()])), 3))
