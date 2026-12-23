# Which Muse spot carries the novel-sound reaction? Ear spots (TP9/TP10) = brain-ish; forehead spots (AF7/AF8) =
# also eyes. No teaching (model from other people), choice after 8 sounds.
import numpy as np, sys, json
sys.argv = ['x', '202']; src = open('/home/user/bcitest/scripts/odd_lab.py').read().split('files = ')[0]; exec(src)
import glob
files = sorted(glob.glob('/home/user/bcitest/odd/sub-*.npz')); D = {f[-11:-4]: load(f, 'muse') for f in files}
D = {k: v for k, v in D.items() if v[1].sum() >= 15}
nb = len(bins); out = {}
for name_, chs in (('ears TP9+TP10', [0, 3]), ('forehead AF7+AF8', [1, 2]), ('all four', [0, 1, 2, 3])):
    cols = np.concatenate([np.arange(c * nb, (c + 1) * nb) for c in chs]); acc = []
    for name, (F, Y, Ep) in D.items():
        Fo = np.concatenate([v[0][:, cols] for k, v in D.items() if k != name]); yo = np.concatenate([v[1] for k, v in D.items() if k != name])
        w, b = lda(Fo, yo); acc.append(choice(F[:, cols] @ w + b, Y, 8, np.random.default_rng(0)))
    out[name_] = {'no_teaching_8': round(float(np.mean(acc)), 3), 'share_over_80': round(float((np.array(acc) > .8).mean()), 2)}; print(name_, out[name_], flush=True)
json.dump(out, open('odd_chan_202.json', 'w'), indent=1)
