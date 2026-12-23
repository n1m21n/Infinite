# Cache per-cycle harmonic coefficients (h1, h2 of the 540 ms cycle) for every run: tiny, reusable.
import sys, glob, os, numpy as np
_R, _O = sys.argv[1], sys.argv[2]
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'attn.py')).read().split('res = {}')[0])
ROOT, OUT = _R, _O
for sub in sorted(glob.glob(f'{ROOT}/eeg/sub-*')):
    sid = os.path.basename(sub); out = {}
    if os.path.exists(f'{OUT}/{sid}.npz'): continue
    for f in sorted(glob.glob(f'{sub}/eeg/*.vhdr')):
        task = f.split('task-')[1].split('_')[0]; run = int(f.split('run-')[1].split('_')[0])
        x, ch, samp, code = load(f); V = views(x, ch)
        for so in (1, 0):
            cy = cycles(x, samp, code, so)
            for v in V:
                E = np.stack([V[v][:, a:a + CYC] for a, _ in cy])  # cycles x ch x CYC
                out[f'{v}|so{so}|run{run}|task{TASK[task]}'] = (E @ BASIS.T).astype(np.complex64)  # cycles x ch x 2
                if v == 'muse4' and so == 1: out[f'wave|muse4|run{run}|task{TASK[task]}'] = E.mean(0)
                if v == 'all64' and so == 1: out[f'wave|all64|run{run}|task{TASK[task]}'] = E.mean(0)
        del x, V
    np.savez(f'{OUT}/{sid}.npz', **out); print(sid, flush=True)
