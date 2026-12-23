# OpenNeuro ds005429 (CC0): local-global tone sequences, 64-ch EEG at 2500 Hz, 15 people. The SAME five-tone pattern is common in one
# block and rare (20%) in another, so only expectation differs. Streams each run, keeps 9 channels at 100 Hz, no raw file kept.
# usage: python3 -I fetch_ds005429.py OUTDIR
import sys, os, re, numpy as np, urllib.request, scipy.io as sio, csv, io
from scipy.signal import decimate, butter, sosfiltfilt
from concurrent.futures import ThreadPoolExecutor
B = 'https://s3.amazonaws.com/openneuro.org/ds005429'; out = sys.argv[1]
KEEP = ['Fp1', 'Fpz', 'Fp2', 'AF7', 'AF8', 'TP9', 'TP10', 'Cz', 'Pz']
def get(u): return urllib.request.urlopen(u).read()
def listkeys(prefix):
    t = get(f'https://s3.amazonaws.com/openneuro.org/?prefix={prefix}&max-keys=50').decode(); return re.findall(r'<Key>([^<]+)</Key>', t)
def one(n):
    sub = f'sub-{n:02d}'; dst = f'{out}/{sub}.npz'
    if os.path.exists(dst): return sub, 'have'
    if n == 5: return sub, 'skipped (three runs, different layout)'
    try:
        seqkey = [k for k in listkeys(f'ds005429/sourcedata/{sub}/ses-LGeffect/') if 'stimulation_SEQUENCE' in k][0]
        open(f'{out}/{sub}_seq.mat', 'wb').write(get(f'https://s3.amazonaws.com/openneuro.org/{seqkey}'))
        S = sio.loadmat(f'{out}/{sub}_seq.mat', squeeze_me=True)['SEQUENCE']; os.remove(f'{out}/{sub}_seq.mat')
        res = {}
        for run in (1, 2):
            base = f'{B}/{sub}/ses-LGeffect/eeg/{sub}_ses-LGeffect_task-LocalGlobal_run-{run}'
            hdr = get(base + '_eeg.vhdr').decode().split('[Coordinates]')[0]; si = float(re.search(r'SamplingInterval=([\d.]+)', hdr).group(1)); fs = 1e6 / si
            nch = int(re.search(r'NumberOfChannels=(\d+)', hdr).group(1)); names = [re.match(r'Ch\d+=([^,]+)', l).group(1) for l in hdr.splitlines() if re.match(r'Ch\d+=', l)]
            res_uv = [float(re.match(r'Ch\d+=[^,]*,[^,]*,([\d.]+)', l).group(1)) for l in hdr.splitlines() if re.match(r'Ch\d+=', l)]
            raw = np.frombuffer(get(base + '_eeg.eeg'), dtype='<i2'); raw = raw[:len(raw) // nch * nch].reshape(-1, nch)
            idx = [names.index(k) for k in KEEP]; x = raw[:, idx].astype(np.float32) * np.array([res_uv[i] for i in idx], np.float32); del raw
            q = int(round(fs / 100)); 
            for f in ([5, 5, int(q // 25)] if q % 25 == 0 else [q]): x = decimate(x.astype(np.float64), f, axis=0, zero_phase=True) if f > 1 else x
            x = sosfiltfilt(butter(2, [0.5, 30], 'bandpass', fs=100, output='sos'), x, axis=0).astype(np.float32)
            ev = list(csv.DictReader(io.StringIO(get(base + '_events.tsv').decode()), delimiter='\t'))
            first = np.array([(int(e['begsample']) - int(float(e['offset']))) / fs for e in ev])  # first tone of each quintlet, seconds
            res[run] = (x, first)
        # label every quintlet: block's standard pattern + pattern played
        rows = []; k = 0
        for bi, b in enumerate(S):
            b = np.asarray(b); std = tuple(b[0])
            for ti, q5 in enumerate(b): rows.append((bi, ti, ''.join(map(str, std)), ''.join(map(str, q5))))
        np.savez(dst, x1=res[1][0], t1=res[1][1], x2=res[2][0], t2=res[2][1], rows=np.array(rows), names=np.array(KEEP))
        return sub, f'ok {len(rows)} quintlets, {len(res[1][1])}+{len(res[2][1])} epochs'
    except Exception as e: return sub, f'FAIL {type(e).__name__} {e}'
os.makedirs(out, exist_ok=True)
with ThreadPoolExecutor(3) as ex:
    for r in ex.map(one, range(1, 16)): print(*r, flush=True)
