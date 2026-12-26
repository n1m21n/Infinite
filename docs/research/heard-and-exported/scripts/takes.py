#!/usr/bin/env python3
"""Records a piece as it plays live and exports it, and says how far the two are apart.

    INFINITE_BIN=... xvfb-run -a python3 takes.py <patch> [seconds]

Live: the app plays in real time into miniaudio's null device, which asks for blocks at the pace of a sound card and
throws them away; what it was given is recorded at the Audio Output (take.start). Export: infinite --audio-summary --wav.
"""
import json, os, pathlib, subprocess, sys, tempfile, time, wave

import numpy as np

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / "docs/research/proof-of-done/scripts"))
from session import Refused, Session  # noqa: E402

RATE = 48000


def read(path):
    with wave.open(str(path)) as w:
        n, width, ch = w.getnframes(), w.getsampwidth(), w.getnchannels()
        raw = np.frombuffer(w.readframes(n), np.uint8).reshape(-1, width)
    pad = np.zeros((len(raw), 4), np.uint8); pad[:, 4 - width:] = raw
    return (pad.copy().view("<i4").astype(float) / 2**31).reshape(-1, ch)


def live(text, seconds, out, warm=1.0):
    """One take in a fresh process. Also says how many frames a second the window managed meanwhile."""
    app = Session({"INFINITE_AUDIO_BACKEND": "null"})
    try:
        app.call("load_patch_text", text=text)
        nodes = app.call("tree.get", path="/nodes", depth=3)["value"]
        to = [k for k, n in nodes.items() if n["type"] in ("Audio Out", "Audio Output")]
        if not to: raise Refused("no Audio Output")
        time.sleep(warm)
        app.call("take.start", node=to[0], path=str(out), seconds=seconds)
        frames, began = 0, time.time()
        while True:
            s = app.call("take.state"); frames += 1     # one answer a frame
            if s["done"]: return {**s, "frames_a_second": round(frames / (time.time() - began), 1), "node": to[0]}
            if time.time() - began > 4 * seconds + 20: raise Refused("the take did not end")
    finally: app.proc.kill()


def export(path, seconds, out):
    r = subprocess.run([os.environ["INFINITE_BIN"], "--audio-summary", str(path), str(out) + ".json", "--duration", str(seconds), "--wav", str(out)], capture_output=True, text=True, timeout=300)
    if not pathlib.Path(out).exists(): raise Refused("no export: " + r.stdout[-200:] + r.stderr[-200:])


def shift(a, b, most=RATE // 2):
    """Samples by which b is late against a."""
    n = min(len(a), len(b)); x, y = a[:n].sum(1), b[:n].sum(1)
    c = np.fft.irfft(np.fft.rfft(y, 2 * n) * np.conj(np.fft.rfft(x, 2 * n)))
    lags = np.r_[np.arange(0, most), np.arange(-most, 0)]
    return int(lags[np.argmax(c[lags])])


def apart(a, b):
    """Two recordings of one piece: offset, what is left when one is taken from the other, and level by band and moment."""
    d = shift(a, b)
    a, b = (a[:len(a) - d], b[d:]) if d >= 0 else (a[-d:], b[:len(b) + d])
    n = min(len(a), len(b)); a, b = a[:n], b[:n]
    left = np.sum((a - b) ** 2); whole = max(np.sum(a ** 2), 1e-20)
    size, step = 2048, 1024
    win = np.hanning(size)
    edges = np.geomspace(60, 16000, 17); f = np.fft.rfftfreq(size, 1 / RATE)
    def bands(x):
        x = x.mean(1); k = [np.abs(np.fft.rfft(x[i:i + size] * win)) ** 2 for i in range(0, n - size, step)]
        k = np.array(k); return np.array([k[:, (f >= lo) & (f < hi)].sum(1) for lo, hi in zip(edges, edges[1:])]).T
    A, B = bands(a), bands(b)
    floor = max(A.max(), B.max()) * 1e-5          # 50 dB under the loudest: quieter is not counted
    heard = np.maximum(A, B) > floor
    db = np.abs(10 * np.log10(np.maximum(A, floor) / np.maximum(B, floor)))[heard]
    return {"late_ms": round(1000 * d / RATE, 3), "left_db": round(10 * np.log10(max(left / whole, 1e-15)), 1), "seconds": round(n / RATE, 2),
            "band_db_median": round(float(np.median(db)), 3) if db.size else None, "band_db_95": round(float(np.percentile(db, 95)), 3) if db.size else None}


if __name__ == "__main__":
    patch, seconds = pathlib.Path(sys.argv[1]), float(sys.argv[2]) if len(sys.argv) > 2 else 6.0
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t); text = patch.read_text(errors="replace")
        for k in (1, 2): print("live", k, live(text, seconds, t / f"live{k}.wav"))
        for k in (1, 2): export(patch, seconds, t / f"export{k}.wav")
        w = {k: read(t / f"{k}.wav") for k in ("live1", "live2", "export1", "export2")}
        for a, b in (("live1", "live2"), ("export1", "export2"), ("export1", "live1"), ("export1", "live2")): print(a, b, apart(w[a], w[b]))
