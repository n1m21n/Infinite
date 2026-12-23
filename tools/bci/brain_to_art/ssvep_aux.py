# Idea 1, "look to choose": does a real Muse (TP9 AF7 AF8 TP10 only) pick up which flicker the person watches?
# Data: NeuroTechX eeg-notebooks SSVEP recordings (BSD-3), real Muse, 20 Hz and 30 Hz pattern reversal.
import numpy as np, glob, json, sys
from scipy.signal import butter, sosfiltfilt
FS = 256; CH = [5, 5, 5, 5]   # Right AUX only (extra back-of-head sensor)
def snr(seg, f):
    n = len(seg); X = np.abs(np.fft.rfft(seg * np.hanning(n)[:, None], n=4 * n, axis=0)) ** 2; fr = np.fft.rfftfreq(4 * n, 1 / FS)
    out = []
    for h in (1, 2):
        ff = f * h
        if ff > 60: continue
        sig = X[np.abs(fr - ff) < 0.5].mean(0); nb = X[(np.abs(fr - ff) > 1.0) & (np.abs(fr - ff) < 3.0)].mean(0)
        out.append(np.log(sig / nb))
    return np.sum(out, 0)  # per channel
res = {}
for subj in sorted(glob.glob('/home/user/ext/eegnb/data/visual/SSVEP/subject*')):
    trials = []
    for fpath in sorted(glob.glob(subj + '/*/*.csv*')):
        d = np.genfromtxt(fpath, delimiter=',', skip_header=1); x = d[:, CH]; m = d[:, 6]
        sos = butter(4, [5, 70], 'bandpass', fs=FS, output='sos'); x = sosfiltfilt(sos, x - x.mean(0), axis=0)
        for i in np.where(m > 0)[0]:
            if i + int(2.5 * FS) < len(x): trials.append((int(m[i]), x[i:i + int(2.5 * FS)]))
    r = {'trials': len(trials)}
    for win in (1.0, 2.0):
        a, b = int(0.3 * FS), int((0.3 + win) * FS)
        F = np.array([np.r_[snr(seg[a:b], 30), snr(seg[a:b], 20)] for _, seg in trials]); y = np.array([lab for lab, _ in trials])
        # no training at all: pick the frequency with the bigger echo, summed over the 4 sensors
        s30, s20 = F[:, :4].sum(1), F[:, 4:].sum(1)
        for name, lab30 in (('1=30Hz', 1), ('1=20Hz', 2)):
            pred = np.where(s30 > s20, lab30, 3 - lab30); r[f'notrain_{win:.0f}s_{name}'] = round(float(np.mean([(pred[y == c] == c).mean() for c in (1, 2)])), 3)
        # with 5 taught trials per target (nearest-mean on the echo features), tested on the rest
        rng = np.random.default_rng(0); acc = []
        for rep in range(50):
            tr = np.concatenate([rng.choice(np.where(y == c)[0], 5, replace=False) for c in (1, 2)]); te = np.setdiff1d(np.arange(len(y)), tr)
            mu = {c: F[tr][y[tr] == c].mean(0) for c in (1, 2)}; sd = F[tr].std(0) + 1e-6
            pred = np.array([min((1, 2), key=lambda c: (((f - mu[c]) / sd) ** 2).sum()) for f in F[te]])
            acc.append(np.mean([(pred[y[te] == c] == c).mean() for c in (1, 2)]))
        r[f'taught5_{win:.0f}s'] = round(float(np.mean(acc)), 3)
        # which sensors carry it (no training, single sensor)
        r[f'per_sensor_{win:.0f}s'] = [round(float(np.mean([((np.where(F[:, k] > F[:, 4 + k], 1, 2))[y == c] == c).mean() for c in (1, 2)])), 3) for k in range(4)]
    res[subj.split('/')[-1]] = r; print(subj.split('/')[-1], r)
json.dump(res, open('ssvep_aux_results.json', 'w'), indent=1)
