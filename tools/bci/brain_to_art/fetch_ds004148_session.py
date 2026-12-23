# Downloads a few CC0 OpenNeuro ds004148 recordings, keeps only Muse positions
# (AF7, AF8, TP9, TP10 re-referenced to Fpz, like a Muse), resampled to 256 Hz.
import sys, os, subprocess, numpy as np
from scipy.signal import resample_poly
ALL = "Fp1 AF3 AF7 Fz F1 F3 F5 F7 FC1 FC3 FC5 FT7 Cz C1 C3 C5 T7 CP1 CP3 CP5 TP7 TP9 Pz P1 P3 P5 P7 PO3 PO7 Oz O1 Fpz Fp2 AF4 AF8 F2 F4 F6 F8 FC2 FC4 FC6 FT8 C2 C4 C6 T8 CPz CP2 CP4 CP6 TP8 TP10 P2 P4 P6 P8 POz PO4 PO8 O2".split()
IDX = [ALL.index(c) for c in ("AF7", "AF8", "TP9", "TP10")]; REF = ALL.index("Fpz")
ses = os.environ.get("SES", "session1"); out = sys.argv[1]; os.makedirs(out, exist_ok=True)
for sub in sys.argv[2:]:
    for task in ("eyesclosed", "eyesopen", "mathematic"):
        dst = f"{out}/sub-{sub}_{ses}_{task}.npy" if ses != "session1" else f"{out}/sub-{sub}_{task}.npy"
        if os.path.exists(dst): continue
        url = f"https://s3.amazonaws.com/openneuro.org/ds004148/sub-{sub}/ses-{ses}/eeg/sub-{sub}_ses-{ses}_task-{task}_eeg.eeg"
        tmp = f"/tmp/ds_{sub}_{task}.eeg"
        subprocess.run(["curl", "-s", "-f", "-m", "300", "-o", tmp, url], check=True)
        d = np.fromfile(tmp, np.float32).reshape(-1, 61); os.remove(tmp)
        x = d[:, IDX] - d[:, [REF]]
        x = resample_poly(x, 64, 125, axis=0).astype(np.float32)  # 500 -> 256 Hz
        np.save(dst, x); print(dst, x.shape, flush=True)
