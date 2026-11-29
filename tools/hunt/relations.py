#!/usr/bin/env python3
"""Metamorphic relation checks (test-scale Block 2): properties that must hold
between two runs, so no expected output is needed.

  relations.py --bin PATH --out DIR [--seed N] [--budget MIN] [--only R,R] [--patch FILE]
  relations.py selftest

Patches: the shipped .inf files (templates, node pages, universe, community,
tests), a seeded sample of them, plus tests/corpus. Each patch is first made
canonical (Infinite --canonicalize --keep-ids), which also proves it loads.
Then, per patch, in this order and only while the budget lasts:

  idem     canon(canon(p)) == canon(p)                 save -> load -> save loses nothing
  stable   render(p) twice agree                       else the patch is nondeterministic and
                                                       the render relations below are skipped
  reload   render(p) == render(canon(p))               loading a saved patch renders the same
  bypass   one random bypassable node F with a cable into slot 0 from S:
           render(p, F bypassed) == render(p, F's out-links rewired to S)
  rate     audio patches: 44.1 kHz and 48 kHz agree on RMS (+-1.5 dB) and the
           loudest band (+-1 of 32 log bands)

render = --frame at 0.5 s (md5 of the PNG pixels) for a picture patch, or
--audio-summary for 1 s (peak and RMS to 0.05 dB) for a sound patch. A broken
relation is one HUNT row, kind diff (crash when a run died), keyed by the
relation and the node types involved, so one bug found in 40 patches is one
signature.
"""
import argparse
import hashlib
import json
import os
import random
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
PATCH_DIRS = ["assets/templates", "website/assets/templates", "website/assets/nodes/patches", "website/assets/universe",
              "website/assets/community", "tests/headless", "tests/render", "tests/corpus"]
RELATIONS = ("idem", "stable", "reload", "bypass", "rate")
LINK_TAGS = ("cable", "geo", "aud", "note")


def patches(seed, only_file=""):
    if only_file:
        return [only_file]
    out = []
    for d in PATCH_DIRS:
        for dp, _, fs in os.walk(os.path.join(ROOT, d)):
            out += [os.path.join(dp, f) for f in fs if f.endswith(".inf") and os.path.getsize(os.path.join(dp, f)) < 64 * 1024]
    out.sort()
    random.Random(seed).shuffle(out)
    return out


def is_audio(text):
    return bool(re.search(r"^aud |^note |^node \d+ \S+ Audio Out\s*$", text, re.M))


def node_types(text):
    """{index: 'Category Type'} from canonical text."""
    return {m.group(1): m.group(2).strip() for m in re.finditer(r"^node (\d+) (.+)$", text, re.M)}


def set_bypass(text, idx):
    """Canonical text with node idx's flags bypass bit set."""
    out, cur = [], None
    for ln in text.splitlines():
        m = re.match(r"^node (\d+) ", ln)
        if m:
            cur = m.group(1)
        elif ln.strip() == "end":
            cur = None
        elif cur == idx and ln.strip().startswith("flags "):
            f = ln.split()
            f[2] = "1"
            ln = "  " + " ".join(f)
        out.append(ln)
    return "\n".join(out) + "\n"


def bypass_candidates(text, can_bypass):
    """[(F, S, tag)]: F is bypassable, has a link of kind `tag` into its slot 0 from S, and feeds
    something with that same kind. A synth takes notes in and hands audio on, so bypass has
    nothing of the input's kind to pass through; it is not a candidate."""
    types = node_types(text)
    into0, feeds = {}, set()
    for ln in text.splitlines():
        f = ln.split()
        if len(f) >= 4 and f[0] in LINK_TAGS:
            dst, slot, src = f[1], f[2], f[3]
            if slot == "0":
                into0.setdefault(dst, (src, f[0]))
            feeds.add((src, f[0]))
    out = []
    for n, t in sorted(types.items(), key=lambda kv: int(kv[0])):
        if n in into0 and (n, into0[n][1]) in feeds and can_bypass.get(t.split(" ", 1)[-1], can_bypass.get(t, False)):
            if re.search(rf"^node {n} .*\n(?:  .*\n)*?  flags \d+ 0 ", text + "\n", re.M):
                out.append((n, into0[n][0], into0[n][1]))
    return out


def rewire(text, f_idx, s_idx, tag):
    """Every link of kind `tag` whose source is F now comes from S; F stays, unbypassed and unread."""
    out = []
    for ln in text.splitlines():
        f = ln.split()
        if len(f) >= 4 and f[0] == tag and f[3] == f_idx:
            f[3] = s_idx
            if tag == "aud" and len(f) >= 5:
                f[4] = "0"  # S's first audio output, the one bypass hands on
            ln = " ".join(f)
        out.append(ln)
    return "\n".join(out) + "\n"


class Cli:
    def __init__(self, binary, work, timeout=60):
        self.bin, self.work, self.timeout, self.n = binary, work, timeout, 0
        os.makedirs(work, exist_ok=True)

    def call(self, args):
        try:
            p = subprocess.run([self.bin] + args, capture_output=True, text=True, timeout=self.timeout)
        except subprocess.TimeoutExpired:
            return "timeout", {}
        last = (p.stdout.strip().splitlines() or [""])[-1]
        try:
            return p.returncode, json.loads(last)
        except ValueError:
            return p.returncode, {}

    def file(self, text, name):
        p = os.path.join(self.work, name)
        open(p, "w").write(text)
        return p

    def canon(self, path):
        self.n += 1
        out = os.path.join(self.work, f"c{self.n % 4}.inf")
        rc, j = self.call(["--canonicalize", path, out, "--keep-ids"])
        if rc != 0 or not os.path.exists(out):
            return rc, None
        return 0, strip_banner(open(out).read())

    def render(self, text, audio, rate=None):
        """-> (status, value). status ok | refused | crash. value: a comparable fingerprint."""
        self.n += 1
        pf = self.file(text, f"r{self.n % 4}.inf")
        if audio:
            of = os.path.join(self.work, f"a{self.n % 4}.json")
            args = ["--audio-summary", pf, of, "--duration", "1"] + (["--sample-rate", str(rate)] if rate else [])
            rc, j = self.call(args)
            if rc in (3, 4) or (rc == 5):
                return "refused", rc
            if rc != 0:
                return "crash", rc
            s = json.load(open(of))
            return "ok", s
        d = os.path.join(self.work, f"f{self.n % 4}")
        rc, j = self.call(["--frame", pf, "0.5", d + "/"])
        if rc in (3, 4, 5):
            return "refused", rc
        if rc != 0:
            return "crash", rc
        png = os.path.join(d, "frame_00015.png")
        if not os.path.exists(png):
            return "refused", "no frame"
        from PIL import Image
        return "ok", hashlib.md5(Image.open(png).convert("RGBA").tobytes()).hexdigest()


def strip_banner(text):
    return "\n".join(ln for ln in text.splitlines() if not ln.startswith("# Made with Infinite")) + "\n"


def audio_key(s):
    """Fingerprint two runs of one patch must share exactly."""
    rms = s.get("rms_dbfs") or []
    return (round(s.get("sample_peak") or 0.0, 4), tuple(None if x is None else round(x, 2) for x in rms))


def same_render(a, b, audio):
    return audio_key(a) == audio_key(b) if audio else a == b


def rate_agrees(a, b):
    """44.1 vs 48 kHz: same loudness and spectrum shape, within what resampling the world allows."""
    if (a.get("sample_peak") or 0) == 0 and (b.get("sample_peak") or 0) == 0:
        return True, ""
    ra = [x for x in (a.get("rms_dbfs") or []) if x is not None]
    rb = [x for x in (b.get("rms_dbfs") or []) if x is not None]
    if not ra or not rb:
        return (bool(ra) == bool(rb)), "one rate silent"
    d = abs(max(ra) - max(rb))
    if d > 1.5:
        return False, f"rms differs {d:.1f} dB"
    la, lb = a.get("loudest_band_hz"), b.get("loudest_band_hz")
    if la and lb:
        import math
        bands = abs(math.log(la / lb)) / (math.log(1000.0) / 32)  # 32 log bands over 20 Hz..20 kHz
        if bands > 1.5 and not (near_top(a, lb) or near_top(b, la)):
            return False, f"loudest band {la} vs {lb} Hz"
    return True, ""


def near_top(summary, hz, db=1.5):
    """True when band `hz` is within `db` of the loudest band of `summary`'s mean spectrum: two
    bands that nearly tie swap places on any resampling, which is no disagreement."""
    sp = summary.get("spectrum") or {}
    hzs, lv = sp.get("band_hz") or [], sp.get("mean_db") or []
    if not hzs or len(hzs) != len(lv):
        return False
    i = min(range(len(hzs)), key=lambda k: abs(hzs[k] - hz))
    return max(lv) - lv[i] <= db


def check_patch(cli, path, can_bypass, rnd, want, finding):
    """Runs every wanted relation on one patch; calls finding(rel, kind, where, repro_text)."""
    rc, c1 = cli.canon(path)
    if c1 is None:
        return 0  # does not load: --validate lanes own that, not a relation
    done = 0
    types = node_types(c1)
    if "idem" in want:
        p1 = cli.file(c1, "idem.inf")
        rc, c2 = cli.canon(p1)
        done += 1
        if c2 is None:
            finding("idem", "crash", f"canonical form does not load ({rc})", c1)
            return done
        if c2 != c1:
            diff = [a for a, b in zip(c1.splitlines(), c2.splitlines()) if a != b][:1] or ["(length)"]
            tag = diff[0].split()[0] if diff[0].split() else "?"
            finding("idem", "diff", f"line '{tag}' changes on resave", c1)
    audio = is_audio(c1)
    if not ({"stable", "reload", "bypass", "rate"} & want):
        return done
    st, r0 = cli.render(open(path).read(), audio)
    if st == "crash":
        finding("render", "crash", f"exit {r0}", c1)
        return done + 1
    if st != "ok":
        return done
    st, r1 = cli.render(open(path).read(), audio)
    done += 2
    if st != "ok" or not same_render(r0, r1, audio):
        return done  # nondeterministic (time, noise seeds, threads): no render relation can hold
    if "reload" in want:
        st, rc1 = cli.render(c1, audio)
        done += 1
        if st == "crash":
            finding("reload", "crash", f"canonical render exit {rc1}", c1)
        elif st == "ok" and not same_render(r0, rc1, audio):
            finding("reload", "diff", "saved patch renders differently: " + ",".join(sorted(set(types.values())))[:120], c1)
    if "bypass" in want:
        cands = bypass_candidates(c1, can_bypass)
        if cands:
            f_idx, s_idx, tag = rnd.choice(cands)
            a_text, b_text = set_bypass(c1, f_idx), rewire(c1, f_idx, s_idx, tag)
            sa, ra = cli.render(a_text, audio)
            sb, rb = cli.render(b_text, audio)
            done += 2
            if sa == "crash":
                finding("bypass", "crash", f"bypassed {types[f_idx]} exit {ra}", a_text)
            elif sa == "ok" and sb == "ok" and not same_render(ra, rb, audio):
                finding("bypass", "diff", f"bypassed {types[f_idx]} is not its input ({tag})", a_text)
    if "rate" in want and audio:
        sa, ra = cli.render(c1, True, 44100)
        sb, rb = cli.render(c1, True, 48000)
        done += 2
        if sa == "ok" and sb == "ok":
            ok, why = rate_agrees(ra, rb)
            if not ok:
                finding("rate", "diff", why.split(" ")[0] + " " + ",".join(sorted(set(types.values())))[:100], c1)
        elif "crash" in (sa, sb):
            finding("rate", "crash", "44.1 or 48 kHz run died", c1)
    return done


def load_can_bypass(binary, work):
    p = os.path.join(work, "describe.json")
    if not os.path.exists(p):
        subprocess.run([binary, "--describe", "--json", p], capture_output=True, timeout=120)
    try:
        types = json.load(open(p))["types"]
    except Exception:
        return {}
    out = {}
    for t in types:
        out[t["type"]] = bool(t.get("can_bypass"))
        if t.get("category"):
            out[f"{t['category']} {t['type']}"] = bool(t.get("can_bypass"))
    return out


def main(argv):
    if len(argv) > 1 and argv[1] == "selftest":
        return selftest()
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--budget", type=float, default=10, help="minutes")
    ap.add_argument("--only", default="", help="relations, comma separated: " + ",".join(RELATIONS))
    ap.add_argument("--patch", default="", help="one patch instead of the sampled set")
    a = ap.parse_args(argv[1:])
    want = set(a.only.split(",")) if a.only else set(RELATIONS)
    os.makedirs(os.path.join(a.out, "fail"), exist_ok=True)
    cli = Cli(a.bin, os.path.join(a.out, "work"))
    can_bypass = load_can_bypass(a.bin, a.out)
    rnd = random.Random(a.seed)
    deadline = time.time() + a.budget * 60
    tsv = open(os.path.join(a.out, "relations.tsv"), "a")
    n_patches = n_checks = 0
    for path in patches(a.seed, a.patch):
        if time.time() > deadline:
            break

        def finding(rel, kind, where, text, path=path):
            name = hashlib.sha1((rel + where + text).encode()).hexdigest()[:10]
            repro = os.path.join(a.out, "fail", f"{rel}-{name}.inf")
            open(repro, "w").write(text)
            row = "\t".join([rel, kind, where, os.path.relpath(path, ROOT), repro])
            tsv.write(row + "\n")
            tsv.flush()
            print("RELATION FAIL " + row, flush=True)
        n_checks += check_patch(cli, path, can_bypass, rnd, want, finding)
        n_patches += 1
    print(f"RELATIONS {n_patches} patches, {n_checks} runs", flush=True)
    return 0


def selftest():
    canon = ("infinite-patch 1\nnode 1 Source Noise\n  id n\n  pos 0 0\n  flags 0 0 0 0\nend\n"
             "node 2 Filter Blur\n  pos 0 0\n  flags 0 0 0 0\n  f radius 3\nend\n"
             "node 3 Utility Output\n  pos 0 0\n  flags 0 0 0 0\nend\n"
             "cable 2 0 1\ncable 3 0 2\n")
    assert node_types(canon) == {"1": "Source Noise", "2": "Filter Blur", "3": "Utility Output"}
    c = bypass_candidates(canon, {"Blur": True, "Output": True, "Noise": True})
    assert c == [("2", "1", "cable")], c  # Output feeds nothing, Noise has no input
    assert "  flags 0 1 0 0" in set_bypass(canon, "2").split("node 3")[0]
    assert set_bypass(canon, "2").split("node 3")[1].count("flags 0 0 0 0") == 1
    r = rewire(canon, "2", "1", "cable")
    assert "cable 3 0 1" in r and "cable 2 0 1" in r, r
    # an already bypassed node is no candidate
    assert bypass_candidates(set_bypass(canon, "2"), {"Blur": True}) == []
    # a synth: notes in, audio out - nothing of the input's kind to hand on
    synth = ("infinite-patch 1\nnode 1 Notes Random Note Generator\n  flags 0 0 0 0\nend\n"
             "node 2 Synths Analog\n  flags 0 0 0 0\nend\nnode 3 Utility Audio Out\n  flags 0 0 0 0\nend\n"
             "note 2 0 1 0\naud 3 0 2 0\n")
    assert bypass_candidates(synth, {"Analog": True}) == [], bypass_candidates(synth, {"Analog": True})
    assert rewire("aud 3 0 2 1\n", "2", "1", "aud").strip() == "aud 3 0 1 0"
    ok, _ = rate_agrees({"sample_peak": 0.5, "rms_dbfs": [-10.0, -10.2], "loudest_band_hz": 1000},
                        {"sample_peak": 0.5, "rms_dbfs": [-10.4, -10.5], "loudest_band_hz": 1085})
    assert ok
    ok, why = rate_agrees({"sample_peak": 0.5, "rms_dbfs": [-10.0], "loudest_band_hz": 1000},
                          {"sample_peak": 0.5, "rms_dbfs": [-16.0], "loudest_band_hz": 1000})
    assert not ok and "rms" in why
    # loudest bands that nearly tie (shifted-blend: 193 vs 369 Hz, 0.3 dB apart) agree
    spec = lambda top: {"band_hz": [193.0, 369.0, 1000.0], "mean_db": top}
    ok, _ = rate_agrees({"sample_peak": 0.2, "rms_dbfs": [-28.5], "loudest_band_hz": 193, "spectrum": spec([-37.1, -37.7, -50])},
                        {"sample_peak": 0.2, "rms_dbfs": [-28.5], "loudest_band_hz": 369, "spectrum": spec([-37.4, -37.3, -50])})
    assert ok
    ok, why = rate_agrees({"sample_peak": 0.5, "rms_dbfs": [-10.0], "loudest_band_hz": 1000},
                          {"sample_peak": 0.5, "rms_dbfs": [-10.0], "loudest_band_hz": 3000})
    assert not ok and "band" in why
    assert is_audio("node 3 AudioUtility Audio Out\n") and not is_audio(canon)
    assert strip_banner("# Made with Infinite, by x\nnode 1 A\n") == "node 1 A\n"
    print("relations selftest OK")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
