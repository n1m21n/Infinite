# OpenNeuro ds003516 (CC0): 25 people, two audiobooks at once (left/right), attend one. 47 scalp channels, 500 Hz, nose ref.
# Keeps every scalp channel band-passed 1-15 Hz at 62.5 Hz (small), deletes the big raw file after each person.
# usage: python3 -I fetch_ds003516.py OUT TMP
import sys, os, numpy as np, urllib.request, scipy.io, csv, io
from scipy.signal import butter, sosfiltfilt, decimate
from concurrent.futures import ThreadPoolExecutor
B = 'https://s3.amazonaws.com/openneuro.org/ds003516'; out, tmp = sys.argv[1], sys.argv[2]
T = 'task-AttendedSpeakerParadigmOwnName'
def one(n):
    sub = f'sub-{n:03d}'; dst = f'{out}/{sub}.npz'
    if os.path.exists(dst): return sub, 'have'
    base = f'{B}/{sub}/eeg/{sub}_{T}'; w = f'{tmp}/{sub}'
    try:
        urllib.request.urlretrieve(base + '_eeg.set', w + '.set'); urllib.request.urlretrieve(base + '_eeg.fdt', w + '.fdt')
        ev = urllib.request.urlopen(base + '_events.tsv').read().decode()
        ch = urllib.request.urlopen(base + '_channels.tsv').read().decode()
    except Exception as e: return sub, f'skip {e}'
    S = scipy.io.loadmat(w + '.set', squeeze_me=True, struct_as_record=False); E = S['EEG'] if 'EEG' in S else S
    nb, pn, sr = int(E.nbchan), int(E.pnts), float(E.srate)
    names = [c.labels for c in E.chanlocs]
    X = np.fromfile(w + '.fdt', dtype='<f4').reshape(pn, nb)
    keep = [i for i, c in enumerate(names) if c not in ('E19', 'E20')]
    x = X[:, keep].astype(np.float64); x -= x.mean(0)
    sos = butter(4, [1, 15], 'bandpass', fs=sr, output='sos'); x = sosfiltfilt(sos, x, axis=0)
    q = int(round(sr / 62.5)); x = decimate(x, 1, axis=0)[::q].astype(np.float32) if q > 1 else x.astype(np.float32)
    rows = list(csv.DictReader(io.StringIO(ev), delimiter='\t'))
    st = np.array([float(r['onset']) for r in rows if r['value'].strip() == 'StartTrigger'])
    cond = [r['value'].strip() for r in rows if r['value'].strip() in ('omni', 'beam')]
    np.savez(dst, x=x, fs=sr / q, start=st, names=np.array([names[i] for i in keep]), cond=np.array(cond))
    os.remove(w + '.fdt'); os.remove(w + '.set')
    return sub, f'{x.shape} start={st} sr={sr}'
with ThreadPoolExecutor(5) as ex:
    for r in ex.map(one, range(1, 26)): print(*r, flush=True)
