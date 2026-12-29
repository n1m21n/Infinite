#!/usr/bin/env python3
"""Generate batch 4 of original Infinite library patches & audio-reactive WebGL embeds.

Pulls exact hex palettes from Creative Studio via creative_studio_bridge, uses
looping animations and mood boards strictly as motion/mood references (never
publishing video files), writes valid .field files, renders matching 720x450 .jpg
previews and .webp thumbs, writes WebGL ES 1.00 embed HTML, and registers items
idempotently in index.json and embeds.json.
"""
from __future__ import annotations
import json
import os
import sys
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import creative_studio_bridge as csb  # noqa: E402

LIB_DIR = os.path.join(ROOT, "website", "assets", "library")
PIXEL_DIR = os.path.join(LIB_DIR, "pixel")
PREV_DIR = os.path.join(LIB_DIR, "previews")
THUMB_DIR = os.path.join(LIB_DIR, "thumbs")
LIB_JSON = os.path.join(LIB_DIR, "index.json")
EMBEDS_DIR = os.path.join(ROOT, "website", "embeds")
EMBEDS_JSON = os.path.join(EMBEDS_DIR, "embeds.json")

W, H = 720, 450


def hex_rgb(h: str) -> tuple[float, float, float]:
    h = h.lstrip("#")
    if len(h) == 3:
        h = "".join(c * 2 for c in h)
    return (int(h[0:2], 16) / 255.0, int(h[2:4], 16) / 255.0, int(h[4:6], 16) / 255.0)


def smoothstep(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0 + 1e-12), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def mix(a, b, t):
    if isinstance(t, np.ndarray) and t.ndim == 2:
        t = t[..., None]
    return a * (1.0 - t) + b * t


def vec3_arr(rgb: tuple[float, float, float]) -> np.ndarray:
    return np.array(rgb, dtype=np.float32)


def make_grid():
    xs = (np.arange(W, dtype=np.float32) + 0.5) / W
    ys = 1.0 - (np.arange(H, dtype=np.float32) + 0.5) / H
    u, v = np.meshgrid(xs, ys)
    aspect = float(W) / float(H)
    px = (u - 0.5) * aspect
    py = v - 0.5
    return u, v, px, py, aspect


# ---------------------------------------------------------------------------
# 1. Brass Compass Rose (yahi-rose-indigo)
# ---------------------------------------------------------------------------
def render_compass_needle_rose(pal):
    # yahi-rose-indigo: #11162B #4D4DA4 #CC4764 #D6CD39 #E2E0E1
    c_night, c_indigo, c_rose, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.2
    bass, mid, high = 0.62, 0.52, 0.55

    r = np.hypot(px, py)
    ang = np.arctan2(py, px)

    # Deep indigo dial backdrop with soft center halo
    col = mix(c_indigo * 0.55 + c_night * 0.45, c_night, smoothstep(0.08, 0.85, r))

    # Concentric brass guide rings
    ring_outer = np.exp(-np.abs(r - 0.36) * 210.0)
    ring_inner = np.exp(-np.abs(r - 0.25) * 230.0)
    ring_pulse = np.exp(-np.abs(r - (0.31 + 0.015 * bass)) * 180.0)
    col = mix(col, c_gold, ring_outer * 0.92)
    col = mix(col, c_cream, ring_inner * 0.42)
    col = mix(col, c_rose, ring_pulse * (0.28 + 0.25 * mid))

    # 24 crisp dial ticks around the outer ring
    tick_ang = np.mod((ang + np.pi) * (24.0 / (2.0 * np.pi)), 1.0) - 0.5
    tick_line = smoothstep(0.08, 0.025, np.abs(tick_ang))
    major_ang = np.mod((ang + np.pi) * (4.0 / (2.0 * np.pi)), 1.0) - 0.5
    major_line = smoothstep(0.032, 0.01, np.abs(major_ang))
    in_tick = (r > 0.315) & (r < 0.36)
    in_major = (r > 0.275) & (r < 0.385)
    col = mix(col, c_cream, np.where(in_tick, tick_line * 0.65, 0.0))
    col = mix(col, c_gold, np.where(in_major, major_line * 0.95, 0.0))

    # Star-shaped rose backing
    star_r = 0.16 + 0.065 * np.power(np.abs(np.cos(ang * 4.0)), 3.0)
    star_fill = smoothstep(star_r + 0.008, star_r - 0.006, r)
    col = mix(col, c_indigo * 0.85 + c_cream * 0.15, star_fill * 0.72)

    # Swaying split compass needle (rotates gently toward north)
    theta = 0.42 * np.sin(t * 1.1) + 0.14 * np.sin(t * 2.7) * (0.6 + bass)
    cs, sn = np.cos(theta), np.sin(theta)
    nx = px * cs + py * sn
    ny = -px * sn + py * cs
    half_w = 0.042 * np.clip(1.0 - np.abs(ny) / 0.27, 0.0, 1.0)
    needle_mask = smoothstep(half_w + 0.004, half_w - 0.004, np.abs(nx)) * smoothstep(0.275, 0.26, np.abs(ny))
    north_mask = needle_mask * smoothstep(-0.005, 0.005, ny)
    south_mask = needle_mask * smoothstep(0.005, -0.005, ny)
    col = mix(col, c_rose, north_mask * 0.98)
    col = mix(col, c_cream, south_mask * 0.92)

    # Center pin
    pin_rim = smoothstep(0.048, 0.040, r)
    pin_core = smoothstep(0.025, 0.018, r)
    col = mix(col, c_gold, pin_rim)
    col = mix(col, c_night, pin_core)

    return np.clip(col, 0.0, 1.0)


def glsl_compass_needle_rose(pal):
    c_night, c_indigo, c_rose, c_gold, c_cream = [csb.hex_to_glsl_vec3(x) for x in pal[:5]]
    return f"""        vec3 cNight = {c_night};
        vec3 cIndigo = {c_indigo};
        vec3 cRose = {c_rose};
        vec3 cGold = {c_gold};
        vec3 cCream = {c_cream};

        float r = length(p);
        float ang = atan(p.y, p.x);

        col = mix(cIndigo * 0.55 + cNight * 0.45, cNight, smoothstep(0.08, 0.85, r));

        float ringOuter = exp(-abs(r - 0.36) * 210.0);
        float ringInner = exp(-abs(r - 0.25) * 230.0);
        float ringPulse = exp(-abs(r - (0.31 + 0.018 * audio_bass)) * 180.0);
        col = mix(col, cGold, ringOuter * 0.92);
        col = mix(col, cCream, ringInner * 0.42);
        col = mix(col, cRose, ringPulse * (0.28 + 0.25 * audio_mid));

        float tickAng = mod((ang + 3.14159265) * (24.0 / 6.2831853), 1.0) - 0.5;
        float tickLine = smoothstep(0.08, 0.025, abs(tickAng));
        float majorAng = mod((ang + 3.14159265) * (4.0 / 6.2831853), 1.0) - 0.5;
        float majorLine = smoothstep(0.032, 0.01, abs(majorAng));
        float inTick = step(0.315, r) * step(r, 0.36);
        float inMajor = step(0.275, r) * step(r, 0.385);
        col = mix(col, cCream, inTick * tickLine * 0.65);
        col = mix(col, cGold, inMajor * majorLine * 0.95);

        float starR = 0.16 + 0.065 * pow(abs(cos(ang * 4.0 + t * 0.18)), 3.0);
        float starFill = smoothstep(starR + 0.008, starR - 0.006, r);
        col = mix(col, cIndigo * 0.85 + cCream * 0.15, starFill * 0.72);

        float theta = 0.42 * sin(t * 1.1) + 0.14 * sin(t * 2.7) * (0.6 + audio_bass);
        float cs = cos(theta);
        float sn = sin(theta);
        vec2 np = vec2(p.x * cs + p.y * sn, -p.x * sn + p.y * cs);
        float halfW = 0.042 * clamp(1.0 - abs(np.y) / 0.27, 0.0, 1.0);
        float needleMask = smoothstep(halfW + 0.004, halfW - 0.004, abs(np.x)) * smoothstep(0.275, 0.26, abs(np.y));
        col = mix(col, cRose, needleMask * smoothstep(-0.005, 0.005, np.y) * 0.98);
        col = mix(col, cCream, needleMask * smoothstep(0.005, -0.005, np.y) * 0.92);

        float pinRim = smoothstep(0.048, 0.040, r);
        float pinCore = smoothstep(0.025, 0.018, r);
        col = mix(col, cGold, pinRim);
        col = mix(col, cNight, pinCore);"""


# ---------------------------------------------------------------------------
# 2. Spinning Record Spiral (khatam-night-ink)
# ---------------------------------------------------------------------------
def render_spinning_record_spiral(pal):
    # khatam-night-ink: #140F16 #FF2E88 #12C6BE #FFD21F #F6F0E2
    c_ink, c_pink, c_teal, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.6
    bass, mid, high = 0.60, 0.56, 0.58

    r = np.hypot(px, py)
    ang = np.arctan2(py, px)

    col = mix(c_ink, c_ink * 1.35 + c_pink * 0.08, smoothstep(0.75, 0.15, r))

    # Outer record disc
    disc = smoothstep(0.41, 0.398, r)
    col = mix(col, c_ink * 1.15 + c_cream * 0.05, disc)

    # Fine vinyl grooves with subtle teal/pink tint
    groove = 0.5 + 0.5 * np.sin(r * 220.0 - t * 2.0)
    in_vinyl = smoothstep(0.145, 0.155, r) * smoothstep(0.395, 0.382, r)
    sheen = np.power(np.maximum(0.0, np.cos((ang - 0.65) * 2.0)), 6.0)
    groove_col = mix(c_teal, c_pink, 0.5 + 0.5 * np.sin(r * 16.0 - t * 0.7))
    col = mix(col, groove_col, in_vinyl * sheen * (0.28 + 0.28 * groove + 0.15 * mid))

    # Bold rotating cream spiral stripe on the grooves
    spiral_val = np.sin(r * 34.0 + ang * 2.0 - t * 2.6)
    spiral_mask = smoothstep(0.62, 0.82, spiral_val) * in_vinyl
    col = mix(col, c_cream, spiral_mask * 0.55)

    # Gold outer rim ring
    rim = np.exp(-np.abs(r - 0.402) * 220.0)
    col = mix(col, c_gold, rim * 0.82)

    # Center record label
    label = smoothstep(0.152 + 0.008 * bass, 0.144 + 0.008 * bass, r)
    col = mix(col, c_gold, label)
    stripe = smoothstep(0.025, 0.018, np.abs(py * np.cos(t * 0.8) - px * np.sin(t * 0.8)))
    col = mix(col, c_pink, label * stripe * 0.92)
    spindle = smoothstep(0.026, 0.019, r)
    col = mix(col, c_ink, spindle)

    # Tiny drifting beat dots in the corners
    for i in range(6):
        fi = float(i)
        ox = np.cos(fi * 1.05 + t * 0.35) * 0.54
        oy = np.sin(fi * 1.45 - t * 0.28) * 0.32
        dd = np.hypot(px - ox, py - oy)
        col = mix(col, c_teal if i % 2 == 0 else c_pink, smoothstep(0.024, 0.014, dd) * 0.85)

    return np.clip(col, 0.0, 1.0)


def glsl_spinning_record_spiral(pal):
    c_ink, c_pink, c_teal, c_gold, c_cream = [csb.hex_to_glsl_vec3(x) for x in pal[:5]]
    return f"""        vec3 cInk = {c_ink};
        vec3 cPink = {c_pink};
        vec3 cTeal = {c_teal};
        vec3 cGold = {c_gold};
        vec3 cCream = {c_cream};

        float r = length(p);
        float ang = atan(p.y, p.x);

        col = mix(cInk, cInk * 1.35 + cPink * 0.08, smoothstep(0.75, 0.15, r));

        float disc = smoothstep(0.41, 0.398, r);
        col = mix(col, cInk * 1.15 + cCream * 0.05, disc);

        float groove = 0.5 + 0.5 * sin(r * 220.0 - t * 2.0);
        float inVinyl = smoothstep(0.145, 0.155, r) * smoothstep(0.395, 0.382, r);
        float sheen = pow(max(0.0, cos((ang - 0.65) * 2.0)), 6.0);
        vec3 grooveCol = mix(cTeal, cPink, 0.5 + 0.5 * sin(r * 16.0 - t * 0.7));
        col = mix(col, grooveCol, inVinyl * sheen * (0.28 + 0.28 * groove + 0.18 * audio_mid));

        float spiralVal = sin(r * 34.0 + ang * 2.0 - t * 2.6);
        float spiralMask = smoothstep(0.62, 0.82, spiralVal) * inVinyl;
        col = mix(col, cCream, spiralMask * 0.55);

        float rim = exp(-abs(r - 0.402) * 220.0);
        col = mix(col, cGold, rim * 0.82);

        float label = smoothstep(0.152 + 0.012 * audio_bass, 0.144 + 0.012 * audio_bass, r);
        col = mix(col, cGold, label);
        float stripe = smoothstep(0.025, 0.018, abs(p.y * cos(t * 0.8) - p.x * sin(t * 0.8)));
        col = mix(col, cPink, label * stripe * 0.92);
        col = mix(col, cInk, smoothstep(0.026, 0.019, r));

        for (int i = 0; i < 6; i++) {{
          float fi = float(i);
          vec2 op = vec2(cos(fi * 1.05 + t * 0.35) * 0.54, sin(fi * 1.45 - t * 0.28) * 0.32);
          float dd = length(p - op);
          vec3 dc = mod(fi, 2.0) < 0.5 ? cTeal : cPink;
          col = mix(col, dc, smoothstep(0.024 + 0.008 * audio_high, 0.014, dd) * 0.85);
        }}"""


# ---------------------------------------------------------------------------
# 3. Dusk Lantern Ripple (teri-dusk)
# ---------------------------------------------------------------------------
def render_dusk_lantern_ripple(pal):
    # teri-dusk: #EDE8DB #5C41C0 #40284C #E74562 #160C18
    c_cream, c_violet, c_plum, c_coral, c_dark = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.1
    bass, mid, high = 0.58, 0.50, 0.54

    horizon = -0.04
    sky_t = np.clip((py - horizon) / 0.56, 0.0, 1.0)
    sky = mix(c_coral * 0.45 + c_cream * 0.55, c_violet, smoothstep(0.0, 0.72, sky_t))
    sky = mix(sky, c_plum, smoothstep(0.55, 1.0, sky_t))

    # Glowing coral lantern sun
    sun_pos_y = 0.14 + 0.015 * np.sin(t * 0.8)
    sd = np.hypot(px, py - sun_pos_y)
    sky += c_coral * np.exp(-sd * 5.2)[..., None] * 0.42
    sky = mix(sky, c_cream, smoothstep(0.145 + 0.01 * bass, 0.132 + 0.01 * bass, sd))
    sky = mix(sky, c_coral, smoothstep(0.128, 0.095, sd) * smoothstep(-0.08, 0.12, py - sun_pos_y) * 0.42)

    # Dark plum water below horizon
    depth = np.clip((horizon - py) / 0.48, 0.0, 1.0)
    water = mix(c_plum, c_dark, smoothstep(0.0, 0.9, depth))

    # Swaying horizontal lantern reflections on water
    wave_freq = 44.0 + depth * 32.0
    sway = 0.045 * np.sin(depth * 26.0 - t * 2.2) * (0.4 + depth)
    ripple = smoothstep(0.28, 0.78, np.sin(depth * wave_freq - t * 2.8))
    refl_w = 0.16 + depth * 0.16 + 0.03 * bass
    in_refl = smoothstep(refl_w, 0.015, np.abs(px - sway))
    refl_col = mix(c_cream, c_coral, smoothstep(0.0, 0.75, depth))
    water = mix(water, refl_col, ripple * in_refl * (0.95 - depth * 0.35))

    # Crisp calm horizon line
    is_sky = smoothstep(horizon - 0.005, horizon + 0.005, py)
    col = mix(water, sky, is_sky)
    col = mix(col, c_cream, np.exp(-np.abs(py - horizon) * 180.0) * 0.38)

    # Subtle distant soft hills on left and right
    hill_h = horizon + 0.055 * smoothstep(0.22, 0.65, np.abs(px)) * (0.7 + 0.3 * np.sin(px * 6.0))
    hill_mask = smoothstep(hill_h + 0.006, hill_h - 0.006, py) * is_sky
    col = mix(col, c_dark * 0.7 + c_plum * 0.3, hill_mask * 0.85)

    return np.clip(col, 0.0, 1.0)


def glsl_dusk_lantern_ripple(pal):
    c_cream, c_violet, c_plum, c_coral, c_dark = [csb.hex_to_glsl_vec3(x) for x in pal[:5]]
    return f"""        vec3 cCream = {c_cream};
        vec3 cViolet = {c_violet};
        vec3 cPlum = {c_plum};
        vec3 cCoral = {c_coral};
        vec3 cDark = {c_dark};

        float horizon = -0.04;
        float skyT = clamp((p.y - horizon) / 0.56, 0.0, 1.0);
        vec3 sky = mix(cCoral * 0.45 + cCream * 0.55, cViolet, smoothstep(0.0, 0.72, skyT));
        sky = mix(sky, cPlum, smoothstep(0.55, 1.0, skyT));

        float sunY = 0.14 + 0.015 * sin(t * 0.8);
        float sd = length(vec2(p.x, p.y - sunY));
        sky += cCoral * exp(-sd * 5.2) * (0.36 + 0.16 * audio_mid);
        sky = mix(sky, cCream, smoothstep(0.145 + 0.012 * audio_bass, 0.132 + 0.012 * audio_bass, sd));
        sky = mix(sky, cCoral, smoothstep(0.128, 0.095, sd) * smoothstep(-0.08, 0.12, p.y - sunY) * 0.42);

        float depth = clamp((horizon - p.y) / 0.48, 0.0, 1.0);
        vec3 water = mix(cPlum, cDark, smoothstep(0.0, 0.9, depth));

        float waveFreq = 44.0 + depth * 32.0;
        float sway = 0.045 * sin(depth * 26.0 - t * 2.2) * (0.4 + depth);
        float ripple = smoothstep(0.28, 0.78, sin(depth * waveFreq - t * 2.8));
        float reflW = 0.16 + depth * 0.16 + 0.03 * audio_bass;
        float inRefl = smoothstep(reflW, 0.015, abs(p.x - sway));
        vec3 reflCol = mix(cCream, cCoral, smoothstep(0.0, 0.75, depth));
        water = mix(water, reflCol, ripple * inRefl * (0.95 - depth * 0.35));

        float isSky = smoothstep(horizon - 0.005, horizon + 0.005, p.y);
        col = mix(water, sky, isSky);
        col = mix(col, cCream, exp(-abs(p.y - horizon) * 180.0) * 0.38);

        float hillH = horizon + 0.055 * smoothstep(0.22, 0.65, abs(p.x)) * (0.7 + 0.3 * sin(p.x * 6.0));
        float hillMask = smoothstep(hillH + 0.006, hillH - 0.006, p.y) * isSky;
        col = mix(col, cDark * 0.7 + cPlum * 0.3, hillMask * 0.85);"""


# ---------------------------------------------------------------------------
# 4. Petal Clock Wheel (riso-pop)
# ---------------------------------------------------------------------------
def render_petal_clock_wheel(pal):
    # riso-pop: #F6EAD2 #F2393B #2733D1 #1ECCB9 #F1DE21 #1D1216
    c_paper, c_red, c_blue, c_teal, c_yellow, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:6]]
    u, v, px, py, _ = make_grid()
    t = 1.4
    bass, mid, high = 0.60, 0.54, 0.58

    r = np.hypot(px, py)
    ang = np.arctan2(py, px)

    # Warm cream risograph paper with subtle printed dot grid
    col = c_paper.copy() * np.ones_like(r)[..., None]
    dot_gx = np.mod(px * 26.0, 1.0) - 0.5
    dot_gy = np.mod(py * 26.0, 1.0) - 0.5
    paper_dots = smoothstep(0.16, 0.06, np.hypot(dot_gx, dot_gy))
    col = mix(col, c_teal, paper_dots * 0.14)

    # Outer teal petal ring
    p1 = 0.34 + 0.055 * np.cos((ang + t * 0.22) * 12.0)
    col = mix(col, c_teal, smoothstep(p1 + 0.008, p1 - 0.006, r) * 0.94)

    # Middle cobalt petal ring
    p2 = 0.245 + 0.045 * np.cos((ang - t * 0.32) * 8.0) + 0.012 * bass
    col = mix(col, c_blue, smoothstep(p2 + 0.008, p2 - 0.006, r) * 0.95)

    # Inner red petal star
    p3 = 0.155 + 0.032 * np.cos((ang + t * 0.48) * 6.0)
    col = mix(col, c_red, smoothstep(p3 + 0.007, p3 - 0.006, r) * 0.96)

    # Sunny yellow center dial with tiny ink dots
    col = mix(col, c_yellow, smoothstep(0.088, 0.080, r))
    col = mix(col, c_ink, smoothstep(0.022, 0.015, r))

    # Crisp clock tick marks around center
    tk = np.mod((ang + np.pi) * (12.0 / (2.0 * np.pi)), 1.0) - 0.5
    tk_mask = smoothstep(0.09, 0.03, np.abs(tk)) * (r > 0.055) * (r < 0.075)
    col = mix(col, c_ink, np.where(tk_mask > 0, tk_mask, 0.0) * 0.85)

    return np.clip(col, 0.0, 1.0)


def glsl_petal_clock_wheel(pal):
    c_paper, c_red, c_blue, c_teal, c_yellow, c_ink = [csb.hex_to_glsl_vec3(x) for x in pal[:6]]
    return f"""        vec3 cPaper = {c_paper};
        vec3 cRed = {c_red};
        vec3 cBlue = {c_blue};
        vec3 cTeal = {c_teal};
        vec3 cYellow = {c_yellow};
        vec3 cInk = {c_ink};

        float r = length(p);
        float ang = atan(p.y, p.x);

        col = cPaper;
        vec2 dg = mod(p * 26.0, 1.0) - 0.5;
        float paperDots = smoothstep(0.16, 0.06, length(dg));
        col = mix(col, cTeal, paperDots * 0.14);

        float p1 = 0.34 + 0.055 * cos((ang + t * 0.22) * 12.0);
        col = mix(col, cTeal, smoothstep(p1 + 0.008, p1 - 0.006, r) * 0.94);

        float p2 = 0.245 + 0.045 * cos((ang - t * 0.32) * 8.0) + 0.015 * audio_bass;
        col = mix(col, cBlue, smoothstep(p2 + 0.008, p2 - 0.006, r) * 0.95);

        float p3 = 0.155 + 0.032 * cos((ang + t * 0.48) * 6.0) + 0.010 * audio_mid;
        col = mix(col, cRed, smoothstep(p3 + 0.007, p3 - 0.006, r) * 0.96);

        col = mix(col, cYellow, smoothstep(0.088 + 0.008 * audio_high, 0.080, r));
        col = mix(col, cInk, smoothstep(0.022, 0.015, r));

        float tk = mod((ang + 3.14159265) * (12.0 / 6.2831853), 1.0) - 0.5;
        float tkMask = smoothstep(0.09, 0.03, abs(tk)) * step(0.055, r) * step(r, 0.075);
        col = mix(col, cInk, tkMask * 0.85);"""


# ---------------------------------------------------------------------------
# 5. Ember Ribbon Flame (psych-heat)
# ---------------------------------------------------------------------------
def render_ember_ribbon_flame(pal):
    # psych-heat: #261811 #F61D77 #F26723 #E3D676 #F6EAD2
    c_espresso, c_pink, c_orange, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.5
    bass, mid, high = 0.60, 0.55, 0.52

    col = mix(c_espresso, c_espresso * 1.45 + c_pink * 0.14, np.clip(0.55 - py * 0.7, 0.0, 1.0))

    # Three layered swaying silk flame ribbons
    ribbons = [
        (0.00, 0.24, 0.10, 4.8, 0.0, c_pink),
        (-0.08, 0.19, 0.08, 5.4, 1.4, c_orange),
        (0.06, 0.13, 0.06, 6.2, 2.7, c_gold),
    ]
    for offset, width, sway, freq, phase, rc in ribbons:
        y_norm = np.clip((py + 0.5) / 1.0, 0.0, 1.0)
        cx = offset + sway * np.sin(py * freq - t * 2.1 + phase) * (0.25 + 0.75 * y_norm)
        taper = width * (1.0 - 0.68 * y_norm) * (0.9 + 0.18 * bass)
        d = np.abs(px - cx)
        ribbon = smoothstep(taper + 0.014, taper - 0.010, d) * smoothstep(0.49, 0.30, py)
        glow = np.exp(-d * 10.0) * (1.0 - y_norm * 0.5) * 0.35
        col = col + rc * glow[..., None]
        col = mix(col, rc, ribbon * 0.92)

    # Cream spark dots floating up
    for i in range(8):
        fi = float(i)
        sx = np.sin(fi * 2.7 + t * 0.5) * 0.34
        sy = np.mod(-0.45 + fi * 0.14 + t * 0.18, 0.95) - 0.45
        sd = np.hypot(px - sx, py - sy)
        col = mix(col, c_cream, smoothstep(0.018, 0.008, sd) * 0.9)

    return np.clip(col, 0.0, 1.0)


def glsl_ember_ribbon_flame(pal):
    c_espresso, c_pink, c_orange, c_gold, c_cream = [csb.hex_to_glsl_vec3(x) for x in pal[:5]]
    return f"""        vec3 cEspresso = {c_espresso};
        vec3 cPink = {c_pink};
        vec3 cOrange = {c_orange};
        vec3 cGold = {c_gold};
        vec3 cCream = {c_cream};

        col = mix(cEspresso, cEspresso * 1.45 + cPink * 0.14, clamp(0.55 - p.y * 0.7, 0.0, 1.0));
        float yNorm = clamp(p.y + 0.5, 0.0, 1.0);

        float cx1 = 0.10 * sin(p.y * 4.8 - t * 2.1) * (0.25 + 0.75 * yNorm);
        float w1 = 0.24 * (1.0 - 0.68 * yNorm) * (0.9 + 0.18 * audio_bass);
        float d1 = abs(p.x - cx1);
        col += cPink * exp(-d1 * 10.0) * (1.0 - yNorm * 0.5) * 0.35;
        col = mix(col, cPink, smoothstep(w1 + 0.014, w1 - 0.010, d1) * smoothstep(0.49, 0.30, p.y) * 0.92);

        float cx2 = -0.08 + 0.08 * sin(p.y * 5.4 - t * 2.1 + 1.4) * (0.25 + 0.75 * yNorm);
        float w2 = 0.19 * (1.0 - 0.68 * yNorm) * (0.9 + 0.16 * audio_mid);
        float d2 = abs(p.x - cx2);
        col += cOrange * exp(-d2 * 10.0) * (1.0 - yNorm * 0.5) * 0.35;
        col = mix(col, cOrange, smoothstep(w2 + 0.014, w2 - 0.010, d2) * smoothstep(0.49, 0.30, p.y) * 0.92);

        float cx3 = 0.06 + 0.06 * sin(p.y * 6.2 - t * 2.1 + 2.7) * (0.25 + 0.75 * yNorm);
        float w3 = 0.13 * (1.0 - 0.68 * yNorm) * (0.9 + 0.15 * audio_high);
        float d3 = abs(p.x - cx3);
        col += cGold * exp(-d3 * 10.0) * (1.0 - yNorm * 0.5) * 0.35;
        col = mix(col, cGold, smoothstep(w3 + 0.014, w3 - 0.010, d3) * smoothstep(0.49, 0.30, p.y) * 0.92);

        for (int i = 0; i < 8; i++) {{
          float fi = float(i);
          float sx = sin(fi * 2.7 + t * 0.5) * 0.34;
          float sy = mod(-0.45 + fi * 0.14 + t * 0.18, 0.95) - 0.45;
          float sd = length(p - vec2(sx, sy));
          col = mix(col, cCream, smoothstep(0.018 + 0.006 * audio_high, 0.008, sd) * 0.9);
        }}"""


ITEMS = [
    {
        "slug": "compass-needle-rose",
        "name": "Brass Compass Rose",
        "palette": "yahi-rose-indigo",
        "reference_loop": "taste-brass-compass-needle-snaps-toward-",
        "tags": ["compass", "gold", "indigo", "rose", "dial", "pixel", "shader"],
        "description": "Deep indigo compass dial with fine gold ticks and a swaying rose-and-cream needle that gently snaps north on the beat, coloured with the Creative Studio yahi-rose-indigo palette.",
        "renderer": render_compass_needle_rose,
        "glsl_fn": glsl_compass_needle_rose,
        "field_code": """// Brass Compass Rose (Creative Studio palette: yahi-rose-indigo)
param float swing = 0.42 [0.05, 1.2];
param float speed = 1.1 [0.2, 3.0];
param float glow = 0.35 [0.0, 1.0];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 cNight  = vec3(0.067, 0.086, 0.169);
vec3 cIndigo = vec3(0.302, 0.302, 0.643);
vec3 cRose   = vec3(0.800, 0.278, 0.392);
vec3 cGold   = vec3(0.839, 0.804, 0.224);
vec3 cCream  = vec3(0.886, 0.878, 0.882);

float r = length(p);
float ang = atan(p.y, p.x);
vec3 col = mix(cIndigo * 0.55 + cNight * 0.45, cNight, smoothstep(0.08, 0.85, r));
col = mix(col, cGold, exp(-abs(r - 0.36) * 210.0) * 0.92);
col = mix(col, cCream, exp(-abs(r - 0.25) * 230.0) * 0.42);
col = mix(col, cRose, exp(-abs(r - (0.31 + 0.018 * bass)) * 180.0) * glow);

float theta = swing * sin(time * speed) + 0.14 * sin(time * speed * 2.4) * (0.6 + bass);
vec2 np = vec2(p.x * cos(theta) + p.y * sin(theta), -p.x * sin(theta) + p.y * cos(theta));
float hw = 0.042 * clamp(1.0 - abs(np.y) / 0.27, 0.0, 1.0);
float nMask = smoothstep(hw + 0.004, hw - 0.004, abs(np.x)) * smoothstep(0.275, 0.26, abs(np.y));
col = mix(col, cRose, nMask * smoothstep(-0.005, 0.005, np.y) * 0.98);
col = mix(col, cCream, nMask * smoothstep(0.005, -0.005, np.y) * 0.92);
col = mix(col, cGold, smoothstep(0.048, 0.040, r));
col = mix(col, cNight, smoothstep(0.025, 0.018, r));
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
    {
        "slug": "spinning-record-spiral",
        "name": "Spinning Record Spiral",
        "palette": "khatam-night-ink",
        "reference_loop": "taste-cracked-vinyl-disc-spins-a-hypnoti",
        "tags": ["record", "vinyl", "spiral", "pink", "teal", "music", "pixel", "shader"],
        "description": "Deep ink record disc with fine teal and pink light grooves, a rotating cream spiral stripe, and a warm gold center label pulsing to the beat, coloured with the Creative Studio khatam-night-ink palette.",
        "renderer": render_spinning_record_spiral,
        "glsl_fn": glsl_spinning_record_spiral,
        "field_code": """// Spinning Record Spiral (Creative Studio palette: khatam-night-ink)
param float spin = 2.6 [0.4, 5.0];
param float sheenAmt = 0.35 [0.0, 1.0];
param float labelSize = 0.148 [0.08, 0.22];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 cInk   = vec3(0.078, 0.059, 0.086);
vec3 cPink  = vec3(1.000, 0.180, 0.533);
vec3 cTeal  = vec3(0.071, 0.776, 0.745);
vec3 cGold  = vec3(1.000, 0.824, 0.122);
vec3 cCream = vec3(0.965, 0.941, 0.886);

float r = length(p);
float ang = atan(p.y, p.x);
vec3 col = mix(cInk, cInk * 1.35 + cPink * 0.08, smoothstep(0.75, 0.15, r));
col = mix(col, cInk * 1.15 + cCream * 0.05, smoothstep(0.41, 0.398, r));
float inVinyl = smoothstep(labelSize, labelSize + 0.01, r) * smoothstep(0.395, 0.382, r);
float sheen = pow(max(0.0, cos((ang - 0.65) * 2.0)), 6.0);
vec3 gCol = mix(cTeal, cPink, 0.5 + 0.5 * sin(r * 16.0 - time * 0.7));
col = mix(col, gCol, inVinyl * sheen * sheenAmt);
col = mix(col, cCream, smoothstep(0.62, 0.82, sin(r * 34.0 + ang * 2.0 - time * spin)) * inVinyl * 0.55);
col = mix(col, cGold, exp(-abs(r - 0.402) * 220.0) * 0.82);
col = mix(col, cGold, smoothstep(labelSize + 0.008 * bass, labelSize + 0.008 * bass - 0.008, r));
col = mix(col, cInk, smoothstep(0.026, 0.019, r));
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
    {
        "slug": "dusk-lantern-ripple",
        "name": "Dusk Lantern Ripple",
        "palette": "teri-dusk",
        "reference_loop": "teri-aankhon-mein-melt-sun",
        "tags": ["dusk", "sunset", "water", "ripple", "lantern", "calm", "pixel", "shader"],
        "description": "Warm cream-to-dusk sky with a glowing coral sun dipping behind calm water ripples and swaying light reflections, coloured with the Creative Studio teri-dusk palette.",
        "renderer": render_dusk_lantern_ripple,
        "glsl_fn": glsl_dusk_lantern_ripple,
        "field_code": """// Dusk Lantern Ripple (Creative Studio palette: teri-dusk)
param float waveSpeed = 2.8 [0.4, 6.0];
param float sunGlow = 0.40 [0.0, 1.0];
param float rippleAmt = 0.90 [0.1, 1.2];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 cCream  = vec3(0.929, 0.910, 0.859);
vec3 cViolet = vec3(0.361, 0.255, 0.753);
vec3 cPlum   = vec3(0.251, 0.157, 0.298);
vec3 cCoral  = vec3(0.906, 0.271, 0.384);
vec3 cDark   = vec3(0.086, 0.047, 0.094);

float horizon = -0.04;
float skyT = clamp((p.y - horizon) / 0.56, 0.0, 1.0);
vec3 sky = mix(cCoral * 0.45 + cCream * 0.55, cViolet, smoothstep(0.0, 0.72, skyT));
float sd = length(vec2(p.x, p.y - 0.14));
sky += cCoral * exp(-sd * 5.2) * sunGlow;
sky = mix(sky, cCream, smoothstep(0.145 + 0.01 * bass, 0.132 + 0.01 * bass, sd));

float depth = clamp((horizon - p.y) / 0.48, 0.0, 1.0);
vec3 water = mix(cPlum, cDark, smoothstep(0.0, 0.9, depth));
float sway = 0.045 * sin(depth * 26.0 - time * 2.2) * (0.4 + depth);
float ripple = smoothstep(0.28, 0.78, sin(depth * (44.0 + depth * 32.0) - time * waveSpeed));
float inRefl = smoothstep(0.16 + depth * 0.16 + 0.03 * bass, 0.015, abs(p.x - sway));
water = mix(water, mix(cCream, cCoral, depth), ripple * inRefl * rippleAmt);

vec3 col = mix(water, sky, smoothstep(horizon - 0.005, horizon + 0.005, p.y));
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
    {
        "slug": "petal-clock-wheel",
        "name": "Petal Clock Wheel",
        "palette": "riso-pop",
        "reference_loop": "teri-aankhon-mein-lotus-dial",
        "tags": ["petals", "flower", "wheel", "paper", "print", "colorful", "pixel", "shader"],
        "description": "Warm cream dot-print paper topped with layered turning teal, cobalt, and red petal rings and a sunny yellow dial center, coloured with the Creative Studio riso-pop palette.",
        "renderer": render_petal_clock_wheel,
        "glsl_fn": glsl_petal_clock_wheel,
        "field_code": """// Petal Clock Wheel (Creative Studio palette: riso-pop)
param float spinSpeed = 0.32 [0.05, 1.2];
param float dotGrid = 26.0 [10.0, 50.0];
param float petalPulse = 0.015 [0.0, 0.05];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 cPaper  = vec3(0.965, 0.918, 0.824);
vec3 cRed    = vec3(0.949, 0.224, 0.231);
vec3 cBlue   = vec3(0.153, 0.200, 0.820);
vec3 cTeal   = vec3(0.118, 0.800, 0.725);
vec3 cYellow = vec3(0.945, 0.871, 0.129);
vec3 cInk    = vec3(0.114, 0.071, 0.086);

float r = length(p);
float ang = atan(p.y, p.x);
vec3 col = mix(cPaper, cTeal, smoothstep(0.16, 0.06, length(mod(p * dotGrid, 1.0) - 0.5)) * 0.14);
col = mix(col, cTeal, smoothstep(0.348 + 0.055 * cos((ang + time * spinSpeed * 0.7) * 12.0), 0.334 + 0.055 * cos((ang + time * spinSpeed * 0.7) * 12.0), r) * 0.94);
col = mix(col, cBlue, smoothstep(0.253 + 0.045 * cos((ang - time * spinSpeed) * 8.0) + petalPulse * bass, 0.239 + 0.045 * cos((ang - time * spinSpeed) * 8.0) + petalPulse * bass, r) * 0.95);
col = mix(col, cRed, smoothstep(0.162 + 0.032 * cos((ang + time * spinSpeed * 1.5) * 6.0), 0.149 + 0.032 * cos((ang + time * spinSpeed * 1.5) * 6.0), r) * 0.96);
col = mix(col, cYellow, smoothstep(0.088, 0.080, r));
col = mix(col, cInk, smoothstep(0.022, 0.015, r));
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
    {
        "slug": "ember-ribbon-flame",
        "name": "Ember Ribbon Flame",
        "palette": "psych-heat",
        "reference_loop": "snap-2026-12-19-alpha-ember-flame-n",
        "tags": ["ember", "flame", "warm", "ribbon", "orange", "pink", "pixel", "shader"],
        "description": "Soft glowing hot-pink, tangerine, and gold flame ribbons swaying upward against dark espresso with drifting cream sparks, coloured with the Creative Studio psych-heat palette.",
        "renderer": render_ember_ribbon_flame,
        "glsl_fn": glsl_ember_ribbon_flame,
        "field_code": """// Ember Ribbon Flame (Creative Studio palette: psych-heat)
param float flowSpeed = 2.1 [0.4, 5.0];
param float swayAmp = 0.10 [0.02, 0.25];
param float glowAmt = 0.35 [0.0, 1.0];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 cEspresso = vec3(0.149, 0.094, 0.067);
vec3 cPink     = vec3(0.965, 0.114, 0.467);
vec3 cOrange   = vec3(0.949, 0.404, 0.137);
vec3 cGold     = vec3(0.890, 0.839, 0.463);

float yNorm = clamp(p.y + 0.5, 0.0, 1.0);
vec3 col = mix(cEspresso, cEspresso * 1.45 + cPink * 0.14, clamp(0.55 - p.y * 0.7, 0.0, 1.0));
float cx1 = swayAmp * sin(p.y * 4.8 - time * flowSpeed) * (0.25 + 0.75 * yNorm);
float w1 = 0.24 * (1.0 - 0.68 * yNorm) * (0.9 + 0.18 * bass);
float d1 = abs(p.x - cx1);
col += cPink * exp(-d1 * 10.0) * (1.0 - yNorm * 0.5) * glowAmt;
col = mix(col, cPink, smoothstep(w1 + 0.014, w1 - 0.010, d1) * smoothstep(0.49, 0.30, p.y) * 0.92);
float cx2 = -0.08 + swayAmp * 0.8 * sin(p.y * 5.4 - time * flowSpeed + 1.4) * (0.25 + 0.75 * yNorm);
float w2 = 0.19 * (1.0 - 0.68 * yNorm);
col = mix(col, cOrange, smoothstep(w2 + 0.014, w2 - 0.010, abs(p.x - cx2)) * smoothstep(0.49, 0.30, p.y) * 0.92);
float cx3 = 0.06 + swayAmp * 0.6 * sin(p.y * 6.2 - time * flowSpeed + 2.7) * (0.25 + 0.75 * yNorm);
float w3 = 0.13 * (1.0 - 0.68 * yNorm);
col = mix(col, cGold, smoothstep(w3 + 0.014, w3 - 0.010, abs(p.x - cx3)) * smoothstep(0.49, 0.30, p.y) * 0.92);
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
]


def build_embed_html(item: dict, pal_colors: list[str]) -> str:
    slug = item["slug"]
    title = item["name"]
    desc = item["description"]
    body = item["glsl_fn"](pal_colors)
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0, viewport-fit=cover">
  <meta name="theme-color" content="#151930">
  <title>{title}: audio-reactive visual | Infinite</title>
  <meta name="description" content="{desc}">
  <link rel="canonical" href="https://infinitedevices.org/embeds/{slug}.html">
  <style>
    * {{ box-sizing: border-box; margin: 0; padding: 0; }}
    html, body {{ width: 100%; height: 100%; overflow: hidden; background: #151930; }}
    main {{ position: relative; width: 100%; height: 100%; overflow: hidden; }}
    canvas {{ width: 100%; height: 100%; display: block; }}
  </style>
</head>
<body>
  <main>
    <h1 class="sr-only">{title}</h1>
    <canvas id="gl" role="img" aria-label="{title}, an audio-reactive visual"></canvas>
  </main>

  <script>
    const canvas = document.getElementById("gl");
    const gl = canvas.getContext("webgl");
    if (!gl) {{ document.body.innerHTML = '<p class="fallback">This visual needs WebGL, which this browser does not offer.</p>'; }}

    const vsSource = `
      attribute vec2 position;
      void main() {{
        gl_Position = vec4(position, 0.0, 1.0);
      }}
    `;

    const fsSource = `
      precision highp float;
      uniform vec2 res;
      uniform float t;
      uniform float aspect;
      uniform float audio_bass;
      uniform float audio_mid;
      uniform float audio_high;

      void main() {{
        vec2 uv = gl_FragCoord.xy / res.xy;
        vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
        vec3 col = vec3(0.0);
        float alpha = 1.0;

{body}

        gl_FragColor = vec4(col, alpha);
      }}
    `;

    function createShader(gl, type, source) {{
      const shader = gl.createShader(type);
      gl.shaderSource(shader, source);
      gl.compileShader(shader);
      if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) {{
        console.error(gl.getShaderInfoLog(shader));
        gl.deleteShader(shader);
        return null;
      }}
      return shader;
    }}

    const program = gl.createProgram();
    gl.attachShader(program, createShader(gl, gl.VERTEX_SHADER, vsSource));
    gl.attachShader(program, createShader(gl, gl.FRAGMENT_SHADER, fsSource));
    gl.linkProgram(program);

    const positionBuffer = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, positionBuffer);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1,-1, 1,-1, -1,1, -1,1, 1,-1, 1,1]), gl.STATIC_DRAW);

    const posLoc = gl.getAttribLocation(program, "position");
    gl.enableVertexAttribArray(posLoc);
    gl.vertexAttribPointer(posLoc, 2, gl.FLOAT, false, 0, 0);

    const uRes = gl.getUniformLocation(program, "res");
    const uTime = gl.getUniformLocation(program, "t");
    const uAspect = gl.getUniformLocation(program, "aspect");
    const uBass = gl.getUniformLocation(program, "audio_bass");
    const uMid = gl.getUniformLocation(program, "audio_mid");
    const uHigh = gl.getUniformLocation(program, "audio_high");

    let audioContext = null, analyser = null, freqData = null;
    let bass = 0.5, mid = 0.5, high = 0.5;
    document.getElementById("btn-audio")?.addEventListener("click", async () => {{
      if (!audioContext) {{
        audioContext = new (window.AudioContext || window.webkitAudioContext)();
        try {{
          const stream = await navigator.mediaDevices.getUserMedia({{ audio: true }});
          const source = audioContext.createMediaStreamSource(stream);
          analyser = audioContext.createAnalyser();
          analyser.fftSize = 64;
          source.connect(analyser);
          freqData = new Uint8Array(analyser.frequencyBinCount);
          document.getElementById("btn-audio").classList.add("on");document.getElementById("btn-audio").setAttribute("aria-label","Microphone on");
        }} catch(e) {{
          document.getElementById("btn-audio").classList.add("off");document.getElementById("btn-audio").setAttribute("aria-label","Microphone blocked");
        }}
      }}
    }});

    function resize() {{
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const w = Math.max(1, Math.round((canvas.clientWidth || window.innerWidth) * dpr));
      const h = Math.max(1, Math.round((canvas.clientHeight || window.innerHeight) * dpr));
      if (canvas.width !== w || canvas.height !== h) {{
        canvas.width = w;
        canvas.height = h;
        gl.viewport(0, 0, canvas.width, canvas.height);
      }}
    }}

    const start = performance.now();
    function render() {{
      resize();
      gl.useProgram(program);
      const elapsed = (performance.now() - start) * 0.001;
      if (analyser && freqData) {{
        analyser.getByteFrequencyData(freqData);
        bass = (freqData[1] + freqData[2]) / 255.0;
        mid = (freqData[8] + freqData[9]) / 255.0;
        high = (freqData[20] + freqData[21]) / 255.0;
      }} else {{
        bass = 0.5 + 0.25 * Math.sin(elapsed * 1.4);
        mid = 0.5 + 0.25 * Math.cos(elapsed * 2.1);
        high = 0.5 + 0.25 * Math.sin(elapsed * 3.2);
      }}
      gl.uniform2f(uRes, canvas.width, canvas.height);
      gl.uniform1f(uTime, elapsed);
      gl.uniform1f(uAspect, canvas.width / Math.max(1, canvas.height));
      gl.uniform1f(uBass, bass);
      gl.uniform1f(uMid, mid);
      gl.uniform1f(uHigh, high);
      gl.drawArrays(gl.TRIANGLES, 0, 6);
      requestAnimationFrame(render);
    }}
    render();
  </script>
</body>
</html>
"""


def main() -> int:
    os.makedirs(PIXEL_DIR, exist_ok=True)
    os.makedirs(PREV_DIR, exist_ok=True)
    os.makedirs(THUMB_DIR, exist_ok=True)
    os.makedirs(EMBEDS_DIR, exist_ok=True)

    palettes = {p["id"]: p["colors"] for p in csb.get_palettes(50)}
    lib_data = json.load(open(LIB_JSON, encoding="utf-8"))
    emb_data = json.load(open(EMBEDS_JSON, encoding="utf-8"))

    lib_by_id = {it["id"]: i for i, it in enumerate(lib_data["items"])}
    emb_by_slug = {it["slug"]: i for i, it in enumerate(emb_data["items"])}

    for item in ITEMS:
        slug = item["slug"]
        pid = item["palette"]
        if pid not in palettes:
            raise SystemExit(f"Creative Studio palette {pid!r} not found")
        pal_colors = palettes[pid]

        field_obj = {
            "format": "field",
            "version": 1,
            "meta": {
                "name": item["name"],
                "author": "Infinite",
                "description": item["description"],
                "domain": "pixel",
                "palette": pid,
                "reference_loop": item["reference_loop"],
            },
            "device": {
                "code": item["field_code"],
                "params": {},
            },
        }
        for ln in item["field_code"].splitlines():
            ln = ln.strip()
            if ln.startswith("param float ") and "=" in ln:
                rest = ln[len("param float "):]
                pname, rhs = rest.split("=", 1)
                val = float(rhs.split("[", 1)[0].strip().rstrip(";"))
                field_obj["device"]["params"][pname.strip()] = val

        field_path = os.path.join(PIXEL_DIR, f"{slug}.field")
        with open(field_path, "w", encoding="utf-8") as f:
            json.dump(field_obj, f, indent=2)
            f.write("\n")

        arr = item["renderer"](pal_colors)
        img = Image.fromarray((np.clip(arr, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8), mode="RGB")
        prev_path = os.path.join(PREV_DIR, f"{slug}.jpg")
        thumb_path = os.path.join(THUMB_DIR, f"{slug}.webp")
        img.save(prev_path, format="JPEG", quality=92, optimize=True)
        img.save(thumb_path, format="WEBP", quality=88)

        embed_html = build_embed_html(item, pal_colors)
        embed_path = os.path.join(EMBEDS_DIR, f"{slug}.html")
        with open(embed_path, "w", encoding="utf-8") as f:
            f.write(embed_html)

        lib_entry = {
            "id": slug,
            "name": item["name"],
            "kind": "Generator",
            "tags": item["tags"],
            "description": item["description"],
            "price": 0,
            "domain": "pixel",
            "category": "Pixel",
            "params": len(field_obj["device"]["params"]),
            "file": f"assets/library/pixel/{slug}.field",
            "preview": f"assets/library/previews/{slug}.jpg",
            "bytes": os.path.getsize(field_path),
        }
        if slug in lib_by_id:
            lib_data["items"][lib_by_id[slug]] = lib_entry
        else:
            lib_data["items"].append(lib_entry)
            lib_by_id[slug] = len(lib_data["items"]) - 1

        emb_entry = {
            "slug": slug,
            "title": item["name"],
            "description": item["description"],
        }
        if slug in emb_by_slug:
            emb_data["items"][emb_by_slug[slug]] = emb_entry
        else:
            emb_data["items"].append(emb_entry)
            emb_by_slug[slug] = len(emb_data["items"]) - 1

        print(f"Generated {slug} ({pid}) -> {os.path.getsize(prev_path)}B jpg, {os.path.getsize(thumb_path)}B webp")

    lib_data["count"] = len(lib_data["items"])
    with open(LIB_JSON, "w", encoding="utf-8") as f:
        json.dump(lib_data, f, indent=2, ensure_ascii=False)
        f.write("\n")
    with open(EMBEDS_JSON, "w", encoding="utf-8") as f:
        json.dump(emb_data, f, indent=2, ensure_ascii=False)
        f.write("\n")
    print(f"Updated index.json ({lib_data['count']} items) and embeds.json ({len(emb_data['items'])} items)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
