#!/usr/bin/env python3
"""Static temporal-aliasing predictor for Field Pixel kernels (Flicker-Free Pixels H1).

Purely static interval + temporal-derivative + jump-rate abstract interpretation
of Field Pixel source code (plus default param values and frame rate `fps`).
Zero GPU rendering.

Physical 360-degree box-shutter RMS model over sub-frame interval dt = 1 / (F * fps):
  Each variable carries:
    - lo, hi:    conservative value interval [lo, hi] (None = unbounded)
    - rate:      continuous temporal derivative |dx/dt| (units / s)
    - jump_rate: discontinuous crossing rate (jumps / s)
    - jump_amp:  typical jump height (in display [0, 1] units)

  Smooth (C^0/C^1+) error over dt:
    rms_smooth(dt) = c_smooth * min(amp_cap, rate * dt)
  Jump (C^-1: fract, floor, step, mod) error over dt:
    rms_jump(dt)   = c_jump * jump_amp * sqrt(min(1.0, jump_rate * dt))
  Total predicted RMS:
    rms(dt) = sqrt(rms_smooth(dt)^2 + rms_jump(dt)^2)

  Calibration fits (c_smooth, c_jump, amp_cap, db_margin) on calibration corpora
  (P + G) ONLY, then locks the parameters in git before blind set B is generated.
"""
import ast
import json
import math
import re
import sys

FACTORS = (1, 2, 4, 8, 16)
TARGET_DB = -40.0

DEFAULT_MODEL = {
    "c_smooth": 0.289,   # exact 1/sqrt(12) for a linear ramp over a 360-deg box shutter
    "c_jump": 0.50,      # jump RMS scale for unit step crossing fraction sqrt(f_j * dt)
    "amp_cap": 0.35,     # max RMS saturation for a [0, 1] signal
    "db_margin": 0.0,
}

PARAM_RE = re.compile(
    r"^\s*param\s+(?:float|int|bool|vec2|vec3|vec4)\s+([A-Za-z_]\w*)\s*=\s*([^;\[]+)"
)
ASSIGN_RE = re.compile(
    r"^\s*(?:(?:float|int|vec2|vec3|vec4)\s+)?([A-Za-z_]\w*(?:\.[xyzwrgba]+)?)\s*([+\-*/]?=)\s*(.+?)\s*;?\s*$"
)


class SymVal:
    __slots__ = ("lo", "hi", "rate", "jump_rate", "jump_amp", "const")

    def __init__(self, rate=0.0, jump_rate=0.0, jump_amp=0.0, lo=None, hi=None, const=None):
        self.rate = float(rate)
        self.jump_rate = float(jump_rate)
        self.jump_amp = float(jump_amp)
        if const is not None:
            self.const = float(const)
            self.lo = float(const)
            self.hi = float(const)
        else:
            self.const = None
            self.lo = lo
            self.hi = hi

    def mag(self):
        if self.const is not None:
            return abs(self.const)
        if self.lo is not None and self.hi is not None:
            return max(abs(self.lo), abs(self.hi))
        return 1.0

    def in_unit(self):
        return self.lo is not None and self.hi is not None and self.lo >= -1e-6 and self.hi <= 1.0 + 1e-6


def _add_iv(a, b):
    if a.lo is None or a.hi is None or b.lo is None or b.hi is None:
        return None, None
    return a.lo + b.lo, a.hi + b.hi


def _sub_iv(a, b):
    if a.lo is None or a.hi is None or b.lo is None or b.hi is None:
        return None, None
    return a.lo - b.hi, a.hi - b.lo


def _mul_iv(a, b):
    if a.lo is None or a.hi is None or b.lo is None or b.hi is None:
        return None, None
    ps = (a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi)
    return min(ps), max(ps)


def _eval_expr(node, env):
    if isinstance(node, ast.Constant) and isinstance(node.value, (int, float)):
        return SymVal(0.0, 0.0, 0.0, const=float(node.value))

    if isinstance(node, ast.Name):
        name = node.id
        if name == "t":
            return SymVal(rate=1.0, lo=None, hi=None)
        if name in ("dt", "frame", "age"):
            return SymVal(rate=1.0, lo=None, hi=None)
        if name == "PI":
            return SymVal(const=math.pi)
        if name == "TAU":
            return SymVal(const=2.0 * math.pi)
        if name == "uv":
            return SymVal(0.0, 0.0, 0.0, lo=0.0, hi=1.0)
        if name in ("res", "aspect"):
            return SymVal(0.0, 0.0, 0.0, lo=1.0, hi=2.0)
        return env.get(name, SymVal(0.0))

    if isinstance(node, ast.Attribute):
        base = _eval_expr(node.value, env)
        return SymVal(base.rate, base.jump_rate, base.jump_amp, base.lo, base.hi, None)

    if isinstance(node, ast.UnaryOp):
        v = _eval_expr(node.operand, env)
        if isinstance(node.op, ast.USub):
            lo = -v.hi if v.hi is not None else None
            hi = -v.lo if v.lo is not None else None
            c = -v.const if v.const is not None else None
            return SymVal(v.rate, v.jump_rate, v.jump_amp, lo, hi, c)
        return v

    if isinstance(node, ast.BinOp):
        l = _eval_expr(node.left, env)
        r = _eval_expr(node.right, env)
        if isinstance(node.op, (ast.Add, ast.Sub)):
            c = None
            if l.const is not None and r.const is not None:
                c = l.const + r.const if isinstance(node.op, ast.Add) else l.const - r.const
            lo, hi = _add_iv(l, r) if isinstance(node.op, ast.Add) else _sub_iv(l, r)
            jr = max(l.jump_rate, r.jump_rate)
            ja = max(l.jump_amp, r.jump_amp)
            return SymVal(l.rate + r.rate, jr, ja, lo, hi, c)
        if isinstance(node.op, ast.Mult):
            c = l.const * r.const if (l.const is not None and r.const is not None) else None
            lo, hi = _mul_iv(l, r)
            rate = l.rate * r.mag() + r.rate * l.mag()
            jr = max(l.jump_rate, r.jump_rate)
            ja = max(l.jump_amp * r.mag(), r.jump_amp * l.mag())
            return SymVal(rate, jr, ja, lo, hi, c)
        if isinstance(node.op, ast.Div):
            c = (l.const / r.const) if (l.const is not None and r.const not in (None, 0.0)) else None
            denom = max(r.mag(), 0.25)
            lo = (l.lo / denom) if (l.lo is not None and r.const is not None and r.const > 0) else None
            hi = (l.hi / denom) if (l.hi is not None and r.const is not None and r.const > 0) else None
            rate = l.rate / denom + r.rate * l.mag() / (denom * denom)
            jr = max(l.jump_rate, r.jump_rate)
            ja = l.jump_amp / denom
            return SymVal(rate, jr, ja, lo, hi, c)
        if isinstance(node.op, ast.Mod):
            denom = max(r.mag(), 0.25)
            wraps = (l.lo is None or l.hi is None) or (l.hi - l.lo > denom)
            jr = max(l.jump_rate, (l.rate / denom) if wraps else 0.0)
            ja = max(l.jump_amp, denom if (wraps and l.rate > 0) else 0.0)
            return SymVal(l.rate, jr, ja, 0.0, denom, None)
        return SymVal(l.rate + r.rate, max(l.jump_rate, r.jump_rate), max(l.jump_amp, r.jump_amp))

    if isinstance(node, ast.Call):
        fn = node.func.id if isinstance(node.func, ast.Name) else ""
        args = [_eval_expr(a, env) for a in node.args]
        if not args:
            return SymVal(0.0)

        max_rate = max(a.rate for a in args)
        max_jr = max(a.jump_rate for a in args)
        max_ja = max(a.jump_amp for a in args)

        if fn in ("vec2", "vec3", "vec4"):
            # Interval of vector components: use max magnitude for rate scaling.
            los = [a.lo for a in args if a.lo is not None]
            his = [a.hi for a in args if a.hi is not None]
            lo = min(los) if len(los) == len(args) else None
            hi = max(his) if len(his) == len(args) else None
            return SymVal(max_rate, max_jr, max_ja, lo, hi, None)

        if fn in ("hsl", "hsv", "rgb"):
            return SymVal(max_rate, max_jr, max_ja, 0.0, 1.0, None)

        if fn in ("sin", "cos"):
            a = args[0]
            # Periodic wrap healing: if a has jump_amp == k*2*pi (e.g. fract(x)*2*pi), sin/cos is continuous across the wrap.
            if a.jump_rate > 0 and a.jump_amp > 0:
                rem = abs((a.jump_amp / (2.0 * math.pi)) - round(a.jump_amp / (2.0 * math.pi)))
                ja = 0.0 if rem < 0.05 else min(2.0, abs(2.0 * math.sin(0.5 * a.jump_amp)))
                jr = a.jump_rate if ja > 0.05 else 0.0
            else:
                ja, jr = 0.0, 0.0
            return SymVal(a.rate * 0.707, jr, ja, -1.0, 1.0, None)

        if fn == "fract":
            a = args[0]
            # If input is already within [0, 1], fract is a no-op (no wrap discontinuity!).
            if a.in_unit():
                return SymVal(a.rate, a.jump_rate, a.jump_amp, 0.0, 1.0, None)
            # Otherwise fract wraps once per unit of input with jump height 1.0.
            jr = max(a.jump_rate, a.rate)
            ja = max(a.jump_amp, 1.0 if a.rate > 0 else 0.0)
            return SymVal(a.rate, jr, ja, 0.0, 1.0, None)

        if fn in ("floor", "ceil"):
            a = args[0]
            # Staircase: continuous derivative becomes 0; jumps of height 1 occur at rate |a'|.
            jr = max(a.jump_rate, a.rate)
            ja = 1.0 if jr > 0 else 0.0
            lo = math.floor(a.lo) if a.lo is not None else None
            hi = math.floor(a.hi) if a.hi is not None else None
            return SymVal(0.0, jr, ja, lo, hi, None)

        if fn == "step":
            # step(edge, x): output is 0 or 1; jumps of height 1 when x crosses edge.
            edge = args[0]
            x = args[1] if len(args) > 1 else SymVal(0.0)
            cross_rate = edge.rate + x.rate
            jr = max(edge.jump_rate, x.jump_rate, cross_rate)
            ja = 1.0 if jr > 0 else 0.0
            return SymVal(0.0, jr, ja, 0.0, 1.0, None)

        if fn == "mod":
            a = args[0]
            m = max(args[1].mag(), 0.25) if len(args) > 1 else 1.0
            wraps = (a.lo is None or a.hi is None) or (a.hi - a.lo > m + 1e-6)
            jr = max(a.jump_rate, (a.rate / m) if wraps else 0.0)
            ja = max(a.jump_amp, m if (wraps and a.rate > 0) else 0.0)
            return SymVal(a.rate, jr, ja, 0.0, m, None)

        if fn == "smoothstep":
            lo_e = args[0].const if args[0].const is not None else 0.0
            hi_e = args[1].const if (len(args) > 1 and args[1].const is not None) else 1.0
            span = max(abs(hi_e - lo_e), 0.05)
            x = args[2] if len(args) > 2 else args[-1]
            # RMS derivative of smoothstep over [0, 1] is sqrt(1.2 / span) (peak 1.5 / span only at midpoint).
            rate = x.rate * math.sqrt(1.2 / span)
            ja = min(1.0, x.jump_amp / span) if x.jump_rate > 0 else 0.0
            return SymVal(rate, x.jump_rate, ja, 0.0, 1.0, None)

        if fn == "abs":
            a = args[0]
            # abs(sin(fract(x) * pi)) heals the pi-multiple wrap discontinuity because |sin(0)| == |sin(pi)| == 0.
            hi = max(abs(a.lo), abs(a.hi)) if (a.lo is not None and a.hi is not None) else None
            ja = a.jump_amp
            jr = a.jump_rate
            if isinstance(node.args[0], ast.Call) and isinstance(node.args[0].func, ast.Name) and node.args[0].func.id == "sin":
                inner = _eval_expr(node.args[0].args[0], env)
                if inner.jump_rate > 0 and inner.jump_amp > 0:
                    rem = abs((inner.jump_amp / math.pi) - round(inner.jump_amp / math.pi))
                    if rem < 0.05:
                        ja, jr = 0.0, 0.0
            return SymVal(a.rate, jr, ja, 0.0, hi, None)

        if fn == "clamp":
            a = args[0]
            lo_c = args[1].const if len(args) > 1 else 0.0
            hi_c = args[2].const if len(args) > 2 else 1.0
            span = (hi_c - lo_c) if (lo_c is not None and hi_c is not None) else 1.0
            ja = min(span, a.jump_amp) if a.jump_rate > 0 else 0.0
            return SymVal(a.rate, a.jump_rate, ja, lo_c, hi_c, None)

        if fn in ("min", "max"):
            return SymVal(max_rate, max_jr, max_ja, None, None, None)

        if fn == "mix":
            a, b = args[0], (args[1] if len(args) > 1 else args[0])
            w = args[2] if len(args) > 2 else SymVal(const=0.5)
            rate = max(a.rate, b.rate) + w.rate
            return SymVal(rate, max(a.jump_rate, b.jump_rate, w.jump_rate), max(a.jump_amp, b.jump_amp, w.jump_amp), 0.0, 1.0, None)

        if fn == "length":
            a = args[0]
            return SymVal(a.rate, a.jump_rate, a.jump_amp, 0.0, None, None)

        if fn in ("fbm", "noise", "snoise", "perlin", "simplex"):
            return SymVal(max_rate * 2.0, max_jr, max_ja, -1.0, 1.0, None)

        if fn in ("voronoi", "voronoi2", "voronoi3", "cellular"):
            return SymVal(max_rate * 3.0, max_jr, max_ja, 0.0, 1.5, None)

        if fn in ("white", "hash", "rand"):
            return SymVal(0.0, max(max_jr, max_rate * 4.0), 1.0 if max_rate > 0 else 0.0, 0.0, 1.0, None)

        return SymVal(max_rate, max_jr, max_ja)

    return SymVal(0.0)


def _preprocess_expr(expr):
    expr = expr.strip().rstrip(";")
    expr = expr.replace("&&", " and ").replace("||", " or ")
    return expr


def _modulator_symval(m, base_val):
    """Compute exact temporal rate / jump_rate / interval of an upstream modulator."""
    kind = m["kind"]
    hz = float(m["hz"])
    depth = float(m["depth"])
    b = float(m.get("base", base_val if base_val is not None else 0.0))
    if kind == "lfo_sine":
        # m(t) = b + depth * sin(2*pi*hz*t) -> RMS |dm/dt| = depth * 2*pi*hz / sqrt(2)
        rate = depth * 2.0 * math.pi * hz * 0.7071
        return SymVal(rate=rate, jump_rate=0.0, jump_amp=0.0, lo=b - depth, hi=b + depth)
    if kind in ("lfo_saw", "beat_clock"):
        # m(t) = b + depth * fract(hz * t) -> continuous slope depth*hz + jump of height depth at rate hz
        return SymVal(rate=depth * hz, jump_rate=hz, jump_amp=depth, lo=b, hi=b + depth)
    if kind in ("env_pulse", "audio_follower"):
        # m(t) = b + depth * exp(-fract(hz*t) / (hz*tau)) -> sharp attack jump depth at rate hz + decay slope
        tau = max(float(m.get("tau", 0.02)), 0.002)
        # RMS derivative over a period 1/hz of exp(-t/tau) is depth * sqrt(hz / (2*tau))
        rate = depth * math.sqrt(hz / (2.0 * tau))
        return SymVal(rate=rate, jump_rate=hz, jump_amp=depth, lo=b, hi=b + depth)
    return SymVal(rate=depth * hz, lo=b - depth, hi=b + depth)


def analyze_kernel(code, modulators=None):
    """Static pass over Field Pixel code -> dict(rate, jump_rate, jump_amp, order)."""
    env = {}
    mods = modulators or {}
    max_rate = 0.0
    max_jr = 0.0
    max_ja = 0.0

    for raw_line in code.splitlines():
        line = raw_line.split("#", 1)[0].strip()
        if not line:
            continue
        if line.startswith(("input ", "state ", "if ", "for ", "while ", "{", "}")):
            continue

        mp = PARAM_RE.match(line)
        if mp:
            pname, pval_s = mp.group(1), mp.group(2).strip()
            try:
                val = float(pval_s)
            except ValueError:
                val = None
            if pname in mods:
                env[pname] = _modulator_symval(mods[pname], val)
            else:
                env[pname] = SymVal(0.0, 0.0, 0.0, const=val)
            continue

        ma = ASSIGN_RE.match(line)
        if not ma:
            continue
        lhs, op, rhs = ma.group(1), ma.group(2), _preprocess_expr(ma.group(3))
        base_lhs = lhs.split(".", 1)[0]
        try:
            tree = ast.parse(rhs, mode="eval")
            sv = _eval_expr(tree.body, env)
        except SyntaxError:
            has_t = bool(re.search(r"\bt\b", rhs))
            sv = SymVal(1.0 if has_t else 0.0)

        if op != "=" and base_lhs in env:
            prev = env[base_lhs]
            sv = SymVal(
                prev.rate + sv.rate,
                max(prev.jump_rate, sv.jump_rate),
                max(prev.jump_amp, sv.jump_amp),
                None,
                None,
                None,
            )

        env[base_lhs] = sv
        max_rate = max(max_rate, sv.rate)
        max_jr = max(max_jr, sv.jump_rate)
        max_ja = max(max_ja, sv.jump_amp)

    col = env.get("col")
    if col is not None and (col.rate > 0 or col.jump_rate > 0):
        rate, jr, ja = col.rate, col.jump_rate, col.jump_amp
    else:
        rate, jr, ja = max_rate, max_jr, max_ja

    return {
        "rate": round(rate, 6),
        "jump_rate": round(jr, 6),
        "jump_amp": round(ja, 6),
        "order": 0 if jr > 0 else 2,
    }


def predict(code, fps, model=None, modulators=None):
    """Predict F=1 flicker dB and needed shutter factor F_hat in {1, 2, 4, 8, 16}."""
    m = model or DEFAULT_MODEL
    info = analyze_kernel(code, modulators=modulators)
    rate = info["rate"]
    jr = info["jump_rate"]
    ja = info["jump_amp"]

    if rate <= 1e-9 and jr <= 1e-9:
        return {
            "rate": 0.0,
            "jump_rate": 0.0,
            "order": 2,
            "pred_db_F1": -120.0,
            "pred_F": 1,
        }

    c_s = m["c_smooth"]
    c_j = m["c_jump"]
    cap = m["amp_cap"]
    margin = m.get("db_margin", 0.0)

    def db_at(F):
        dt = 1.0 / (F * float(fps))
        rms_s = c_s * min(cap, rate * dt)
        rms_j = c_j * min(1.0, ja) * math.sqrt(min(1.0, jr * dt))
        rms = math.hypot(rms_s, rms_j)
        return min(-2.0, 20.0 * math.log10(max(rms, 1e-6)) + margin)

    pred_db_F1 = round(db_at(1), 2)
    pred_F = 16
    for F in FACTORS:
        if db_at(F) <= TARGET_DB:
            pred_F = F
            break
    return {
        "rate": info["rate"],
        "jump_rate": info["jump_rate"],
        "order": info["order"],
        "pred_db_F1": pred_db_F1,
        "pred_F": pred_F,
    }


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print("Usage: predictor.py <corpus.json> <fps>", file=sys.stderr)
        sys.exit(2)
    items = json.load(open(sys.argv[1], encoding="utf-8"))
    fps = float(sys.argv[2])
    for it in items[:10]:
        print(it["id"], predict(it["code"], fps))
