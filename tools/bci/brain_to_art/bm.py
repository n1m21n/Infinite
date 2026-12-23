import numpy as np
from scipy.signal import welch, iirnotch, butter, sosfiltfilt
BANDS = [(1, 4), (4, 8), (8, 13), (13, 30), (30, 45)]
def brain_model_classic(raw, nframes, fs=256, win=512, hop=12):
    """New Brain Model, classic version: relative log band power per sensor over the last 2 s -> 20 numbers."""
    sos = butter(4, [1, 45], 'bandpass', fs=fs, output='sos')
    x = sosfiltfilt(sos, raw - raw.mean(0), axis=0)
    out = np.zeros((nframes, 20), np.float32)
    for k in range(nframes):
        e = (k + 1) * hop; s = max(0, e - win)
        seg = x[s:e]
        if len(seg) < 128: seg = x[:128]
        f, P = welch(seg, fs=fs, nperseg=min(256, len(seg)), axis=0)
        tot = P[(f >= 1) & (f < 45)].sum(0) + 1e-9
        out[k] = np.concatenate([[np.log(P[(f >= lo) & (f < hi), c].sum() / tot[c] + 1e-9) for lo, hi in BANDS] for c in range(4)])
    return out
