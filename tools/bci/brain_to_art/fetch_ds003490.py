# OpenNeuro ds003490 (CC0): 3-stimulus auditory oddball, 64-ch BrainVision, 500 Hz. Keep Muse spots + Fp1/Fp2/Pz/Cz.
import sys, os, numpy as np, urllib.request, scipy.io, csv, io
from scipy.signal import resample_poly
B = 'https://s3.amazonaws.com/openneuro.org/ds003490'; out = sys.argv[1]; tmp = sys.argv[2]
KEEP = ['TP9', 'AF7', 'AF8', 'TP10', 'Fp1', 'Fp2', 'Pz', 'Cz']
for n in range(1, 51):
    sub = f'sub-{n:03d}'; dst = f'{out}/{sub}.npz'
    if os.path.exists(dst): continue
    base = f'{B}/{sub}/ses-01/eeg/{sub}_ses-01_task-Rest_eeg'
    try:
        urllib.request.urlretrieve(base + '.set', f'{tmp}/x.set'); urllib.request.urlretrieve(base + '.fdt', f'{tmp}/x.fdt')
        ev = urllib.request.urlopen(f'{B}/{sub}/ses-01/eeg/{sub}_ses-01_task-Rest_events.tsv').read().decode()
    except Exception as e:
        print(sub, 'skip', e, flush=True); continue
    S = scipy.io.loadmat(f'{tmp}/x.set', squeeze_me=True, struct_as_record=False)
    E = S['EEG'] if 'EEG' in S else None
    nb = int(E.nbchan if E is not None else S['nbchan']); pn = int(E.pnts if E is not None else S['pnts'])
    labels = [c.labels for c in (E.chanlocs if E is not None else S['chanlocs'])]
    X = np.fromfile(f'{tmp}/x.fdt', dtype='<f4').reshape(pn, nb)
    idx = [labels.index(k) for k in KEEP]; x = resample_poly(X[:, idx].astype(np.float64), 64, 125, axis=0).astype(np.float32)
    rows = list(csv.DictReader(io.StringIO(ev), delimiter='\t'))
    on = np.array([float(r['onset']) for r in rows if r['value'].strip() in ('S200', 'S201', 'S202')])
    code = np.array([int(r['value'].strip()[1:]) for r in rows if r['value'].strip() in ('S200', 'S201', 'S202')])
    np.savez(dst, x=x, onset=on, code=code, chans=KEEP)
    os.remove(f'{tmp}/x.fdt'); print(sub, x.shape, np.unique(code, return_counts=True), flush=True)
