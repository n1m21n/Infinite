# Extract imagination / perception / rest / noise segments from one OpenMIIR subject, 1-45 Hz, 128 Hz, float32.
import sys, numpy as np, mne, pandas as pd
from scipy.signal import butter, sosfiltfilt, resample_poly
mne.set_log_level('ERROR')
src, dst, meta = sys.argv[1], sys.argv[2], sys.argv[3]
M = pd.read_excel(meta).dropna(subset=['song']); M = M[M['id'].between(1, 24)]
CUE = dict(zip(M['id'].astype(int), M['length of cue only (sec)'].astype(float)))
SONG = dict(zip(M['id'].astype(int), M['length of song (sec)'].astype(float)))
raw = mne.io.read_raw_fif(src, preload=False); fs = raw.info['sfreq']
ev = mne.find_events(raw, stim_channel='STI 014', shortest_event=1)
eeg = [c for c in raw.ch_names if not c.startswith(('EXG', 'STI'))][:64]; exg = [c for c in raw.ch_names if c.startswith('EXG')][:4]
picks = eeg + exg; sos = butter(4, [1, 45], 'bandpass', fs=fs, output='sos'); N = raw.n_times
def grab(t0, t1):
    a, b = int((t0 - 1) * fs), int((t1 + 1) * fs)
    if a < 0 or b > N: return None
    x = raw.get_data(picks=picks, start=a, stop=b).astype(np.float64) * 1e6
    x = sosfiltfilt(sos, x, axis=1)[:, int(fs):-int(fs)]
    return resample_poly(x, 1, int(fs // 128), axis=1).astype(np.float32)
segs, info = [], []
trial = [(i, e) for i, e in enumerate(ev) if e[2] < 1000]
trip = 0; last_stim = None
for k, (i, e) in enumerate(trial):
    stim, cond = e[2] // 10, e[2] % 10; t = e[0] / fs
    if cond == 1 or stim != last_stim: trip += (cond == 1 or stim != last_stim); last_stim = stim
    if stim not in CUE: continue
    aud = [x[0] / fs for x in ev[i + 1:i + 3] if x[2] == 1000 and x[0] / fs - t < 0.2]
    t0 = aud[0] if aud else t
    if cond in (1, 2): s0 = t0 + CUE[stim]
    else: s0 = t + 0.5
    s1 = s0 + SONG[stim] - (0.5 if cond >= 3 else 0)
    x = grab(s0, s1)
    if x is not None:
        segs.append(x); info.append(dict(kind='listen' if cond == 1 else 'imagine', stim=int(stim), cond=int(cond), trip=trip - 1, t0=s0, t1=s1))
    # silent gap after this trial, up to the next event of any kind
    nxt = [x[0] / fs for x in ev[i + 1:] if x[0] / fs > s1 + 0.05]
    if nxt and cond in (1, 2) and nxt[0] - 0.5 - (s1 + 0.5) >= 3:
        x = grab(s1 + 0.5, nxt[0] - 0.5)
        if x is not None: segs.append(x); info.append(dict(kind='rest', stim=int(stim), cond=int(cond), trip=trip - 1, t0=s1 + 0.5, t1=nxt[0] - 0.5))
for i, e in enumerate(ev):
    if e[2] == 1111:
        t = e[0] / fs; x = grab(t + 0.5, t + 6.5)
        if x is not None: segs.append(x); info.append(dict(kind='noise', stim=0, cond=0, trip=-1, t0=t + 0.5, t1=t + 6.5))
lens = np.array([s.shape[1] for s in segs]); off = np.r_[0, np.cumsum(lens)]
np.savez(dst, data=np.concatenate(segs, 1), off=off, info=pd.DataFrame(info).to_json(), ch=np.array(picks))
df = pd.DataFrame(info); print(src.split('/')[-1], df.groupby(['kind', 'cond']).size().to_dict(), 'trips', df.trip.max() + 1, 'MB', round(off[-1] * 68 * 4 / 1e6))
