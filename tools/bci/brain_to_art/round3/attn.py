# Phase-tag attention readout: 3 interleaved tone streams (one tone every 540 ms each, offset 180 ms).
# Attending a stream boosts its responses, so the 1.85 Hz component of the cycle-locked EEG rotates by 120 deg per stream.
# Sound is identical in every run; only attention changes, so an earphone/electrical leak cannot create the difference.
import sys, glob, os, json, numpy as np, mne
from scipy.signal import butter, sosfiltfilt
mne.set_log_level('ERROR')
ROOT, OUT = sys.argv[1], sys.argv[2]
FS = 100; CYC = 54  # 540 ms cycle at 100 Hz
TASK = {'low': 0, 'mid': 1, 'high': 2}
VIEWS = {'muse4': ['AF7', 'AF8', 'TP9', 'TP10'], 'eog2': ['vEOG', 'hEOG']}
def load(f):
    r = mne.io.read_raw_brainvision(f, eog=('hEOG', 'vEOG'), preload=True)
    ev, ids = mne.events_from_annotations(r); inv = {v: k for k, v in ids.items()}
    code = np.array([int(inv[c].split('S')[-1]) if 'Stimulus' in inv[c] else -1 for c in ev[:, 2]])
    x = r.get_data() * 1e6; ch = r.ch_names
    x = sosfiltfilt(butter(4, [0.5, 20], 'bandpass', fs=r.info['sfreq'], output='sos'), x, axis=1)[:, ::int(r.info['sfreq'] // FS)]
    return x.astype(np.float32), ch, ev[:, 0] // int(r.info['sfreq'] // FS), code
def cycles(x, samp, code, standards_only):
    """One 540 ms epoch per cycle, starting at each stream-1 tone; drop cycles with a deviant or the tone after one if standards_only."""
    s1 = np.where(np.isin(code, (1, 129)))[0]; out = []
    devs = samp[np.isin(code, (2, 8, 32, 129, 132, 144))]
    for i in s1:
        a = samp[i]
        if code[i] != 1 and standards_only: continue
        if standards_only and np.any((devs > a) & (devs < a + CYC)): continue
        if a + CYC <= x.shape[1]: out.append((a, x[:, a:a + CYC]))
    return out
def views(x, ch):
    eeg = [i for i, c in enumerate(ch) if c not in ('vEOG', 'hEOG')]
    E = x[[ch.index('vEOG'), ch.index('hEOG')]].astype(np.float64); X = x[eeg].astype(np.float64)
    x = x.copy(); x[eeg] = (X - (X @ E.T) @ np.linalg.inv(E @ E.T) @ E).astype(np.float32)  # eye signal regressed out of every EEG sensor
    fpz = (x[ch.index('Fp1')] + x[ch.index('Fp2')]) / 2
    return {'muse4': np.array([x[ch.index(c)] - fpz for c in VIEWS['muse4']]),
            'all64': x[eeg] - x[eeg].mean(0), 'eog2': np.array([x[ch.index(c)] for c in VIEWS['eog2']])}
k = np.arange(CYC); HARM = [1, 2, 4, 5, 7, 8, 10]  # every harmonic that is not a multiple of 3 carries the 120 deg turn
BASIS = np.exp(-2j * np.pi * np.outer(HARM, k) / CYC)
def feat(avg):  # avg: ch x CYC -> real vector of harmonic 1,2 coefficients
    c = avg @ BASIS.T  # ch x 2
    return np.r_[c.real.ravel(), c.imag.ravel()]
res = {}
for sub in sorted(glob.glob(f'{ROOT}/eeg/sub-*')):
    sid = os.path.basename(sub); runs = []
    for f in sorted(glob.glob(f'{sub}/eeg/*.vhdr')):
        task = f.split('task-')[1].split('_')[0]; run = int(f.split('run-')[1].split('_')[0])
        x, ch, samp, code = load(f); V = views(x, ch)
        for so in (True, False):
            cy = cycles(x, samp, code, so)
            runs.append(dict(task=TASK[task], run=run, so=so, V={v: np.stack([V[v][:, a:a + CYC] for a, _ in cy]) for v in V}))
        del x
    res[sid] = {}
    for so in (True, False):
        R = [r for r in runs if r['so'] == so]
        for v in ('muse4', 'all64', 'eog2'):
            # per-run full average (for templates and cross-person)
            full = {r['run']: (r['task'], r['V'][v].mean(0)) for r in R}
            res[sid][f'avg|{v}|so={so}'] = {str(run): [t, a.tolist()] for run, (t, a) in full.items()}
            for W in (2, 5, 10, 20, 40):
                n = max(1, int(round(W / 0.54))); hit = tot = 0
                for r in R:  # leave-one-run-out: templates from the other 5 runs
                    tmpl = np.array([feat(np.mean([a for run, (t, a) in full.items() if t == c and run != r['run']], 0)) for c in range(3)])
                    tmpl -= tmpl.mean(0)
                    E = r['V'][v]
                    for s in range(0, len(E) - n + 1, n):
                        f_ = feat(E[s:s + n].mean(0)); f_ -= 0
                        sc = [np.dot(f_ - tmpl.mean(0), t_) / (np.linalg.norm(t_) + 1e-9) for t_ in tmpl]
                        hit += int(np.argmax(sc) == r['task']); tot += 1
                res[sid][f'within|{v}|so={so}|W={W}s'] = [hit / max(tot, 1), tot]
    print(sid, {k_: round(v_[0], 2) for k_, v_ in res[sid].items() if k_.startswith('within') and 'so=True' in k_ and ('W=10s' in k_ or 'W=2s' in k_)}, flush=True)
json.dump(res, open(OUT, 'w'))
