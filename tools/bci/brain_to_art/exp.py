import numpy as np, json, sys
rng = np.random.default_rng(0)
def load(p):
    d = np.fromfile(p, np.float32).reshape(-1, 186)
    return d[:, 0], d[:, 1], d[:, 2:26], d[:, 26:]
def smooth(x, n=21):
    k = np.ones(n) / n
    return np.stack([np.convolve(x[:, j], k, mode='same') for j in range(x.shape[1])], 1)
BANDS = [(1, 3), (4, 7), (8, 12), (13, 30), (31, 40)]
def emb_band20(img):
    z = np.clip(img, -6, 6).reshape(-1, 4, 40)
    out = [z[:, c, lo - 1:hi].mean(1) for c in range(4) for lo, hi in BANDS]
    return smooth(np.stack(out, 1))
def emb_lat6(pins):
    return np.stack([pins[:, 1], pins[:, 2], pins[:, 3], pins[:, 4], pins[:, 20], np.maximum(pins[:, 21], pins[:, 22])], 1)
def emb_pins24(pins):
    return pins.copy()

class Translator:
    """Brain Sculpt's rule (Gaussian RBF with a ridge pull) on any embedding, many outputs."""
    def __init__(self, sigma=None, reg=0.05): self.sigma, self.reg = sigma, reg
    def fit(self, Z, Y):
        self.Z, self.Y = Z, Y
        if self.sigma is None:
            d = np.sqrt(((Z[:, None] - Z[None]) ** 2).sum(-1)); self.s = 0.5 * np.median(d[d > 0])
        else: self.s = self.sigma
        self.fallback = Y.mean(0)
        return self
    def predict(self, Z):
        d2 = ((Z[:, None] - self.Z[None]) ** 2).sum(-1)
        w = np.exp(-d2 / (2 * self.s ** 2))
        ws = w.sum(1, keepdims=True) + self.reg
        y = (w @ self.Y + self.reg * self.fallback) / ws
        conf = w.max(1)
        return y, conf

def norm_fit(Z): m, s = Z.mean(0), Z.std(0) + 1e-6; return lambda X: (X - m) / s

# --- Looks a designer would set: hue, softness, speed, density (0..1)
LOOKS = np.array([[0.08, 0.9, 0.2, 0.3],   # calm: warm, soft, slow, sparse
                  [0.58, 0.1, 0.6, 0.6],   # focus: cool, sharp, medium, busy
                  [0.78, 0.7, 0.35, 0.8],  # dream: violet, hazy, slow-mid, dense
                  [0.33, 0.3, 0.95, 0.5]]) # gestures: green, crisp, fast
NAMES = ['calm', 'focus', 'dream', 'gestures']

def mood_test(K=3, reps=20):
    tA, labA, pA, iA = load('A.bin'); tB, labB, pB, iB = load('B.bin')
    # skip 5 s after each switch for teaching and scoring "settled" accuracy
    def settled(t, lab):
        m = np.ones(len(t), bool); sw = np.r_[0, np.where(np.diff(lab) != 0)[0] + 1]
        for s in sw: m[s:s + int(5 * 21.33)] = False
        return m
    sA, sB = settled(tA, labA), settled(tB, labB)
    res = {}
    for name, ZA, ZB, sig in [('lat6 (Brain Sculpt today)', emb_lat6(pA), emb_lat6(pB), 0.35), ('pins24', pA.copy(), pB.copy(), None),
                              ('imagepin20', emb_band20(iA), emb_band20(iB), None), ('brainmodel20 (new)', np.load('A_bm.npy'), np.load('B_bm.npy'), None)]:
        if sig is None: nz = norm_fit(ZA[sA]); ZA, ZB = nz(ZA), nz(ZB)
        accs, lats = [], []
        for r in range(reps):
            idx = np.concatenate([rng.choice(np.where(sA & (labA == m))[0], K, replace=False) for m in range(4)])
            tr = Translator(sig).fit(ZA[idx], LOOKS[labA[idx].astype(int)])
            y, conf = tr.predict(ZB)
            pred = np.argmin(((y[:, None] - LOOKS[None]) ** 2).sum(-1), 1)
            accs.append((pred[sB] == labB[sB]).mean())
            # latency after each switch: first time 1 s of continuous correct
            ok = (pred == labB); sw = np.where(np.diff(labB) != 0)[0] + 1; L = []
            for s in sw:
                run = np.convolve(ok[s:].astype(float), np.ones(21), 'valid'); hit = np.where(run >= 21)[0]
                L.append(hit[0] / 21.33 if len(hit) else 45.0)
            lats.append(np.mean(L))
        res[name] = dict(acc=float(np.mean(accs)), acc_lo=float(np.min(accs)), switch_s=float(np.mean(lats)))
    return res

def eye_test(K=3, reps=30):
    t, _, p, img = load('E.bin'); lab = np.load('../eyestate_lab.npy')
    fl = lab[np.minimum((np.arange(len(t)) + 1) * 12 - 1, len(lab) - 1)].astype(int)
    half = len(t) // 2
    looks = np.array([[0.58, 0.1, 0.6, 0.6], [0.08, 0.9, 0.2, 0.3]])  # open=focus look, closed=calm look
    res = {}
    from scipy.stats import rankdata
    def auc(s, y):
        r = rankdata(s); n1 = y.sum(); n0 = len(y) - n1
        return (r[y == 1].sum() - n1 * (n1 + 1) / 2) / (n1 * n0)
    for name, Z, sig in [('lat6 (Brain Sculpt today)', emb_lat6(p), 0.35), ('pins24', p.copy(), None), ('imagepin20', emb_band20(img), None), ('brainmodel20 (new)', np.load('E_bm.npy'), None)]:
        Za = Z[:half]
        if sig is None: nz = norm_fit(Za); Z = nz(Z)
        accs, aucs = [], []
        for r in range(reps):
            idx = np.concatenate([rng.choice(np.where(fl[:half] == c)[0][40:], K, replace=False) for c in (0, 1)])
            tr = Translator(sig).fit(Z[idx], looks[fl[idx]])
            y, _ = tr.predict(Z[half:])
            pred = np.argmin(((y[:, None] - looks[None]) ** 2).sum(-1), 1); yt = fl[half:]
            accs.append(0.5 * ((pred[yt == 0] == 0).mean() + (pred[yt == 1] == 1).mean()))
            aucs.append(auc(y[:, 1], yt))  # softness rises with eyes closed
        res[name] = dict(balanced_acc=float(np.mean(accs)), auc=float(np.mean(aucs)))
    return res

if __name__ == '__main__':
    out = {}
    for K in (1, 3, 10):
        out[f'moods_K{K}'] = mood_test(K); out[f'eyes_K{K}'] = eye_test(K)
    print(json.dumps(out, indent=1))
    json.dump(out, open('results.json', 'w'), indent=1)
