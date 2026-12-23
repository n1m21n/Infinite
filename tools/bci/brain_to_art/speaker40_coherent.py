# Follow-up to speaker40.py: the app knows the exact 40 Hz phase it plays, so detect the echo by its phase, not its power.
# Learn each person's echo phase on trials 1-3 (sound windows only), test stim-vs-silence on trials 4-6. usage: python3 -I speaker40_coherent.py RAWDIR
import sys, glob, json, numpy as np
from scipy.signal import butter, sosfiltfilt
FS = 250; D = sys.argv[1]; W = 2 * FS; hann = np.hanning(W)[:, None]
CH = 'Fp1 Fp2 F7 F3 Fz F4 F8 T7 C3 Cz C4 T8 P7 P3 Pz P4 P8 O1 O2'.split(); MUSE = [CH.index(c) for c in ('Fp1', 'Fp2', 'T7', 'T8')]
def coef(seg, f=40.0): return np.fft.rfft(seg * hann, axis=0)[int(round(f * W / FS))]
def auc(a, b): return float((a[:, None] > b[None, :]).mean() + 0.5 * (a[:, None] == b[None, :]).mean())
out = {}; phases = []
for f in sorted(glob.glob(D + '/sub-*_Gamma.txt')):
    sid = f.split('/')[-1][:7]; x = np.loadtxt(f); x = x - x.mean(1, keepdims=True)
    x = sosfiltfilt(butter(4, [5, 100], 'bandpass', fs=FS, output='sos'), x, axis=0)
    on = {t: [] for t in range(6)}; off = {t: [] for t in range(6)}
    for t in range(6):
        a = t * 60 * FS
        for s in range(a + FS, a + 40 * FS - W + 1, W): on[t].append(coef(x[s:s + W]))
        for s in range(a + 42 * FS, min(a + 60 * FS, len(x)) - W + 1, W): off[t].append(coef(x[s:s + W]))
    r = {}
    for name, idx in (('muse4', MUSE), ('all19', list(range(19)))):
        res = []
        for tr_t, te_t in (([0, 1, 2], [3, 4, 5]), ([3, 4, 5], [0, 1, 2])):
            tr = np.array([c for t in tr_t for c in on[t]])[:, idx]; w = tr.mean(0); w = np.conj(w) / (np.abs(w) + 1e-12)   # learned phase per sensor (unit weight)
            sc = lambda L: np.array([np.real((c[idx] * w).sum()) / (np.abs(c[idx]).sum() + 1e-12) for c in L])
            a = sc([c for t in te_t for c in on[t]]); b = sc([c for t in te_t for c in off[t]]); res.append(auc(a, b))
        r['auc_' + name] = round(float(np.mean(res)), 3)
    allon = np.array([c for t in range(6) for c in on[t]]); phases.append(np.angle(allon.mean(0)))
    out[sid] = r; print(sid, r, flush=True)
a4 = np.array([v['auc_muse4'] for v in out.values()]); a19 = np.array([v['auc_all19'] for v in out.values()])
P = np.array(phases); cons = np.abs(np.exp(1j * P).mean(0))
print('mean AUC muse4', a4.mean().round(3), 'people >0.8:', int((a4 > 0.8).sum()), '/', len(a4), '| all19', a19.mean().round(3), int((a19 > 0.8).sum()))
print('phase agreement between people per channel (0 none, 1 same):', dict(zip(CH, cons.round(2))))
out['summary'] = {'auc_muse4_mean': float(a4.mean()), 'auc_all19_mean': float(a19.mean()), 'muse4_above_0.8': int((a4 > 0.8).sum()), 'all19_above_0.8': int((a19 > 0.8).sum()), 'people': len(a4), 'phase_agreement': dict(zip(CH, cons.round(2).tolist()))}
json.dump(out, open('results/speaker40_coherent_results.json', 'w'), indent=1)
