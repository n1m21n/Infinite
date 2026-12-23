# Do heartbeat, breathing and skin sweat follow what a film makes people feel, second by second?
# Emo-FilM (CC0): 30 people x 14 films; feelings = average ratings from separate raters, 1 per second.
import numpy as np, glob, gzip, io, json, urllib.request, sys
from scipy.signal import detrend
USE = sys.argv[1].split(',') if len(sys.argv) > 1 else None
from scipy.ndimage import uniform_filter1d, median_filter
from scipy.stats import rankdata
FILMS = ['AfterTheRain', 'BetweenViewings', 'BigBuckBunny', 'Chatter', 'FirstBite', 'LessonLearned', 'Payload',
         'Sintel', 'Spaceman', 'Superhero', 'TearsOfSteel', 'TheSecretNumber', 'ToClaireFromSonny', 'YouAgain']
COLS = json.load(urllib.request.urlopen('https://s3.amazonaws.com/openneuro.org/ds004872/derivatives/Annot_BigBuckBunny_stim.json'))['Columns']
A = {f: np.loadtxt(io.BytesIO(gzip.decompress(urllib.request.urlopen(f'https://s3.amazonaws.com/openneuro.org/ds004872/derivatives/Annot_{f}_stim.tsv.gz').read()))) for f in FILMS}
def target(f, name):
    a = A[f]
    if name == 'valence': y = a[:, COLS.index('Good')] - a[:, COLS.index('Bad')]
    else: y = a[:, COLS.index(name)]
    return detrend(uniform_filter1d(y, 10))[LAG:] if False else detrend(uniform_filter1d(y, 10))
LAG = 5; FEATS = ['hr', 'br', 'depth', 'eda', 'eda_rise']
def person_film(path):
    z = np.load(path); T = z['T']; X = {}
    hr = np.clip(median_filter(np.nan_to_num(z['hr'], nan=np.nanmedian(z['hr'])), 9), 40, 130)
    br = np.clip(median_filter(np.nan_to_num(z['br'], nan=np.nanmedian(z['br'])), 15), 4, 40)
    for k, v in (('hr', hr), ('br', br), ('depth', np.nan_to_num(z['depth'])), ('eda', z['eda'])):
        v = uniform_filter1d(v.astype(float), 10); X[k] = (v - v.mean()) / (v.std() + 1e-9)
    X['eda_rise'] = uniform_filter1d(np.gradient(X['eda']), 10); X['eda_rise'] /= X['eda_rise'].std() + 1e-9
    film = T >= 0; M = detrend(np.nan_to_num(np.stack([X[k][film] for k in FEATS], 1)), axis=0)
    return np.nan_to_num(M[LAG:]), bool(z['guessed'])            # physio lags feeling by ~5 s
D = {}
for p in sorted(glob.glob('/home/user/film/data/*.npz')):
    sub, film = p.split('/')[-1][:-4].split('_'); M, g = person_film(p)
    if USE: M = M[:, [FEATS.index(k) for k in USE]]
    D.setdefault(sub, {})[film] = M
subs = [s for s in D if len(D[s]) >= 10]; print('people', len(subs), flush=True)
res = {'people': len(subs)}; rng = np.random.default_rng(0)
for tname in ('IntenseEmotion', 'valence', 'Fear', 'Happiness', 'Sad', 'Calm'):
    # group: average body signal over people vs the feeling, per film
    grp = {k: [] for k in FEATS}
    FE = USE or FEATS; grp = {k: [] for k in FE}
    for f in FILMS:
        Ms = [D[s][f] for s in subs if f in D[s]]
        if len(Ms) < 5: continue
        n = min(len(m) for m in Ms); y = target(f, tname)[:n]; G = np.mean([m[:n] for m in Ms], 0)
        for i, k in enumerate(FE): grp[k].append(np.corrcoef(G[:, i], y)[0, 1])
    # individual, no teaching: linear model learned on other people, tested on this person
    r_ind, auc_ind, null = [], [], []
    for s in subs:
        Xtr = np.concatenate([D[o][f] for o in subs if o != s for f in D[o]]); ytr = np.concatenate([target(f, tname)[:len(D[o][f])] for o in subs if o != s for f in D[o]])
        Xa = np.c_[Xtr, np.ones(len(Xtr))]; w = np.linalg.lstsq(Xa, ytr, rcond=None)[0]
        for f, M in D[s].items():
            y = target(f, tname)[:len(M)]; p = np.c_[M, np.ones(len(M))] @ w
            if y.std() < 1e-6: continue
            r_ind.append(np.corrcoef(p, y)[0, 1]); null.append(np.corrcoef(np.roll(p, rng.integers(60, len(p) - 60)), y)[0, 1])
            hi, lo = y >= np.quantile(y, .75), y <= np.quantile(y, .25); sc = np.r_[p[hi], p[lo]]; lab = np.r_[np.ones(hi.sum()), np.zeros(lo.sum())]
            rk = rankdata(sc); auc_ind.append((rk[lab == 1].sum() - hi.sum() * (hi.sum() + 1) / 2) / (hi.sum() * lo.sum()))
    res[tname] = {'group_r_per_signal': {k: round(float(np.mean(v)), 2) for k, v in grp.items()},
                  'one_person_no_teaching_r': round(float(np.mean(r_ind)), 3), 'shuffled_r': round(float(np.mean(null)), 3),
                  'one_person_high_vs_low_moments': round(float(np.mean(auc_ind)), 3), 'model_weights': dict(zip(USE or FEATS, np.round(w[:-1], 3).tolist()))}
    print(tname, res[tname], flush=True)
json.dump(res, open('/home/user/film/film_results_' + ('all' if not USE else '+'.join(USE)) + '.json', 'w'), indent=1)
