# Streams CC0 OpenNeuro ds003004 (Imagined Emotion) and keeps only the channels nearest the Muse spots
# (AF7, AF8, TP9, TP10), re-referenced to the channel nearest Fpz, like a Muse. 256 Hz already.
import sys, os, subprocess, numpy as np, urllib.request, json
import mne
out = sys.argv[1]; os.makedirs(out, exist_ok=True)
std = mne.channels.make_standard_montage('standard_1005').get_positions()['ch_pos']
WANT = ['AF7', 'AF8', 'TP9', 'TP10', 'Fpz']
def unit(v): v = np.asarray(v, float); return v / np.linalg.norm(v, axis=-1, keepdims=True)
for sub in sys.argv[2:]:
    dst = f'{out}/emo-{sub}.npz'
    if os.path.exists(dst): continue
    B = f'https://s3.amazonaws.com/openneuro.org/ds003004/sub-{sub}/eeg/sub-{sub}_task-ImaginedEmotion'
    el = urllib.request.urlopen(B + '_electrodes.tsv').read().decode().strip().split('\n')[1:]
    names = [l.split('\t')[0] for l in el]; P = np.array([[float(v) for v in l.split('\t')[1:4]] for l in el])
    c = P.mean(0); U = unit(P - c)                        # ARS: x anterior, y right, z up
    pick = []
    for w in WANT:
        r = std[w]; t = unit([r[1], r[0], r[2]])          # RAS -> ARS
        pick.append(int(np.argmax(U @ t)))
    nch = len(names)
    ev = urllib.request.urlopen(B + '_events.tsv').read().decode()
    p = subprocess.Popen(['curl', '-s', '-f', B + '_eeg.fdt'], stdout=subprocess.PIPE)
    keep = []; row = nch * 4; buf = b''
    while True:
        chunk = p.stdout.read(row * 25600)
        if not chunk: break
        buf += chunk; n = len(buf) // row
        if n:
            a = np.frombuffer(buf[:n * row], np.float32).reshape(n, nch)[:, pick]; keep.append(a.copy()); buf = buf[n * row:]
    p.wait(); x = np.concatenate(keep)
    eeg = (x[:, :4] - x[:, [4]]).astype(np.float32)
    np.savez(dst, eeg=eeg, events=ev, picked=np.array([names[i] for i in pick]), angle=np.array(
        [float(np.degrees(np.arccos(np.clip(U[i] @ unit([std[w][1], std[w][0], std[w][2]]), -1, 1)))) for i, w in zip(pick, WANT)]))
    print(dst, eeg.shape, [names[i] for i in pick], flush=True)
