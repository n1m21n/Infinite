# Earphone leak or brain? A brain echo of a 40/45 Hz sound wobble builds up over ~0.1-0.2 s and lags the sound by
# tens of ms. Electrical leak appears at full strength at once. Check build-up of the time-locked echo and its
# trial-to-trial phase lock, per sensor, NeuroTechX SSAEP subject 1 (real Muse).
import numpy as np, glob, json
from scipy.signal import butter, sosfiltfilt, hilbert
FS = 256; out = {}
fs_ = sorted(glob.glob('/home/user/ext/eegnb/data/auditory/SSAEP/subject1/*/*.csv*'))
for mk, f0 in ((1, 45), (2, 40)):
    eps = []
    for f in fs_:
        d = np.genfromtxt(f, delimiter=',', skip_header=1); x = d[:, 1:6] - d[:, 1:6].mean(0); m = d[:, -1]
        x = sosfiltfilt(butter(4, [f0 - 3, f0 + 3], 'bandpass', fs=FS, output='sos'), x, axis=0)
        on = np.where(m > 0)[0]
        gaps = np.diff(on)
        for i in on[m[on] == mk]:
            if i > FS and i + 3 * FS < len(x): eps.append(x[i - FS:i + 3 * FS])
    E = np.array(eps); t = (np.arange(E.shape[1]) - FS) / FS
    A = hilbert(E, axis=1); itc = np.abs((A / np.abs(A)).mean(0))       # phase lock over trials
    env_single = np.abs(A).mean(0)                                        # power, lock or not
    r = {'trials': len(E), 'trial_gap_s': round(float(np.median(gaps)) / FS, 2)}
    names = ['TP9', 'AF7', 'AF8', 'TP10', 'AUX']
    for c, n in enumerate(names):
        pre = env_single[(t > -0.8) & (t < -0.1), c].mean(); post = env_single[(t > 0.5) & (t < 1.5), c].mean()
        e = env_single[:, c]; lo, hi = pre + 0.1 * (post - pre), pre + 0.9 * (post - pre)
        rise = None
        if post > pre * 1.1:
            i10 = np.argmax((t > -0.2) & (e > lo)); i90 = np.argmax((t > -0.2) & (e > hi)); rise = round(float(t[i90] - t[i10]) * 1000)
        r[n] = {'echo_vs_before': round(float(post / pre), 2), 'phase_lock_during': round(float(itc[(t > 0.5) & (t < 1.5), c].mean()), 2),
                'phase_lock_before': round(float(itc[(t > -0.8) & (t < -0.1), c].mean()), 2), 'rise_10_90_ms': rise}
    out[f'{f0}Hz'] = r; print(f0, r, flush=True)
json.dump(out, open('leak_results.json', 'w'), indent=1)
