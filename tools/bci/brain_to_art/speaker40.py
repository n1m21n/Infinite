# Is the 40 Hz sound echo in the EEG brain or earphone leak? Free data where the sound comes from LOUDSPEAKERS 50 cm away,
# not earphones (OpenNeuro ds003800, CC0, 13 older adults, 19 scalp channels, 250 Hz, 6 x (40 s sound, 20 s silence)).
# Sound: 5 kHz tone switched on/off 40 times a second. usage: python3 -I speaker40.py RAWDIR
import sys, glob, json, numpy as np
from scipy.signal import butter, sosfiltfilt
FS = 250; D = sys.argv[1]
CH = 'Fp1 Fp2 F7 F3 Fz F4 F8 T7 C3 Cz C4 T8 P7 P3 Pz P4 P8 O1 O2'.split()
MUSE = [CH.index(c) for c in ('Fp1', 'Fp2', 'T7', 'T8')]   # nearest 10-20 spots to AF7 AF8 TP9 TP10
W = 2 * FS; fr = np.fft.rfftfreq(W, 1 / FS); hann = np.hanning(W)[:, None]
def coef(seg, f): return (np.fft.rfft(seg * hann, axis=0)[int(round(f * W / FS))])
def logsnr(seg, f=40.0):
    X = np.abs(np.fft.rfft(seg * hann, axis=0)) ** 2; k = int(round(f * W / FS)); nb = np.r_[X[k - 6:k - 2], X[k + 3:k + 7]].mean(0)
    return np.log(X[k - 1:k + 2].mean(0) / nb)
res = {}; allA = []
for f in sorted(glob.glob(D + '/sub-*_Gamma.txt')):
    sid = f.split('/')[-1][:7]; x = np.loadtxt(f); x = x - x.mean(1, keepdims=True)  # average reference
    x = sosfiltfilt(butter(4, [5, 100], 'bandpass', fs=FS, output='sos'), x, axis=0)
    st, ca, rs, cr = [], [], [], []
    for t in range(6):
        a = t * 60 * FS
        for s in range(a + FS, a + 40 * FS - W + 1, W): st.append(x[s:s + W])          # sound on (skip first second)
        for s in range(a + 42 * FS, min(a + 60 * FS, len(x)) - W + 1, W): rs.append(x[s:s + W])     # silence (skip first 2 s: no ringing)
    S = np.array([logsnr(w) for w in st]); R = np.array([logsnr(w) for w in rs])
    cs = np.array([coef(w, 40.0) for w in st]); cr = np.array([coef(w, 40.0) for w in rs])
    itpc = lambda c: np.abs((c / np.abs(c)).mean(0))
    # neighbouring frequencies as controls (should show nothing)
    ctrl = np.mean([itpc(np.array([coef(w, g) for w in st])) for g in (36.0, 38.0, 42.0, 44.0)], 0)
    r = {'n_on': len(st), 'n_off': len(rs), 'snr_on_all': float(S.mean()), 'snr_off_all': float(R.mean()),
         'itpc40_on_all': float(itpc(cs).mean()), 'itpc40_off_all': float(itpc(cr).mean()), 'itpc_ctrl_on_all': float(ctrl.mean()),
         'itpc40_on_per_ch': np.round(itpc(cs), 2).tolist(), 'snr_on_per_ch': np.round(S.mean(0), 2).tolist(), 'snr_off_per_ch': np.round(R.mean(0), 2).tolist()}
    for name, idx in (('muse4', MUSE), ('all19', list(range(19)))):
        a, b = S[:, idx].sum(1), R[:, idx].sum(1)
        r['auc_' + name] = float((a[:, None] > b[None, :]).mean() + 0.5 * (a[:, None] == b[None, :]).mean())
    res[sid] = r; print(sid, {k: (round(v, 3) if isinstance(v, float) else v) for k, v in r.items() if not k.endswith('per_ch')}, flush=True)
    allA.append(r)
agg = {k: round(float(np.mean([r[k] for r in allA])), 3) for k in allA[0] if not k.endswith('per_ch') and not k.startswith('n_')}
agg['people'] = len(allA); agg['people_auc_muse4_above_0.8'] = int(sum(r['auc_muse4'] > 0.8 for r in allA))
agg['mean_itpc40_on_per_ch'] = np.round(np.mean([r['itpc40_on_per_ch'] for r in allA], 0), 2).tolist()
print(agg); res['summary'] = agg; json.dump(res, open('results/speaker40_results.json', 'w'), indent=1)
