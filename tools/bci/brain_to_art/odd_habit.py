# Boredom meter: does the ear-spot reaction to surprising sounds fade as they repeat (habituation), and can a
# no-teaching model see that fade? Score each novel sound with the model trained on other people; compare first
# 10 vs last 10 novel sounds, per person.
import numpy as np, sys, json, glob
sys.argv = ['x', '202']; exec(open('/home/user/bcitest/scripts/odd_lab.py').read().split('files = ')[0])
files = sorted(glob.glob('/home/user/bcitest/odd/sub-*.npz')); D = {f[-11:-4]: load(f, 'muse') for f in files}
D = {k: v for k, v in D.items() if v[1].sum() >= 20}
first, last, diffs = [], [], []
for name, (F, Y, Ep) in D.items():
    Fo = np.concatenate([v[0] for k, v in D.items() if k != name]); yo = np.concatenate([v[1] for k, v in D.items() if k != name])
    w, b = lda(Fo, yo); s = F @ w + b; base = s[Y == 0].mean(); sd = s[Y == 0].std()
    sn = (s[Y == 1] - base) / sd; k = len(sn) // 3
    first.append(sn[:k].mean()); last.append(sn[-k:].mean()); diffs.append(sn[:k].mean() - sn[-k:].mean())
first, last, diffs = map(np.array, (first, last, diffs))
from scipy.stats import wilcoxon
out = {'people': len(D), 'reaction_first_third': round(float(first.mean()), 2), 'reaction_last_third': round(float(last.mean()), 2),
       'people_fading': int((diffs > 0).sum()), 'wilcoxon_p': float(wilcoxon(diffs).pvalue)}
print(out); json.dump(out, open('odd_habit.json', 'w'), indent=1)
