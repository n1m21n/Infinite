# Per-subject tests on cached segments. Muse-like 4 sensors vs all 64. Writes JSON.
import sys, json, numpy as np, pandas as pd, mne, io
from scipy.signal import welch, butter, sosfiltfilt
from sklearn.discriminant_analysis import LinearDiscriminantAnalysis as LDA
from sklearn.decomposition import PCA
from sklearn.pipeline import make_pipeline
from sklearn.preprocessing import StandardScaler
from sklearn.metrics import balanced_accuracy_score as bacc
sys.path.insert(0, sys.argv[3]); from translator import Translator
FS = 128; rng = np.random.default_rng(0)
z = np.load(sys.argv[1]); D, off = z['data'], z['off']; ch = list(z['ch']); info = pd.read_json(io.StringIO(str(z['info'])))
seg = [D[:, off[i]:off[i + 1]] for i in range(len(off) - 1)]
info['block'] = (info.trip // 12).clip(lower=0)
# --- sensor sets
std = mne.channels.make_standard_montage('standard_1005').get_positions()['ch_pos']
eeg = ch[:64]; P = np.array([std[c] for c in eeg]); U = P / np.linalg.norm(P, axis=1, keepdims=True)
def near(n): v = std[n] / np.linalg.norm(std[n]); i = int(np.argmax(U @ v)); return i, round(float(np.degrees(np.arccos(np.clip(U[i] @ v, -1, 1)))), 1)
MUSE = [near(n) for n in ('AF7', 'AF8', 'TP9', 'TP10')]; FPZ = near('Fpz')[0]
def view(x, kind):
    if kind == 'muse4': return x[[m[0] for m in MUSE]] - x[FPZ]
    if kind == 'all64': return x[:64] - x[:64].mean(0)
    if kind == 'eog4': return x[64:68]
BANDS = [(1, 4), (4, 8), (8, 13), (13, 30), (30, 45)]
def bp(x, bands=BANDS):
    f, Pw = welch(x, fs=FS, nperseg=min(256, x.shape[1]), axis=1)
    tot = Pw[:, (f >= 1) & (f < 45)].sum(1) + 1e-12
    return np.concatenate([np.log(Pw[:, (f >= lo) & (f < hi)].sum(1) / tot + 1e-12) for lo, hi in bands])
def crop(x, start_s, dur_s): a = int(start_s * FS); return x[:, a:a + int(dur_s * FS)]
res = {'subject': sys.argv[1].split('/')[-1][:3], 'muse_map': {n: [eeg[m[0]], m[1]] for n, m in zip(('AF7', 'AF8', 'TP9', 'TP10'), MUSE)}}
def lda_cv(X, y, g, pca=None):
    pred = np.zeros_like(y)
    for b in np.unique(g):
        tr, te = g != b, g == b
        if len(np.unique(y[tr])) < 2: return np.nan
        steps = [StandardScaler()] + ([PCA(min(pca, tr.sum() - 1))] if pca else []) + [LDA(solver='lsqr', shrinkage='auto')]
        pred[te] = make_pipeline(*steps).fit(X[tr], y[tr]).predict(X[te])
    return float(bacc(y, pred))
def few_shot(X, y, g, K, reps=30):
    """Translator taught K examples per class from other blocks, tested on the held-out block (in-app path)."""
    classes = np.unique(y); L = np.eye(len(classes)); out = []
    for r in range(reps):
        b = rng.choice(np.unique(g)); tr, te = np.where(g != b)[0], np.where(g == b)[0]
        idx = np.concatenate([rng.choice(tr[y[tr] == c], min(K, (y[tr] == c).sum()), replace=False) for c in classes])
        m, s = X[idx].mean(0), X[idx].std(0) + 1e-6
        yp, _ = Translator().fit((X[idx] - m) / s, L[np.searchsorted(classes, y[idx])]).predict((X[te] - m) / s)
        out.append(bacc(y[te], classes[yp.argmax(1)]))
    return float(np.mean(out))
# ===== T1 imagined music vs silent rest. Fair version: only blink-free 3 s windows, eye signal regressed out of EEG.
# (Raw version kept as T1raw: rest gaps are where people blink, so it is an eye test, not a brain test.)
Wreg = None
WIN = 1.5   # seconds; rest gaps hold a blink almost every 2 s, so 1.5 s is the longest fair window
def clean(x):
    return np.r_[x[:64] - Wreg @ x[64:68], x[64:68]]
cat = D[:, ::4]; E = cat[64:68]; Wreg = (cat[:64] @ E.T) @ np.linalg.inv(E @ E.T)  # EEG = W * EOG, least squares
def best_window(i, st0, dur=WIN, thr=None):
    x = seg[i]; n = int(dur * FS); best = None
    for a in range(int(st0 * FS), x.shape[1] - n + 1, FS // 4):
        p = np.ptp(x[64:68, a:a + n], axis=1).max()
        if best is None or p < best[0]: best = (p, a)
    return best
THR = 80.0  # microvolts peak-to-peak on every eye channel: no blink, little eye movement
def pick(ix, st0):
    out = []
    for i in ix:
        b = best_window(i, st0)
        if b and b[0] < THR: out.append((i, b[1]))
    return out
im = info.index[(info.kind == 'imagine')]; rs = info.index[(info.kind == 'rest') & ((info.t1 - info.t0) >= 3)]
li = info.index[info.kind == 'listen']; nz = info.index[info.kind == 'noise']
P = dict(imagine=pick(im, 1.0), rest=pick(rs, 0.0), listen=pick(li, 1.0), noise=pick(nz, 0.0))
res['T1_counts'] = {k: [len(v), len({'imagine': im, 'rest': rs, 'listen': li, 'noise': nz}[k])] for k, v in P.items()}
T1 = {}
def fwin(i, a, view_k, bands): return bp(view(clean(seg[i][:, a:a + int(WIN * FS)]), view_k), bands)
for view_k in ('muse4', 'all64', 'eog4'):
    for bands_k, bands in (('1-45Hz', BANDS), ('1-30Hz', BANDS[:4])):
        if view_k == 'eog4' and bands_k == '1-30Hz': continue
        F = {k: np.array([fwin(i, a, view_k, bands) for i, a in v]) if v else np.zeros((0, 1)) for k, v in P.items()}
        G = {k: np.array([info.block[i] if k != 'noise' else n * 5 // max(1, len(v)) for n, (i, a) in enumerate(v)]) for k, v in P.items()}
        for name, ka, kb in (('imagine_vs_rest', 'imagine', 'rest'), ('listen_vs_rest', 'listen', 'rest'), ('imagine_vs_listen', 'imagine', 'listen'), ('imagine_vs_noise', 'imagine', 'noise')):
            if len(F[ka]) < 10 or len(F[kb]) < 10: T1[f'{name}|{view_k}|{bands_k}|lda'] = None; continue
            X = np.r_[F[ka], F[kb]]; y = np.r_[np.ones(len(F[ka]), int), np.zeros(len(F[kb]), int)]; g = np.r_[G[ka], G[kb]]
            T1[f'{name}|{view_k}|{bands_k}|lda'] = lda_cv(X, y, g)
            if bands_k == '1-45Hz' and view_k != 'eog4':
                for K in (3, 10): T1[f'{name}|{view_k}|{bands_k}|translator_K{K}'] = few_shot(X, y, g, K)
res['T1'] = T1
# Eye-stillness readout on a Muse's own forehead sensors (AF7, AF8 vs Fpz): NOT a brain signal, labelled as eyes.
def eyefeat(i, st0):
    x = seg[i][:, int(st0 * FS):int(st0 * FS) + 3 * FS]; m = view(x, 'muse4')[:2]
    return np.r_[np.log(m.std(1)), np.log(np.ptp(m, axis=1))]
T1eye = {}
for name, A, B, sa, sb in (('imagine_vs_rest', im, rs, 1.0, 0.0), ('listen_vs_rest', li, rs, 1.0, 0.0), ('imagine_vs_listen', im, li, 1.0, 1.0)):
    X = np.r_[[eyefeat(i, sa) for i in A], [eyefeat(i, sb) for i in B]]; y = np.r_[np.ones(len(A), int), np.zeros(len(B), int)]
    g = np.r_[info.block[A], info.block[B]]
    T1eye[name + '|muse_front_eyes|lda'] = lda_cv(X, y, g)
    for K in (3, 10): T1eye[name + f'|muse_front_eyes|translator_K{K}'] = few_shot(X, y, g, K)
res['T1eye'] = T1eye
res['_xpe'] = {'X': np.r_[[eyefeat(i, 1.0) for i in im], [eyefeat(i, 0.0) for i in rs]].tolist(), 'y': np.r_[np.ones(len(im), int), np.zeros(len(rs), int)].tolist()}
# occipital alpha and eye level per state (are eyes closed while imagining?)
OCC = [eeg.index(c) for c in ('O1', 'Oz', 'O2', 'POz')]
def alpha(i, a): f, Pw = welch(clean(seg[i][:, a:a + int(WIN * FS)])[OCC], fs=FS, nperseg=128, axis=1); return float(np.log(Pw[:, (f >= 8) & (f < 13)].mean()))
res['state_profile'] = {k: dict(occ_alpha=float(np.mean([alpha(i, a) for i, a in v])) if v else None,
                               eog_rms_all=float(np.median([seg[i][64:68].std(1).max() for i in ix])))
                        for (k, v), ix in zip(P.items(), (im, rs, li, nz))}
# save muse4 imagine/rest features for the cross-person test
res['_xp'] = {'X': np.r_[np.array([fwin(i, a, 'muse4', BANDS) for i, a in P['imagine']]), np.array([fwin(i, a, 'muse4', BANDS) for i, a in P['rest']])].tolist() if P['rest'] else [],
              'y': np.r_[np.ones(len(P['imagine']), int), np.zeros(len(P['rest']), int)].tolist()}
# ===== T2 which tune (12-way) and T3 feel, imagination and listening, whole first 6 s
meter = {1: 3, 2: 3, 3: 4, 4: 4, 11: 3, 12: 3, 13: 4, 14: 4, 21: 3, 22: 3, 23: 4, 24: 4}
TEMPO = {1: 212, 2: 189, 3: 200, 4: 160, 11: 212, 12: 189, 13: 200, 14: 160, 21: 178, 22: 166, 23: 104, 24: 140}
sos_lo = butter(4, 8, 'lowpass', fs=FS, output='sos')
def wave(x): y = sosfiltfilt(sos_lo, x[:, :6 * FS], axis=1)[:, ::8]; return y.ravel()
def bpw(x): return np.concatenate([bp(x[:, a:a + 3 * FS]) for a in (0, 3 * FS)])
T2 = {}
for cname, conds in (('listen', [1]), ('imagine_cued', [2]), ('imagine_nocue', [3, 4]), ('imagine_all', [2, 3, 4])):
    ix = info.index[info.cond.isin(conds) & info.kind.isin(['listen', 'imagine'])]
    if len(ix) < 24: continue
    st = info.stim[ix].values; g = info.block[ix].values
    for view_k in ('muse4', 'all64', 'eog4'):
        Xw = np.array([wave(view(seg[i], view_k)) for i in ix]); Xb = np.array([bpw(view(seg[i], view_k)) for i in ix])
        T2[f'tune12|{cname}|{view_k}|wave'] = lda_cv(Xw, st, g, pca=40)
        T2[f'tune12|{cname}|{view_k}|bandpower'] = lda_cv(Xb, st, g, pca=40)
        X = np.c_[Xw, Xb]
        T2[f'meter|{cname}|{view_k}'] = lda_cv(X, np.array([meter[s] for s in st]), g, pca=30)
        T2[f'fast_vs_slow|{cname}|{view_k}'] = lda_cv(X, np.array([int(TEMPO[s] >= 178) for s in st]), g, pca=30)
        m = np.isin(st, [1, 2, 3, 4, 11, 12, 13, 14])
        T2[f'lyrics_vs_none(same tunes)|{cname}|{view_k}'] = lda_cv(X[m], (st[m] < 10).astype(int), g[m], pca=30)
# listen-to-calibrate: teach tune on listening, test on cued imagination
for view_k in ('muse4', 'all64'):
    a = info.index[(info.cond == 1) & (info.kind == 'listen')]; b = info.index[(info.cond == 2) & (info.kind == 'imagine')]
    Xa = np.array([wave(view(seg[i], view_k)) for i in a]); Xb2 = np.array([wave(view(seg[i], view_k)) for i in b])
    clf = make_pipeline(StandardScaler(), PCA(40), LDA(solver='lsqr', shrinkage='auto')).fit(Xa, info.stim[a].values)
    T2[f'tune12|train_listen_test_imagine_cued|{view_k}|wave'] = float(bacc(info.stim[b].values, clf.predict(Xb2)))
res['T2'] = T2
# ===== T4 tempo tagging, no training: is EEG power peaked at the tune's own beat rate?
cands = sorted(set(TEMPO.values())); T4 = {}
for cname, conds in (('listen', [1]), ('imagine_cued', [2]), ('imagine_nocue', [3, 4])):
    ix = info.index[info.cond.isin(conds) & info.kind.isin(['listen', 'imagine'])]
    for view_k in ('muse4', 'all64'):
        hit, rank, snr_true, snr_other = [], [], [], []
        for i in ix:
            x = view(seg[i], view_k); n = 2 ** 14
            S = (np.abs(np.fft.rfft(x * np.hanning(x.shape[1]), n, axis=1)) ** 2).mean(0); f = np.fft.rfftfreq(n, 1 / FS)
            def snr(bpm):
                fb = bpm / 60; v = 0
                for h in (fb, 2 * fb):  # beat and its 2nd harmonic
                    pk = S[np.abs(f - h) < 0.03].mean(); nb = S[(np.abs(f - h) > 0.12) & (np.abs(f - h) < 0.4)].mean(); v += np.log(pk / nb)
                return v
            sc = np.array([snr(c) for c in cands]); true = cands.index(TEMPO[info.stim[i]])
            hit.append(int(sc.argmax() == true)); rank.append(int((sc > sc[true]).sum())); snr_true.append(sc[true]); snr_other.append(np.delete(sc, true).mean())
        T4[f'{cname}|{view_k}'] = dict(acc=float(np.mean(hit)), chance=1 / len(cands), mean_rank=float(np.mean(rank)), snr_true=float(np.mean(snr_true)), snr_other=float(np.mean(snr_other)), n=len(ix))
res['T4'] = T4
json.dump(res, open(sys.argv[2], 'w'), indent=1)
print(res['subject'], 'done', res['muse_map'])
