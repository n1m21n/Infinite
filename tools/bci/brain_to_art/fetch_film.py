# OpenNeuro ds004892 Emo-FilM (CC0): finger pulse (PPG), breathing belt, skin sweat (EDA) at 1000 Hz while
# watching 14 films. Reduce each film to 1 value per second: heart rate, breathing rate, breathing depth, sweat.
import sys, os, gzip, io, urllib.request, numpy as np, csv
from scipy.signal import butter, sosfiltfilt, find_peaks
B = 'https://s3.amazonaws.com/openneuro.org/ds004892'; out = sys.argv[1]
SUBS = sys.argv[2].split(','); FILMS = ['AfterTheRain', 'BetweenViewings', 'BigBuckBunny', 'Chatter', 'FirstBite', 'LessonLearned', 'Payload',
         'Sintel', 'Spaceman', 'Superhero', 'TearsOfSteel', 'TheSecretNumber', 'ToClaireFromSonny', 'YouAgain']
LEN = {f: len(gzip.decompress(urllib.request.urlopen(f'https://s3.amazonaws.com/openneuro.org/ds004872/derivatives/Annot_{f}_stim.tsv.gz').read()).decode().strip().split('\n')) for f in FILMS}
def rate_series(sig, fs, lo, hi, mindist, T):
    y = sosfiltfilt(butter(2, [lo, hi], 'bandpass', fs=fs, output='sos'), sig)
    pk, _ = find_peaks(y, distance=int(mindist * fs), prominence=np.std(y) * 0.3)
    if len(pk) < 4: return np.full(len(T), np.nan)
    tp = pk[1:] / fs; r = 60 / np.diff(pk / fs); ok = (r > 60 / (2 * mindist * 4)) & (r < 60 / mindist)
    return np.interp(T, tp[ok], r[ok]) if ok.sum() > 3 else np.full(len(T), np.nan)
for sub in SUBS:
    for film in FILMS:
        dst = f'{out}/{sub}_{film}.npz'
        if os.path.exists(dst): continue
        for ses in (1, 2, 3, 4):
            base = f'{B}/{sub}/ses-{ses}/func/{sub}_ses-{ses}_task-'
            try:
                raw = urllib.request.urlopen(base + film + '_physio.tsv.gz', timeout=60).read()
                try: ev = urllib.request.urlopen(f'{base}scan_acq-{film}_events.tsv', timeout=30).read().decode()
                except Exception: ev = None
                break
            except Exception: raw = None
        if raw is None: print(sub, film, 'missing', flush=True); continue
        d = np.loadtxt(io.BytesIO(gzip.decompress(raw)), usecols=(0, 1, 2, 3)); fs = 1000.0
        guessed = ev is None
        f0 = 93.8 if guessed else [float(r['onset']) for r in csv.DictReader(io.StringIO(ev), delimiter='\t') if r['trial_type'] == 'film'][0]
        L = LEN[film]; t = d[:, 0]; T = np.arange(f0 - 60, f0 + L - 1 + 1e-9, 1.0)        # 60 s rest before + film, 1 Hz
        hr = rate_series(d[:, 1], fs, 0.7, 3.0, 0.33, T)
        br = rate_series(d[:, 3], fs, 0.08, 0.7, 1.5, T)
        resp = sosfiltfilt(butter(2, [0.05, 1.0], 'bandpass', fs=fs, output='sos'), d[:, 3])
        depth = np.array([resp[(t >= x - 5) & (t < x + 5)].std() if ((t >= x - 5) & (t < x + 5)).any() else np.nan for x in T])
        eda_l = sosfiltfilt(butter(2, 1.0, 'lowpass', fs=fs, output='sos'), d[:, 2]); eda = np.interp(T, t, eda_l)
        np.savez(dst, guessed=guessed, T=T - f0, hr=hr, br=br, depth=depth, eda=eda)
        print(sub, film, 'ok', np.nanmean(hr).round(1), np.nanmean(br).round(1), flush=True)
