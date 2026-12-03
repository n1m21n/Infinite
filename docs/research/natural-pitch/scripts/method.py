#!/usr/bin/env python3
"""Reference methods for natural vocal pitch correction (study C5).

    method.py batch DATA_DIR RENDER_DIR          render every method condition for every clip
    method.py one IN.wav OUT.wav [--mode studio|live] [--shift SEMITONES] [--tuning a440|take]

Three parts, all our own (no pYIN; the metrics' ground truth stays independent):

  1. F0 + gate. YIN (de Cheveigne & Kawahara 2002) with an aperiodicity threshold. A frame is only
     corrected if it is periodic, loud enough, above 75 Hz and steady against its neighbours, so
     breath, sibilants, silence and vocal fry pass through untouched.
  2. Dynamic Pitch Warping. Notes are found first (a new note starts when the pitch, averaged over
     one vibrato period, leaves the current note by 70 cents for 40 ms), then each whole note gets
     one constant correction (target - note centre); the movement inside the note (vibrato, scoops,
     drift) rides on top unchanged. A note sung between two semitones keeps one target.
       studio: non-causal. Note centre = median of the whole note.
       live:   causal. Note centre = running mean of the note so far, target held unless that
               mean drifts 65 cents from it, correction slewed (30 ms).
  3. TD-PSOLA shifter (Moulines & Charpentier 1990). Two-period Hann grains taken at the input's
     own period are laid down at the corrected period. One ratio moves every partial, so the voice
     stays harmonic; grains keep their own spectral envelope, so formants stay put.
     Unvoiced audio is the input itself, cross-faded over 10 ms at voicing edges.
"""
import os
import sys

import numpy as np
import soundfile as sf
from scipy.ndimage import median_filter

HOP = 256
FRAME = 2048          # YIN integration window W = 1024 -> lowest F0 43 Hz
FMIN, FMAX = 75.0, 1100.0
YIN_THRESH = 0.15
VOICED_APER = 0.25    # aperiodicity (cmndf minimum) above this is not corrected
MIN_DB = -50.0
STEADY_C = 60.0       # a frame more than this many cents off its +-2 neighbours' median is unsteady
MIN_RUN_S = 0.04
HYST_C = 65.0         # live and studio: change target note only when the centre is this far off it
EDGE_S = 0.010


# ---------- 1. F0 and gate ----------

def frames_of(x, causal):
    pad = (FRAME, 0) if causal else (FRAME // 2, FRAME // 2)
    xp = np.pad(x, pad)
    n = 1 + len(x) // HOP
    idx = np.arange(FRAME)[None, :] + HOP * np.arange(n)[:, None]
    idx = np.minimum(idx, len(xp) - 1)
    return xp[idx]


def yin(x, sr, causal=False):
    """Returns f0 (Hz, 0 where not found), aperiodicity (cmndf minimum, 0..1) and level (dBFS)
    per hop. causal: the frame ends at the hop (live); else it is centred (studio)."""
    F = frames_of(x, causal).astype(np.float64)
    W = FRAME // 2
    a = np.zeros_like(F)
    a[:, :W] = F[:, :W]
    nfft = 2 * FRAME
    r = np.fft.irfft(np.conj(np.fft.rfft(a, nfft)) * np.fft.rfft(F, nfft), nfft)[:, :W + 1]
    e = np.concatenate([np.zeros((len(F), 1)), np.cumsum(F ** 2, axis=1)], axis=1)
    taus = np.arange(W + 1)
    e_tau = e[:, taus + W] - e[:, taus]
    d = e[:, [W]] + e_tau - 2 * r
    d[:, 0] = 0
    cum = np.cumsum(d[:, 1:], axis=1)
    cm = np.ones_like(d)
    cm[:, 1:] = d[:, 1:] * taus[1:] / np.maximum(cum, 1e-12)
    tmin, tmax = int(sr / FMAX), min(W - 1, int(sr / FMIN) + 1)
    f0 = np.zeros(len(F))
    aper = np.ones(len(F))
    for i in range(len(F)):
        c = cm[i, tmin:tmax]
        below = np.nonzero(c < YIN_THRESH)[0]
        if len(below):
            t = below[0]
            while t + 1 < len(c) and c[t + 1] < c[t]:
                t += 1
        else:
            t = int(np.argmin(c))
        tau = t + tmin
        aper[i] = c[t]
        if 1 <= tau < W:  # parabolic interpolation on d
            y0, y1, y2 = d[i, tau - 1], d[i, tau], d[i, tau + 1]
            den = y0 - 2 * y1 + y2
            tau = tau + (0.5 * (y0 - y2) / den if abs(den) > 1e-12 else 0.0)
        f0[i] = sr / tau
    level = 10 * np.log10(np.mean(F[:, -HOP:] ** 2 if causal else F[:, W - HOP // 2:W + HOP // 2] ** 2,
                                  axis=1) + 1e-12)
    return f0, aper, level


def gate(f0, aper, level, sr, causal=False):
    """True where a frame may be corrected: periodic, loud, in range (no fry), steady."""
    ok = (aper < VOICED_APER) & (level > MIN_DB) & (f0 >= FMIN) & (f0 <= FMAX)
    c = 1200 * np.log2(np.maximum(f0, 1.0) / 440.0)
    if causal:  # only the past two frames are known
        prev = np.vstack([np.roll(c, 1), np.roll(c, 2)])
        med = np.median(prev, axis=0)
    else:
        med = median_filter(c, size=5, mode="nearest")
    ok &= np.abs(c - med) < STEADY_C
    # drop voiced runs shorter than MIN_RUN_S (clicks, breath with a moment of periodicity)
    n = max(1, int(MIN_RUN_S * sr / HOP))
    out = ok.copy()
    i = 0
    while i < len(ok):
        if not ok[i]:
            i += 1
            continue
        j = i
        while j < len(ok) and ok[j]:
            j += 1
        if j - i < n:
            out[i:j] = False
        i = j
    return out


def runs(mask):
    r, i = [], 0
    while i < len(mask):
        if not mask[i]:
            i += 1
            continue
        j = i
        while j < len(mask) and mask[j]:
            j += 1
        r.append((i, j))
        i = j
    return r


# ---------- 2. Dynamic Pitch Warping ----------

def take_tuning(c, ok):
    """The take's own reference: circular mean of (cents mod 100) over corrected frames."""
    ang = np.exp(2j * np.pi * c[ok] / 100.0)
    return float(np.angle(ang.mean()) / (2 * np.pi) * 100.0) if ok.any() else 0.0


NOTE_WIN_S = 0.2     # centre = mean over about one vibrato period, so vibrato does not split a note
JUMP_C = 70.0        # a new note starts when the centre leaves the current note by this much...
JUMP_HOLD_S = 0.04   # ...for this long
MIN_NOTE_S = 0.08    # shorter pieces are transitions: their correction is interpolated


def centre_curve(seg, sr, causal):
    """Pitch centre for finding notes: mean over about one vibrato period (NOTE_WIN_S). A shorter
    window finds short passing notes but splits vibrato; a vibrato-adaptive window was tried on
    8 clips and was not better (README section 9)."""
    w = max(1, int(NOTE_WIN_S * sr / HOP))
    cs = np.cumsum(np.r_[0.0, seg])
    i = np.arange(len(seg))
    if causal:
        lo, hi = np.maximum(0, i - w + 1), i + 1
    else:
        lo, hi = np.maximum(0, i - w // 2), np.minimum(len(seg), i + w // 2 + 1)
    return (cs[hi] - cs[lo]) / (hi - lo)


def note_bounds(seg, sr, causal):
    """Note starts inside one voiced run. Studio puts each start at the steepest point of the pitch
    change; live only knows it JUMP_HOLD_S after the change and starts the note there."""
    cen = centre_curve(seg, sr, causal)
    hold = max(1, int(JUMP_HOLD_S * sr / HOP))
    starts, s0, out_run = [0], 0, 0
    for i in range(len(seg)):
        ref = np.median(seg[s0:i]) if i - s0 >= 3 else cen[s0]
        out_run = out_run + 1 if abs(cen[i] - ref) > JUMP_C else 0
        if out_run >= hold:
            k = i if causal else s0 + 1 + int(np.argmax(np.abs(np.diff(cen[s0:i + 1]))))
            k = max(k, s0 + 1)
            starts.append(k)
            s0, out_run = k, 0
    return starts + [len(seg)]


def dpw_studio(c, ok, sr, ref):
    corr = np.zeros_like(c)
    for a, b in runs(ok):
        seg = c[a:b]
        bounds = note_bounds(seg, sr, causal=False)
        vals, mids, keep = [], [], []
        for s, e in zip(bounds[:-1], bounds[1:]):
            m = np.median(seg[s:e])
            vals.append(100 * np.round((m - ref) / 100.0) + ref - m)  # one target per whole note
            mids.append((s + e) / 2)
            keep.append((e - s) * HOP / sr >= MIN_NOTE_S)
        vals, mids, keep = np.array(vals), np.array(mids), np.array(keep)
        if not keep.any():
            keep[:] = True
        for s, e, v, k in zip(bounds[:-1], bounds[1:], vals, keep):
            corr[a + s:a + e] = v if k else np.interp((s + e) / 2, mids[keep], vals[keep])
    # smooth note-to-note changes over ~40 ms (two box passes)
    n = max(1, int(0.02 * sr / HOP))
    k = np.ones(n) / n
    for _ in range(2):
        corr = np.convolve(np.pad(corr, (n, n), mode="edge"), k, mode="same")[n:-n]
    return corr


def dpw_live(c, ok, sr, ref):
    """Causal: the note's centre is the running mean of the note so far; its target is chosen once
    and only changed if that mean drifts more than HYST_C from it. The correction is slewed (30 ms)."""
    a2 = (HOP / sr) / (0.03 + HOP / sr)
    corr = np.zeros_like(c)
    out = 0.0
    hold = max(1, int(JUMP_HOLD_S * sr / HOP))
    w = max(1, int(NOTE_WIN_S * sr / HOP))
    note_sum = note_n = 0
    target = None
    hist = []
    out_run = 0
    for i in range(len(c)):
        if not ok[i]:
            note_sum = note_n = 0
            target, hist, out_run = None, [], 0
            corr[i] = out
            continue
        hist.append(c[i])
        cen = float(np.mean(hist[-w:]))
        if note_n:
            out_run = out_run + 1 if abs(cen - note_sum / note_n) > JUMP_C else 0
            if out_run >= hold:  # new note: restart from the recent frames
                recent = hist[-hold:]
                note_sum, note_n, target, out_run = float(np.sum(recent)), len(recent), None, 0
        note_sum += c[i]
        note_n += 1
        mean = note_sum / note_n
        if target is None or abs(mean - target) > HYST_C:
            target = 100 * np.round((mean - ref) / 100.0) + ref
        out += a2 * ((target - mean) - out)
        corr[i] = out
    return corr


# ---------- 3. TD-PSOLA ----------

def psola(x, sr, f0, ok, corr_c):
    n = len(x)
    t_hop = np.arange(len(f0)) * HOP
    acc = np.zeros(n + 4096)
    wsum = np.zeros(n + 4096)
    weight = np.zeros(n)
    edge = int(EDGE_S * sr)
    for a, b in runs(ok):
        s, e = a * HOP, min(n, b * HOP)
        if e - s < 4 * edge:
            continue
        per = sr / np.interp(np.arange(s, e), t_hop[a:b], f0[a:b])
        ratio = 2.0 ** (np.interp(np.arange(s, e), t_hop, corr_c) / 1200.0)
        marks = [s]
        while True:
            nxt = int(round(marks[-1] + per[marks[-1] - s]))
            if nxt >= e:
                break
            marks.append(nxt)
        marks = np.array(marks)
        ts = float(s)
        while ts < e:
            i = int(ts) - s
            ta = marks[np.argmin(np.abs(marks - ts))]
            P = int(round(per[min(ta - s, len(per) - 1)]))
            lo, hi = ta - P, ta + P + 1
            if lo >= 0 and hi <= n:
                win = np.hanning(2 * P + 3)[1:-1]
                o = int(round(ts)) - P
                if o >= 0:
                    acc[o:o + 2 * P + 1] += x[lo:hi] * win
                    wsum[o:o + 2 * P + 1] += win
            ts += per[min(i, len(per) - 1)] / ratio[min(i, len(ratio) - 1)]
        w = np.ones(e - s)
        ramp = np.linspace(0, 1, edge)
        w[:edge], w[-edge:] = ramp, ramp[::-1]
        weight[s:e] = w
    y_ps = acc[:n] / np.maximum(wsum[:n], 1e-3)
    weight *= np.clip(wsum[:n] / 0.5, 0, 1)
    return (weight * y_ps + (1 - weight) * x).astype(np.float32)


# ---------- driver ----------

def process(x, sr, mode="studio", shift=None, tuning="a440"):
    causal = mode == "live"
    f0, aper, level = yin(x, sr, causal=causal)
    ok = gate(f0, aper, level, sr, causal=causal)
    if not causal:  # studio: remove single-frame octave slips
        f0 = np.where(ok, 2 ** median_filter(np.log2(np.maximum(f0, 1)), size=5, mode="nearest"), f0)
    c = 1200 * np.log2(np.maximum(f0, 1.0) / 440.0)
    if shift is not None:
        corr = np.full_like(c, 100.0 * shift)
    else:
        ref = take_tuning(c, ok) if tuning == "take" else 0.0
        corr = (dpw_live if causal else dpw_studio)(c, ok, sr, ref)
    return psola(x, sr, f0, ok, corr), {"voiced_share": float(ok.mean())}


CONDITIONS = [  # (name, version, kwargs)
    ("dpw_studio", "natural", {"mode": "studio"}),
    ("dpw_live", "natural", {"mode": "live"}),
    ("dpw_studio_take", "natural", {"mode": "studio", "tuning": "take"}),
    ("dpw_studio", "synthetic", {"mode": "studio"}),
    ("dpw_live", "synthetic", {"mode": "live"}),
    ("psola_up4", "natural", {"mode": "studio", "shift": 4}),
    ("psola_dn4", "natural", {"mode": "studio", "shift": -4}),
]


def main():
    a = sys.argv[1:]
    if a[:1] == ["batch"] and len(a) == 3:
        data, out = a[1], a[2]
        clips = sorted(f for f in os.listdir(os.path.join(data, "natural")) if f.endswith(".wav"))
        for clip in clips:
            for name, version, kw in CONDITIONS:
                dst = os.path.join(out, version, name, clip)
                if os.path.exists(dst):
                    continue
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                x, sr = sf.read(os.path.join(data, version, clip), dtype="float32")
                y, info = process(x, sr, **kw)
                sf.write(dst, y, sr)
                print("ok", version, name, clip, info, flush=True)
        return 0
    if a[:1] == ["one"] and len(a) >= 3:
        mode = a[a.index("--mode") + 1] if "--mode" in a else "studio"
        shift = float(a[a.index("--shift") + 1]) if "--shift" in a else None
        tuning = a[a.index("--tuning") + 1] if "--tuning" in a else "a440"
        x, sr = sf.read(a[1], dtype="float32")
        if x.ndim > 1:
            x = x.mean(axis=1)
        y, info = process(x, sr, mode, shift, tuning)
        sf.write(a[2], y, sr)
        print(info)
        return 0
    print(__doc__)
    return 1


if __name__ == "__main__":
    sys.exit(main())
