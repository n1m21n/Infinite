#!/usr/bin/env python3
"""H1-H4 metrics for every rendered condition against its input.

    metrics.py DATA_DIR RENDER_DIR OUT.json [--clips N]

Ground truth F0 is pYIN (librosa), never Infinite's own detector, refined per frame to the least-squares\nF0 of the measured partials (pYIN's grid is 10 cents), cached per wav in <wav>.f0.npz.
Every output is first aligned to its input by cross-correlating log-RMS envelopes (latency differs
per effect), then measured frame by frame (hop 256 at 44.1 kHz = 5.8 ms).

Metrics (one number per clip and condition; the report takes medians over clips):
  note_err_c   note-centre error: |median cents of a note - nearest A440 semitone|, notes taken from
               the input (runs of one rounded semitone, >= 100 ms voiced)
  note_err_long_c  the same on notes >= 400 ms only (diagnostic added after sign-off: held notes
               apart from short passing notes and slides)
  motion_err_c RMS cents the movement inside notes changed (diagnostic added after sign-off: the depth
               ratio cannot see a vibrato turned into a staircase)
  vib_ratio    vibrato depth after / before (3-9 Hz band of the cents curve, notes >= 400 ms),
               vibrato clips only
  partial_dev_c  median |cents| of partials 2-8 off k x (least-squares F0 from the partials)
  env_db       RMS dB difference of the harmonic envelope (1/6-octave bands, 200-5000 Hz, level removed)
  gate_viol    share of unvoiced (input pYIN) frames above -50 dBFS, plus every frame of fry clips,
               that the effect changed by more than 3 dB RMS across 1/3-octave bands
  gate_viol_unv  the same on unvoiced frames only (diagnostic added after sign-off: VocalSet's fry
               takes are mostly modal notes with fry onsets, so "every frame of a fry clip" also
               counts notes any corrector should tune)
"""
import json
import os
import sys

import librosa
import numpy as np
import soundfile as sf
from scipy.ndimage import uniform_filter1d
from scipy.signal import butter, sosfiltfilt

HOP = 256
NFFT = 4096
FMIN, FMAX = 60.0, 1100.0


def load(path):
    x, sr = sf.read(path, dtype="float32")
    if x.ndim > 1:
        x = x[:, 0]
    return x, sr


def pyin(path, x, sr):
    cache = path + ".f0.npz"
    if os.path.exists(cache) and os.path.getmtime(cache) >= os.path.getmtime(path):
        d = np.load(cache)
        if "fine" in d:
            return d["fine"], d["voiced"]
    f0, voiced, _ = librosa.pyin(x, fmin=FMIN, fmax=FMAX, sr=sr, frame_length=2048, hop_length=HOP,
                                 center=True)
    fine = refine_f0(x, f0, voiced, sr)
    np.savez(cache, f0=f0, voiced=voiced, fine=fine)
    return fine, voiced


def refine_f0(x, f0, voiced, sr):
    """pYIN F0 is on a 10-cent grid; refine each voiced frame to the least-squares F0 of its partials
    (N=2048 STFT, so vibrato is not smeared). Frames with fewer than 3 partials keep pYIN's value."""
    logS = np.log(np.abs(librosa.stft(x, n_fft=2048, hop_length=HOP, window="hann", center=True)) + 1e-9)
    out = f0.copy()
    for t, found in partials(logS, f0, voiced, sr, kmax=6, nfft=2048):
        if len(found) >= 3:
            k = np.array([p[0] for p in found], float)
            f = np.array([p[1] for p in found])
            out[t] = np.dot(k, f) / np.dot(k, k)
    return out


def align(x, y, max_lag=8192):
    """Samples to drop from the start of y so it lines up with x."""
    def env(s):
        n = len(s) // 64
        return np.log(np.sqrt(np.mean(s[: n * 64].reshape(n, 64) ** 2, axis=1)) + 1e-5)
    ex, ey = env(x), env(y)
    m = min(len(ex), len(ey))
    ex, ey = ex[:m] - ex[:m].mean(), ey[:m] - ey[:m].mean()
    best, lag = -np.inf, 0
    for k in range(-max_lag // 64, max_lag // 64 + 1):
        a = ex[max(-k, 0): m - max(k, 0)]
        b = ey[max(k, 0): m - max(-k, 0)]
        c = float(np.dot(a, b))
        if c > best:
            best, lag = c, k
    coarse = lag * 64
    # refine to the sample on the waveform, +-64 around the coarse lag
    seg = slice(len(x) // 4, len(x) // 4 + 16384)
    xs = x[seg]
    best, fine = -np.inf, coarse
    for k in range(coarse - 64, coarse + 65):
        lo = seg.start + k
        if lo < 0 or lo + len(xs) > len(y):
            continue
        c = float(np.dot(xs, y[lo: lo + len(xs)]))
        if c > best:
            best, fine = c, k
    return fine


def shift(y, lag, n):
    if lag >= 0:
        y = y[lag:]
    else:
        y = np.concatenate([np.zeros(-lag, y.dtype), y])
    return np.pad(y, (0, max(0, n - len(y))))[:n]


def cents(f0):
    return 1200 * np.log2(f0 / 440.0)


def notes_from(f0, voiced, sr, min_s):
    """Runs of one semitone, decided on the cents curve smoothed over ~2 vibrato periods (0.35 s) so a
    wide vibrato does not split its own note."""
    c = np.where(voiced, cents(np.where(voiced, f0, 440.0)), np.nan)
    w = max(1, int(0.35 * sr / HOP))
    sm = np.full_like(c, np.nan)
    i = 0
    while i < len(c):
        if np.isnan(c[i]):
            i += 1
            continue
        j = i
        while j < len(c) and not np.isnan(c[j]):
            j += 1
        sm[i:j] = uniform_filter1d(c[i:j], size=min(w, j - i), mode="nearest")
        i = j
    q = np.round(sm / 100.0)
    out, start = [], None
    for i in range(len(q) + 1):
        cur = q[i] if i < len(q) else np.nan
        if start is not None and (np.isnan(cur) or cur != q[start]):
            if (i - start) * HOP / sr >= min_s:
                out.append((start, i))
            start = None
        if start is None and i < len(q) and not np.isnan(cur):
            start = i
    return out


def note_err(f0, voiced, segs):
    errs = []
    for a, b in segs:
        v = voiced[a:b]
        if v.mean() < 0.8:
            continue
        m = np.median(cents(f0[a:b][v]))
        errs.append(abs(m - 100 * np.round(m / 100)))
    return float(np.median(errs)) if errs else None


def motion_err(f0x, vx, f0y, vy, segs):
    """RMS cents of how the movement inside each note changed: (out - in) minus its per-note median.
    A corrector that only moves note centres scores 0; one that flattens or steps a vibrato does not."""
    sq = []
    for a, b in segs:
        both = vx[a:b] & vy[a:b]
        if both.sum() < 8:
            continue
        d = cents(f0y[a:b][both]) - cents(f0x[a:b][both])
        sq.extend((d - np.median(d)) ** 2)
    return float(np.sqrt(np.mean(sq))) if sq else None


def vib_depth(f0, voiced, segs, sr):
    fs = sr / HOP
    sos = butter(2, [3.0, 9.0], btype="band", fs=fs, output="sos")
    d = []
    for a, b in segs:
        v = voiced[a:b]
        if (b - a) / fs < 0.4 or v.mean() < 0.95:
            continue
        c = cents(np.where(v, f0[a:b], np.nanmedian(f0[a:b][v])))
        band = sosfiltfilt(sos, c - c.mean())
        edge = int(0.1 * fs)
        d.append(2 * np.sqrt(2) * np.std(band[edge:-edge]))
    return d


def spectrum(x):
    S = np.abs(librosa.stft(x, n_fft=NFFT, hop_length=HOP, window="hann", center=True))
    return np.log(S + 1e-9)


def partials(logS, f0, voiced, sr, kmax=8, nfft=NFFT):
    """Per voiced frame: (k, peak Hz, peak dB) for partials 1..kmax found near k*f0."""
    bin_hz = sr / nfft
    out = []
    for t in range(min(logS.shape[1], len(f0))):
        if not voiced[t] or not np.isfinite(f0[t]):
            continue
        col = logS[:, t]
        top = col.max()
        found = []
        for k in range(1, kmax + 1):
            fk = k * f0[t]
            lo, hi = int((fk - 0.3 * f0[t]) / bin_hz), int((fk + 0.3 * f0[t]) / bin_hz) + 1
            if hi >= len(col) - 1 or lo < 1:
                break
            i = lo + int(np.argmax(col[lo:hi]))
            if i in (lo, hi - 1) or col[i] < top - np.log(10 ** (40 / 20)):
                continue
            a, b, c = col[i - 1], col[i], col[i + 1]
            p = 0.5 * (a - c) / (a - 2 * b + c)
            found.append((k, (i + p) * bin_hz, (b - 0.25 * (a - c) * p) * 20 / np.log(10)))
        out.append((t, found))
    return out


def partial_dev(parts):
    devs = []
    for _, found in parts:
        if len(found) < 4:
            continue
        k = np.array([p[0] for p in found], float)
        f = np.array([p[1] for p in found])
        f0 = np.dot(k, f) / np.dot(k, k)
        d = 1200 * np.log2(f / (k * f0))
        devs.extend(np.abs(d[k >= 2]))
    return float(np.median(devs)) if devs else None


BANDS6 = 200.0 * 2 ** (np.arange(0, 28) / 6.0)  # 200 Hz .. ~5 kHz


def envelope(parts):
    acc = np.zeros(len(BANDS6) - 1)
    cnt = np.zeros(len(BANDS6) - 1)
    for _, found in parts:
        if len(found) < 4:
            continue
        hz = np.array([p[1] for p in found])
        db = np.array([p[2] for p in found])
        centres = np.sqrt(BANDS6[:-1] * BANDS6[1:])
        inside = (centres >= hz.min()) & (centres <= hz.max())
        acc[inside] += np.interp(centres[inside], hz, db)
        cnt[inside] += 1
    with np.errstate(invalid="ignore"):
        return np.where(cnt > 20, acc / np.maximum(cnt, 1), np.nan)


def env_dist(ea, eb):
    ok = np.isfinite(ea) & np.isfinite(eb)
    if ok.sum() < 6:
        return None
    d = eb[ok] - ea[ok]
    return float(np.sqrt(np.mean((d - d.mean()) ** 2)))


BANDS3 = 100.0 * 2 ** (np.arange(0, 22) / 3.0)


def band_db(x, sr):
    S = np.abs(librosa.stft(x, n_fft=2048, hop_length=HOP, center=True)) ** 2
    f = np.fft.rfftfreq(2048, 1 / sr)
    rows = [S[(f >= lo) & (f < hi)].sum(axis=0) for lo, hi in zip(BANDS3[:-1], BANDS3[1:])]
    return 10 * np.log10(np.array(rows) + 1e-10)


def gate_viol(x, y, voiced, sr, fry):
    bx, by = band_db(x, sr), band_db(y, sr)
    n = min(bx.shape[1], by.shape[1], len(voiced))
    rms = 20 * np.log10(np.sqrt(np.mean(librosa.util.frame(np.pad(x, 1024), frame_length=2048,
                                                          hop_length=HOP) ** 2, axis=0)) + 1e-9)[:n]
    frames = (rms > -50) & ((~voiced[:n]) | fry)  # fry=False gives the unvoiced-only diagnostic
    if frames.sum() == 0:
        return None
    diff = np.sqrt(np.mean((by[:, :n] - bx[:, :n]) ** 2, axis=0))
    return float(np.mean(diff[frames] > 3.0))


def measure(inp, outp, sr_in, x, f0x, vx, notes_short, notes_long, parts_x, env_x, fry, vibrato):
    y, sr = load(outp)
    assert sr == sr_in
    lag = align(x, y)
    y = shift(y, lag, len(x))
    f0y, vy = pyin(outp, y, sr)  # cached on the aligned signal
    parts_y = partials(spectrum(y), f0y, vy, sr)
    r = {"lag": int(lag),
         "note_err_c": note_err(f0y, vy, notes_short),
         "note_err_long_c": note_err(f0y, vy, notes_long),
         "motion_err_c": motion_err(f0x, vx, f0y, vy, notes_short),
         "partial_dev_c": partial_dev(parts_y),
         "env_db": env_dist(env_x, envelope(parts_y)),
         "gate_viol": gate_viol(x, y, vx, sr, fry),
         "gate_viol_unv": gate_viol(x, y, vx, sr, False)}
    if vibrato:
        a, b = vib_depth(f0x, vx, notes_long, sr), vib_depth(f0y, vy, notes_long, sr)
        m = min(len(a), len(b))
        r["vib_ratio"] = float(np.median(np.array(b[:m]) / np.array(a[:m]))) if m else None
    return r


def main():
    args = sys.argv[1:]
    if len(args) < 3:
        print(__doc__)
        return 1
    data, renders, out_json = args[:3]
    limit = int(args[args.index("--clips") + 1]) if "--clips" in args else None
    results = json.load(open(out_json)) if os.path.exists(out_json) else {}
    clips = sorted(f for f in os.listdir(os.path.join(data, "natural")) if f.endswith(".wav"))[:limit]
    for clip in clips:
        fry, vibrato = "fry" in clip, "vibrato" in clip
        for version in ("natural", "synthetic"):
            inp = os.path.join(data, version, clip)
            # notes come from the input itself: the synthetic version is time-warped by the varispeed
            x, sr = load(inp)
            f0x, vx = pyin(inp, x, sr)
            notes_short = notes_from(f0x, vx, sr, 0.1)
            notes_long = notes_from(f0x, vx, sr, 0.4)
            parts_x = partials(spectrum(x), f0x, vx, sr)
            env_x = envelope(parts_x)
            key = f"{version}/input/{clip}"
            if key not in results or "note_err_long_c" not in results[key]:
                results[key] = {"note_err_c": note_err(f0x, vx, notes_short),
                                "note_err_long_c": note_err(f0x, vx, notes_long),
                                "partial_dev_c": partial_dev(parts_x)}
            for cond in sorted(os.listdir(os.path.join(renders, version))):
                outp = os.path.join(renders, version, cond, clip)
                key = f"{version}/{cond}/{clip}"
                if not os.path.exists(outp):
                    continue
                if key in results:
                    if "note_err_long_c" not in results[key]:  # backfill the diagnostics added later
                        y, _ = load(outp)
                        y = shift(y, results[key]["lag"], len(x))
                        results[key]["gate_viol_unv"] = gate_viol(x, y, vx, sr, False)
                        f0y, vy = pyin(outp, y, sr)
                        results[key]["note_err_long_c"] = note_err(f0y, vy, notes_long)
                    continue
                results[key] = measure(inp, outp, sr, x, f0x, vx, notes_short, notes_long, parts_x,
                                       env_x, fry, vibrato)
                print(key, results[key], flush=True)
                json.dump(results, open(out_json, "w"), indent=1)
    json.dump(results, open(out_json, "w"), indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
