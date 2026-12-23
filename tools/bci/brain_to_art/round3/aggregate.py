import json, glob, sys, numpy as np
from scipy.stats import ttest_1samp, binomtest
from sklearn.discriminant_analysis import LinearDiscriminantAnalysis as LDA
from sklearn.metrics import balanced_accuracy_score as bacc
R = {json.load(open(f))['subject']: json.load(open(f)) for f in sorted(glob.glob(sys.argv[1] + '/P*.json'))}
subs = sorted(R); print('subjects', subs, len(subs))
def row(sect, key, chance=0.5):
    v = np.array([R[s][sect].get(key) if R[s][sect].get(key) is not None else np.nan for s in subs], float); ok = v[~np.isnan(v)]
    p = ttest_1samp(ok, chance, alternative='greater').pvalue if len(ok) > 2 else np.nan
    print(f'{sect:6s} {key:62s} mean {ok.mean()*100:5.1f}%  range {ok.min()*100:5.1f}-{ok.max()*100:5.1f}  chance {chance*100:4.1f}  p {p:.3f}  n {len(ok)}')
print(R[subs[0]]['muse_map'])
print('blink-free windows kept (kept/total):', {s: R[s]['T1_counts'] for s in subs})
print('-- T1 brain, blink-free 1.5 s, eye signal regressed out')
for k in R[subs[0]]['T1']: row('T1', k)
print('-- T1 eyes (Muse forehead, raw)')
for k in R[subs[0]]['T1eye']: row('T1eye', k)
print('-- T2 which tune / feel (leave-one-block-out)')
for k in R[subs[0]]['T2']: row('T2', k, 1 / 12 if k.startswith('tune12') else 0.5)
print('-- T4 tempo tagging, zero training (8 tempi, chance 12.5%)')
for k in R[subs[0]]['T4']:
    a = np.array([R[s]['T4'][k]['acc'] for s in subs]); d = np.array([R[s]['T4'][k]['snr_true'] - R[s]['T4'][k]['snr_other'] for s in subs])
    n = sum(R[s]['T4'][k]['n'] for s in subs); hits = int(round(sum(R[s]['T4'][k]['acc'] * R[s]['T4'][k]['n'] for s in subs)))
    print(f'T4 {k:20s} acc {a.mean()*100:5.1f}% (pooled {hits}/{n}, binom p {binomtest(hits, n, 1/8, alternative="greater").pvalue:.3f})  beat-SNR true-minus-other {d.mean():+.3f} (subjects with >0: {(d>0).sum()}/{len(d)})')
print('-- T5 zero-calibration: train on the other people, test on a new one')
for key, lab in (('_xp', 'brain muse4 blink-free'), ('_xpe', 'eyes muse forehead')):
    acc = []
    for s in subs:
        tr = [t for t in subs if t != s and R[t][key]['X']]
        if not R[s][key]['X'] or not tr: continue
        z = lambda X: (np.array(X) - np.array(X).mean(0)) / (np.array(X).std(0) + 1e-9)  # per-person standardising (needs no labels)
        Xtr = np.vstack([z(R[t][key]['X']) for t in tr]); ytr = np.concatenate([R[t][key]['y'] for t in tr])
        clf = LDA(solver='lsqr', shrinkage='auto').fit(Xtr, ytr); acc.append(bacc(R[s][key]['y'], clf.predict(z(R[s][key]['X']))))
    acc = np.array(acc); print(f'T5 {lab:26s} mean {acc.mean()*100:5.1f}% range {acc.min()*100:5.1f}-{acc.max()*100:5.1f} p {ttest_1samp(acc, .5, alternative="greater").pvalue:.3f}')
print('-- state profile (occipital alpha log power, blink-free; eye rms median)')
for s in subs: print(s, {k: (round(v['occ_alpha'], 2) if v['occ_alpha'] is not None else None, round(v['eog_rms_all'], 1)) for k, v in R[s]['state_profile'].items()})
