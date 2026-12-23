#!/usr/bin/env python3
"""Generate batch 3 of original Infinite library patches & audio-reactive WebGL embeds.

Pulls exact hex palettes from Creative Studio via creative_studio_bridge, uses
looping animations strictly as motion/mood references (never publishing video files),
writes valid .field files, renders matching 720x450 .jpg previews and .webp thumbs,
writes WebGL ES 1.00 embed HTML, and registers items idempotently in index.json and
embeds.json.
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


def render_cobalt_kite_drift(pal):
    # cobalt-yolk: #4334DE #F8DC61 #F2393B #F6EAD2 #140F15
    c_sky, c_yolk, c_red, c_cream, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.3
    bass, mid = 0.58, 0.54
    col = mix(c_sky * 0.85, c_sky, np.clip(v * 1.15, 0.0, 1.0))

    # Soft cream cloud puffs drifting behind
    for i, (cx, cy, rx, ry) in enumerate([
        (-0.46, 0.16, 0.24, 0.075),
        (-0.34, 0.20, 0.15, 0.065),
        (0.45, -0.22, 0.28, 0.085),
        (0.32, -0.18, 0.16, 0.065),
    ]):
        dx = (px - (cx + 0.04 * np.sin(t * 0.6 + i))) / rx
        dy = (py - cy) / ry
        cloud = smoothstep(1.05, 0.72, np.hypot(dx, dy))
        col = mix(col, c_cream, cloud * 0.85)

    # Swaying kite string and ribbon tail
    kx = 0.03 * np.sin(t * 1.1)
    ky = 0.06 + 0.02 * np.cos(t * 1.4)
    tail_t = np.clip((ky - 0.16 - py) / 0.36, 0.0, 1.0)
    tail_x = kx + 0.075 * np.sin(tail_t * 7.5 - t * 2.4) * tail_t
    in_tail = (py < ky - 0.15) & (py > ky - 0.52)
    tail_d = np.abs(px - tail_x)
    col = mix(col, c_ink, np.where(in_tail, smoothstep(0.009, 0.004, tail_d), 0.0))

    # Small bows tied along the tail
    for b in range(4):
        bt = 0.22 + b * 0.22
        bx = kx + 0.075 * np.sin(bt * 7.5 - t * 2.4) * bt
        by = ky - 0.16 - bt * 0.36
        bd = np.hypot(px - bx, (py - by) * 1.8)
        bow = smoothstep(0.030, 0.018, bd)
        col = mix(col, c_yolk if b % 2 == 0 else c_red, bow)

    # Rotated diamond kite body
    ang = 0.18 * np.sin(t * 1.0)
    ca, sa = np.cos(ang), np.sin(ang)
    qx = (px - kx) * ca + (py - ky) * sa
    qy = -(px - kx) * sa + (py - ky) * ca
    scale = 1.0 + 0.05 * bass
    diamond = (np.abs(qx) / (0.20 * scale)) + (np.abs(qy) / (0.26 * scale))
    mask = smoothstep(1.02, 0.96, diamond)
    col_kite = np.where(((qx * qy) > 0.0)[..., None], c_yolk, c_red)
    col = mix(col, col_kite, mask)

    # Crisp dark ink border & cross spars
    border = smoothstep(0.05, 0.01, np.abs(diamond - 0.98)) * mask
    spar_v = smoothstep(0.008, 0.003, np.abs(qx)) * mask
    spar_h = smoothstep(0.008, 0.003, np.abs(qy)) * mask
    col = mix(col, c_ink, np.clip(border + spar_v + spar_h, 0.0, 1.0) * 0.92)
    return np.clip(col, 0.0, 1.0)


def render_two_ink_dot_print(pal):
    # riso-pop: #F6EAD2 #F2393B #2733D1 #1ECCB9 #F1DE21 #1D1216
    c_paper, c_red, c_blue, c_teal, c_yel, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:6]]
    u, v, px, py, _ = make_grid()
    t = 1.5
    bass, mid = 0.60, 0.52
    col = np.broadcast_to(c_paper, (H, W, 3)).copy()

    # Subtle paper grain
    grain = (np.sin(px * 310.0) * np.cos(py * 290.0)) * 0.015
    col = np.clip(col + grain[..., None], 0.0, 1.0)

    def dot_layer(ox, oy, freq, phase_t, color, strength, rot=0.0):
        ca, sa = np.cos(rot), np.sin(rot)
        rx = (px - ox) * ca + (py - oy) * sa
        ry = -(px - ox) * sa + (py - oy) * ca
        gx = (rx * freq) % 1.0 - 0.5
        gy = (ry * freq) % 1.0 - 0.5
        wave = 0.5 + 0.5 * np.sin(np.hypot(rx, ry) * 7.5 - phase_t)
        rad = 0.10 + 0.34 * wave
        d = np.hypot(gx, gy)
        return smoothstep(rad + 0.06, rad - 0.05, d) * strength

    d_teal = dot_layer(0.025, -0.020, 11.5, t * 1.4, c_teal, 0.72, 0.25)
    d_blue = dot_layer(-0.022, 0.018, 12.0, t * 1.7 + 1.2, c_blue, 0.80, -0.18)
    d_red = dot_layer(0.012, 0.010, 10.5, t * 1.2 + 2.4, c_red, 0.82, 0.42)

    col = mix(col, c_teal, d_teal)
    col = mix(col, c_blue, d_blue * (0.72 + 0.18 * mid))
    col = mix(col, c_red, d_red * (0.74 + 0.18 * bass))

    # Central yellow sun-disc accent with dark ink ring
    r = np.hypot(px, py)
    disc = smoothstep(0.175, 0.160, r)
    col = mix(col, c_yel, disc * 0.92)
    ring = smoothstep(0.016, 0.006, np.abs(r - 0.205))
    col = mix(col, c_ink, ring * 0.82)
    return np.clip(col, 0.0, 1.0)


def render_night_ink_fan(pal):
    # khatam-night-ink: #140F16 #FF2E88 #12C6BE #FFD21F #F6F0E2
    c_bg, c_pink, c_teal, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.8
    bass, mid, high = 0.60, 0.56, 0.50
    col = np.broadcast_to(c_bg, (H, W, 3)).copy()

    # Fan pivot near bottom center
    fx, fy = px, py + 0.30
    r = np.hypot(fx, fy)
    ang = np.arctan2(fx, fy)  # 0 is straight up

    spread = 0.98 + 0.16 * np.sin(t * 1.1) + 0.08 * bass
    in_fan = (np.abs(ang) < spread) & (r > 0.14) & (r < 0.66)
    rib_idx = np.floor((ang + spread) / (2.0 * spread) * 11.0)
    rib_frac = ((ang + spread) / (2.0 * spread) * 11.0) % 1.0

    # Alternating paper pleat shades
    pleat = np.where(((rib_idx % 3) == 0)[..., None], c_pink, np.where(((rib_idx % 3) == 1)[..., None], c_teal, c_gold))
    shade = 0.72 + 0.28 * np.sin(rib_frac * np.pi)
    fan_col = pleat * shade[..., None]

    # Outer cream trim and inner gold arc
    trim = smoothstep(0.032, 0.014, np.abs(r - 0.625))
    inner_arc = smoothstep(0.018, 0.008, np.abs(r - 0.34))
    fan_col = mix(fan_col, c_cream, trim * 0.95)
    fan_col = mix(fan_col, c_bg, inner_arc * 0.55)

    # Rib crease lines
    crease = smoothstep(0.06, 0.01, np.minimum(rib_frac, 1.0 - rib_frac))
    fan_col = mix(fan_col, c_bg, crease * 0.65)

    fan_mask = smoothstep(spread + 0.02, spread - 0.02, np.abs(ang)) * smoothstep(0.13, 0.15, r) * smoothstep(0.67, 0.65, r)
    col = mix(col, fan_col, fan_mask)

    # Subtle glowing halo behind fan
    glow = np.exp(-np.abs(r - 0.64) * 9.0) * smoothstep(spread + 0.15, spread - 0.05, np.abs(ang))
    col = np.clip(col + c_pink * (glow * (0.28 + 0.12 * high))[..., None], 0.0, 1.0)

    # Pivot pin
    pin = smoothstep(0.055, 0.040, r)
    col = mix(col, c_gold, pin)
    col = mix(col, c_cream, smoothstep(0.024, 0.014, r))
    return np.clip(col, 0.0, 1.0)


def render_violet_bubble_float(pal):
    # violet-orb: #090410 #361D6A #D15B8A #A1BA6D #F9F8F5
    c_bg, c_deep, c_pink, c_sage, c_white = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.6
    bass, mid = 0.58, 0.54
    col = mix(c_bg, c_deep, np.clip(v * 0.95 + 0.1 * np.sin(px * 3.0 + t * 0.5), 0.0, 1.0))

    bubbles = [
        (-0.34, 0.10, 0.155, 0.0, c_pink),
        (0.04, -0.02, 0.215, 1.3, c_sage),
        (0.42, 0.18, 0.125, 2.5, c_pink),
        (-0.56, -0.18, 0.095, 3.8, c_sage),
        (0.28, -0.26, 0.110, 4.9, c_white),
        (-0.14, 0.28, 0.088, 5.7, c_pink),
    ]
    for bx, by, br, ph, tint in bubbles:
        cx = bx + 0.03 * np.sin(t * 0.8 + ph)
        cy = by + 0.025 * np.cos(t * 1.1 + ph)
        rad = br * (1.0 + 0.04 * np.sin(t * 1.5 + ph) * bass)
        d = np.hypot(px - cx, py - cy)
        inside = smoothstep(rad + 0.008, rad - 0.006, d)
        rim = smoothstep(0.28, 0.98, d / rad) * inside
        col = mix(col, tint, rim * 0.62)
        col = mix(col, c_deep * 1.25, inside * 0.22)
        # Soft glossy highlight
        hd = np.hypot(px - (cx - rad * 0.34), py - (cy + rad * 0.34))
        spec = smoothstep(rad * 0.26, rad * 0.05, hd)
        col = mix(col, c_white, spec * (0.85 + 0.12 * mid))
    return np.clip(col, 0.0, 1.0)


def render_brick_arch_sun(pal):
    # khatam-olive-brick: #563E2C #71673D #D74236 #835CC6 #F3EAD0
    c_brown, c_olive, c_brick, c_plum, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.4
    bass, mid = 0.56, 0.50
    col = np.broadcast_to(c_brown, (H, W, 3)).copy()

    # Nested doorway arches
    for rad, clr in [(0.62, c_olive), (0.48, c_brick), (0.35, c_plum)]:
        d_top = np.hypot(px, py - 0.02)
        in_arch = np.where(py > 0.02, smoothstep(rad + 0.01, rad - 0.01, d_top),
                           smoothstep(rad + 0.01, rad - 0.01, np.abs(px)))
        col = mix(col, clr, in_arch)

    # Cream inner sky inside smallest arch
    d_inner = np.hypot(px, py - 0.02)
    inner_mask = np.where(py > 0.02, smoothstep(0.24, 0.225, d_inner),
                          smoothstep(0.24, 0.225, np.abs(px)))
    sun_y = 0.04 + 0.03 * np.sin(t * 0.9)
    sun = smoothstep(0.115 * (1.0 + 0.06 * bass), 0.102, np.hypot(px, py - sun_y))
    sky_col = mix(c_brick * 0.9, c_cream * 0.92, np.clip((py + 0.3) * 1.4, 0.0, 1.0))
    sky_col = mix(sky_col, c_cream, sun)

    # Gentle horizontal water stripes below horizon
    water = py < -0.14
    stripe = smoothstep(0.15, 0.65, np.sin((py + 0.14) * 95.0 - t * 2.2) * 0.5 + 0.5)
    sky_col = np.where(water[..., None], mix(c_brown, c_cream, stripe * (0.42 + 0.15 * mid)), sky_col)
    col = mix(col, sky_col, inner_mask)
    return np.clip(col, 0.0, 1.0)


def render_sky_stripe_weave(pal):
    # crosswalk: #9D24E3 #DD2841 #38B8E8 #E3B57D #FFFFFF #222333
    c_purple, c_red, c_sky, c_sand, c_white, c_dark = [vec3_arr(hex_rgb(x)) for x in pal[:6]]
    u, v, px, py, _ = make_grid()
    t = 1.7
    bass, mid = 0.58, 0.55
    col = np.broadcast_to(c_dark, (H, W, 3)).copy()

    d1 = (px + py) * 5.2 + t * 0.35
    d2 = (px - py) * 5.2 - t * 0.35
    b1 = np.abs((d1 % 1.0) - 0.5)
    b2 = np.abs((d2 % 1.0) - 0.5)
    idx1 = np.floor(d1) % 3.0
    idx2 = np.floor(d2) % 3.0

    w1 = 0.24 + 0.04 * bass
    w2 = 0.24 + 0.04 * mid
    m1 = smoothstep(w1 + 0.03, w1 - 0.02, b1)
    m2 = smoothstep(w2 + 0.03, w2 - 0.02, b2)

    col1 = np.where((idx1 == 0)[..., None], c_purple, np.where((idx1 == 1)[..., None], c_sky, c_sand))
    col2 = np.where((idx2 == 0)[..., None], c_red, np.where((idx2 == 1)[..., None], c_white, c_sky))

    # Over-under weave pattern
    over = ((np.floor(d1) + np.floor(d2)) % 2.0) < 0.5
    col = mix(col, col1, np.where(over, m1, 0.0))
    col = mix(col, col2, np.where(over, m2 * (1.0 - m1), m2))
    col = mix(col, col1, np.where(~over, m1 * (1.0 - m2), 0.0))

    # Soft shadow at crossings
    cross = m1 * m2
    col = mix(col, c_dark, cross * 0.20)
    return np.clip(col, 0.0, 1.0)


ITEMS = [
    {
        "slug": "cobalt-kite-drift",
        "name": "Cobalt Kite Drift",
        "palette": "cobalt-yolk",
        "reference_loop": "taste-floating-prism-splits-one-beam-int",
        "tags": ["sky", "kite", "paper", "bright", "motion"],
        "description": "A swaying paper kite with bold cobalt, yellow, and red panels drifting past cream clouds to the beat, coloured with the Creative Studio cobalt-yolk palette.",
        "renderer": render_cobalt_kite_drift,
        "field_code": """// Cobalt Kite Drift — inspired by Creative Studio cobalt-yolk palette
param float speed = 1.0 [0.1..4.0];
param float scale = 1.0 [0.6..1.8];
vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float ang = 0.18 * sin(t * speed);
vec2 k = vec2(p.x - 0.03 * sin(t * 1.1 * speed), p.y - 0.06 - 0.02 * cos(t * 1.4 * speed));
vec2 q = vec2(k.x * cos(ang) + k.y * sin(ang), -k.x * sin(ang) + k.y * cos(ang));
float dm = abs(q.x) / (0.20 * scale) + abs(q.y) / (0.26 * scale);
float mask = smoothstep(1.02, 0.96, dm);
vec3 kite = (q.x * q.y > 0.0) ? vec3(0.973, 0.863, 0.380) : vec3(0.949, 0.224, 0.231);
vec3 sky = mix(vec3(0.224, 0.173, 0.741), vec3(0.263, 0.204, 0.871), clamp(uv.y * 1.15, 0.0, 1.0));
out = vec4(mix(sky, kite, mask), 1.0);""",
        "glsl_body": """        vec3 cSky = {c0};
        vec3 cYolk = {c1};
        vec3 cRed = {c2};
        vec3 cCream = {c3};
        vec3 cInk = {c4};
        col = mix(cSky * 0.85, cSky, clamp(uv.y * 1.15, 0.0, 1.0));
        float cl = 0.0;
        cl = max(cl, smoothstep(1.05, 0.72, length((p - vec2(-0.46 + 0.04 * sin(t * 0.6), 0.16)) / vec2(0.24, 0.075))));
        cl = max(cl, smoothstep(1.05, 0.72, length((p - vec2(-0.34 + 0.04 * sin(t * 0.6 + 1.0), 0.20)) / vec2(0.15, 0.065))));
        cl = max(cl, smoothstep(1.05, 0.72, length((p - vec2(0.45 + 0.04 * sin(t * 0.6 + 2.0), -0.22)) / vec2(0.28, 0.085))));
        cl = max(cl, smoothstep(1.05, 0.72, length((p - vec2(0.32 + 0.04 * sin(t * 0.6 + 3.0), -0.18)) / vec2(0.16, 0.065))));
        col = mix(col, cCream, cl * 0.85);
        float kx = 0.03 * sin(t * 1.1);
        float ky = 0.06 + 0.02 * cos(t * 1.4) + 0.02 * audio_mid;
        float tailT = clamp((ky - 0.16 - p.y) / 0.36, 0.0, 1.0);
        float tailX = kx + 0.075 * sin(tailT * 7.5 - t * 2.4) * tailT;
        if (p.y < ky - 0.15 && p.y > ky - 0.52) {
          col = mix(col, cInk, smoothstep(0.009, 0.004, abs(p.x - tailX)));
        }
        for (int i = 0; i < 4; i++) {
          float bt = 0.22 + float(i) * 0.22;
          float bx = kx + 0.075 * sin(bt * 7.5 - t * 2.4) * bt;
          float by = ky - 0.16 - bt * 0.36;
          float bd = length(vec2(p.x - bx, (p.y - by) * 1.8));
          vec3 bc = (mod(float(i), 2.0) < 0.5) ? cYolk : cRed;
          col = mix(col, bc, smoothstep(0.030, 0.018, bd));
        }
        float ang = 0.18 * sin(t * 1.0);
        vec2 kp = p - vec2(kx, ky);
        vec2 q = vec2(kp.x * cos(ang) + kp.y * sin(ang), -kp.x * sin(ang) + kp.y * cos(ang));
        float sc = 1.0 + 0.05 * audio_bass;
        float dm = abs(q.x) / (0.20 * sc) + abs(q.y) / (0.26 * sc);
        float mask = smoothstep(1.02, 0.96, dm);
        vec3 kcol = (q.x * q.y > 0.0) ? cYolk : cRed;
        col = mix(col, kcol, mask);
        float border = smoothstep(0.05, 0.01, abs(dm - 0.98)) * mask;
        float sv = smoothstep(0.008, 0.003, abs(q.x)) * mask;
        float sh = smoothstep(0.008, 0.003, abs(q.y)) * mask;
        col = mix(col, cInk, clamp(border + sv + sh, 0.0, 1.0) * 0.92);""",
    },
    {
        "slug": "two-ink-dot-print",
        "name": "Two-Ink Dot Print",
        "palette": "riso-pop",
        "reference_loop": "taste-cracked-vinyl-disc-spins-a-hypnoti",
        "tags": ["print", "dots", "paper", "retro", "colour"],
        "description": "Layered print dots slightly off-register in bold red, blue, and teal ink over warm cream paper, swelling softly with bass and mids using the Creative Studio riso-pop palette.",
        "renderer": render_two_ink_dot_print,
        "field_code": """// Two-Ink Dot Print — inspired by Creative Studio riso-pop palette
param float density = 12.0 [6.0..28.0];
param float speed = 1.2 [0.1..4.0];
vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec2 g = fract(p * density) - 0.5;
float wave = 0.5 + 0.5 * sin(length(p) * 7.5 - t * speed);
float dotM = smoothstep(0.14 + 0.30 * wave, 0.06 + 0.24 * wave, length(g));
vec3 paper = vec3(0.965, 0.918, 0.824);
vec3 ink = vec3(0.949, 0.224, 0.231);
out = vec4(mix(paper, ink, dotM * 0.85), 1.0);""",
        "glsl_body": """        vec3 cPaper = {c0};
        vec3 cRed = {c1};
        vec3 cBlue = {c2};
        vec3 cTeal = {c3};
        vec3 cYel = {c4};
        vec3 cInk = {c5};
        col = cPaper + sin(p.x * 310.0) * cos(p.y * 290.0) * 0.015;
        float ca, sa, wave, rad, dm;
        vec2 rp, gp;
        ca = cos(0.25); sa = sin(0.25);
        rp = vec2((p.x - 0.025) * ca + (p.y + 0.020) * sa, -(p.x - 0.025) * sa + (p.y + 0.020) * ca);
        gp = fract(rp * 11.5) - 0.5;
        wave = 0.5 + 0.5 * sin(length(rp) * 7.5 - t * 1.4);
        rad = 0.10 + 0.34 * wave;
        dm = smoothstep(rad + 0.06, rad - 0.05, length(gp)) * 0.72;
        col = mix(col, cTeal, dm);
        ca = cos(-0.18); sa = sin(-0.18);
        rp = vec2((p.x + 0.022) * ca + (p.y - 0.018) * sa, -(p.x + 0.022) * sa + (p.y - 0.018) * ca);
        gp = fract(rp * 12.0) - 0.5;
        wave = 0.5 + 0.5 * sin(length(rp) * 7.5 - t * 1.7 - 1.2);
        rad = 0.10 + 0.34 * wave;
        dm = smoothstep(rad + 0.06, rad - 0.05, length(gp)) * (0.72 + 0.18 * audio_mid);
        col = mix(col, cBlue, dm);
        ca = cos(0.42); sa = sin(0.42);
        rp = vec2((p.x - 0.012) * ca + (p.y - 0.010) * sa, -(p.x - 0.012) * sa + (p.y - 0.010) * ca);
        gp = fract(rp * 10.5) - 0.5;
        wave = 0.5 + 0.5 * sin(length(rp) * 7.5 - t * 1.2 - 2.4);
        rad = 0.10 + 0.34 * wave;
        dm = smoothstep(rad + 0.06, rad - 0.05, length(gp)) * (0.74 + 0.18 * audio_bass);
        col = mix(col, cRed, dm);
        float r = length(p);
        col = mix(col, cYel, smoothstep(0.175, 0.160, r) * 0.92);
        col = mix(col, cInk, smoothstep(0.016, 0.006, abs(r - 0.205)) * 0.82);""",
    },
    {
        "slug": "night-ink-fan",
        "name": "Night Ink Fan",
        "palette": "khatam-night-ink",
        "reference_loop": "snap-2026-12-19-alpha-chrome-ring-n",
        "tags": ["fan", "night", "ink", "glow", "pattern"],
        "description": "A folding paper fan of bright magenta, teal, and gold pleats opening and swaying across deep night ink, coloured with the Creative Studio khatam-night-ink palette.",
        "renderer": render_night_ink_fan,
        "field_code": """// Night Ink Fan — inspired by Creative Studio khatam-night-ink palette
param float ribs = 11.0 [5.0..21.0];
param float speed = 1.1 [0.1..4.0];
vec2 f = vec2((uv.x - 0.5) * aspect, uv.y - 0.2);
float r = length(f);
float ang = atan(f.x, f.y);
float spread = 0.98 + 0.16 * sin(t * speed);
float idx = floor((ang + spread) / (2.0 * spread) * ribs);
float m = smoothstep(spread + 0.02, spread - 0.02, abs(ang)) * smoothstep(0.13, 0.15, r) * smoothstep(0.67, 0.65, r);
vec3 pleat = (mod(idx, 2.0) < 0.5) ? vec3(1.0, 0.18, 0.533) : vec3(0.071, 0.776, 0.745);
out = vec4(mix(vec3(0.078, 0.059, 0.086), pleat, m), 1.0);""",
        "glsl_body": """        vec3 cBg = {c0};
        vec3 cPink = {c1};
        vec3 cTeal = {c2};
        vec3 cGold = {c3};
        vec3 cCream = {c4};
        col = cBg;
        vec2 f = vec2(p.x, p.y + 0.30);
        float r = length(f);
        float ang = atan(f.x, f.y);
        float spread = 0.98 + 0.16 * sin(t * 1.1) + 0.08 * audio_bass;
        float pos = (ang + spread) / (2.0 * spread) * 11.0;
        float ribIdx = mod(floor(pos), 3.0);
        float ribFrac = fract(pos);
        vec3 pleat = (ribIdx < 0.5) ? cPink : ((ribIdx < 1.5) ? cTeal : cGold);
        float shade = 0.72 + 0.28 * sin(ribFrac * 3.14159);
        vec3 fanCol = pleat * shade;
        fanCol = mix(fanCol, cCream, smoothstep(0.032, 0.014, abs(r - 0.625)) * 0.95);
        fanCol = mix(fanCol, cBg, smoothstep(0.018, 0.008, abs(r - 0.34)) * 0.55);
        float crease = smoothstep(0.06, 0.01, min(ribFrac, 1.0 - ribFrac));
        fanCol = mix(fanCol, cBg, crease * 0.65);
        float fanMask = smoothstep(spread + 0.02, spread - 0.02, abs(ang)) * smoothstep(0.13, 0.15, r) * smoothstep(0.67, 0.65, r);
        col = mix(col, fanCol, fanMask);
        float glow = exp(-abs(r - 0.64) * 9.0) * smoothstep(spread + 0.15, spread - 0.05, abs(ang));
        col += cPink * glow * (0.28 + 0.12 * audio_high);
        col = mix(col, cGold, smoothstep(0.055, 0.040, r));
        col = mix(col, cCream, smoothstep(0.024, 0.014, r));""",
    },
    {
        "slug": "violet-bubble-float",
        "name": "Violet Bubble Float",
        "palette": "violet-orb",
        "reference_loop": "snap-2026-12-19-alpha-bubble-chord-n",
        "tags": ["bubbles", "violet", "calm", "soft", "glow"],
        "description": "Soft glowing bubbles rising through deep violet water, catching pink, sage, and warm white rim light as they wobble gently with the music using the Creative Studio violet-orb palette.",
        "renderer": render_violet_bubble_float,
        "field_code": """// Violet Bubble Float — inspired by Creative Studio violet-orb palette
param float speed = 0.9 [0.1..3.0];
param float wobble = 0.04 [0.0..0.15];
vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 bg = mix(vec3(0.035, 0.016, 0.063), vec3(0.212, 0.114, 0.416), clamp(uv.y, 0.0, 1.0));
float r = 0.21 * (1.0 + wobble * sin(t * speed));
float d = length(p - vec2(0.04 * sin(t * 0.7), 0.03 * cos(t * 0.9)));
float rim = smoothstep(0.28, 0.98, d / r) * smoothstep(r + 0.01, r - 0.01, d);
out = vec4(mix(bg, vec3(0.820, 0.357, 0.541), rim * 0.72), 1.0);""",
        "glsl_body": """        vec3 cBg = {c0};
        vec3 cDeep = {c1};
        vec3 cPink = {c2};
        vec3 cSage = {c3};
        vec3 cWhite = {c4};
        col = mix(cBg, cDeep, clamp(uv.y * 0.95 + 0.1 * sin(p.x * 3.0 + t * 0.5), 0.0, 1.0));
        vec2 c;
        float rad, d, inside, rim, spec;
        c = vec2(-0.34 + 0.03 * sin(t * 0.8), 0.10 + 0.025 * cos(t * 1.1));
        rad = 0.155 * (1.0 + 0.04 * sin(t * 1.5) * audio_bass);
        d = length(p - c); inside = smoothstep(rad + 0.008, rad - 0.006, d); rim = smoothstep(0.28, 0.98, d / rad) * inside;
        col = mix(col, cPink, rim * 0.62); col = mix(col, cDeep * 1.25, inside * 0.22);
        spec = smoothstep(rad * 0.26, rad * 0.05, length(p - (c + vec2(-rad * 0.34, rad * 0.34))));
        col = mix(col, cWhite, spec * (0.85 + 0.12 * audio_mid));
        c = vec2(0.04 + 0.03 * sin(t * 0.8 + 1.3), -0.02 + 0.025 * cos(t * 1.1 + 1.3));
        rad = 0.215 * (1.0 + 0.04 * sin(t * 1.5 + 1.3) * audio_bass);
        d = length(p - c); inside = smoothstep(rad + 0.008, rad - 0.006, d); rim = smoothstep(0.28, 0.98, d / rad) * inside;
        col = mix(col, cSage, rim * 0.62); col = mix(col, cDeep * 1.25, inside * 0.22);
        spec = smoothstep(rad * 0.26, rad * 0.05, length(p - (c + vec2(-rad * 0.34, rad * 0.34))));
        col = mix(col, cWhite, spec * (0.85 + 0.12 * audio_mid));
        c = vec2(0.42 + 0.03 * sin(t * 0.8 + 2.5), 0.18 + 0.025 * cos(t * 1.1 + 2.5));
        rad = 0.125 * (1.0 + 0.04 * sin(t * 1.5 + 2.5) * audio_bass);
        d = length(p - c); inside = smoothstep(rad + 0.008, rad - 0.006, d); rim = smoothstep(0.28, 0.98, d / rad) * inside;
        col = mix(col, cPink, rim * 0.62); col = mix(col, cDeep * 1.25, inside * 0.22);
        spec = smoothstep(rad * 0.26, rad * 0.05, length(p - (c + vec2(-rad * 0.34, rad * 0.34))));
        col = mix(col, cWhite, spec * (0.85 + 0.12 * audio_mid));
        c = vec2(-0.56 + 0.03 * sin(t * 0.8 + 3.8), -0.18 + 0.025 * cos(t * 1.1 + 3.8));
        rad = 0.095 * (1.0 + 0.04 * sin(t * 1.5 + 3.8) * audio_bass);
        d = length(p - c); inside = smoothstep(rad + 0.008, rad - 0.006, d); rim = smoothstep(0.28, 0.98, d / rad) * inside;
        col = mix(col, cSage, rim * 0.62); col = mix(col, cDeep * 1.25, inside * 0.22);
        spec = smoothstep(rad * 0.26, rad * 0.05, length(p - (c + vec2(-rad * 0.34, rad * 0.34))));
        col = mix(col, cWhite, spec * (0.85 + 0.12 * audio_mid));
        c = vec2(0.28 + 0.03 * sin(t * 0.8 + 4.9), -0.26 + 0.025 * cos(t * 1.1 + 4.9));
        rad = 0.110 * (1.0 + 0.04 * sin(t * 1.5 + 4.9) * audio_bass);
        d = length(p - c); inside = smoothstep(rad + 0.008, rad - 0.006, d); rim = smoothstep(0.28, 0.98, d / rad) * inside;
        col = mix(col, cWhite, rim * 0.55); col = mix(col, cDeep * 1.25, inside * 0.22);
        spec = smoothstep(rad * 0.26, rad * 0.05, length(p - (c + vec2(-rad * 0.34, rad * 0.34))));
        col = mix(col, cWhite, spec * (0.85 + 0.12 * audio_mid));
        c = vec2(-0.14 + 0.03 * sin(t * 0.8 + 5.7), 0.28 + 0.025 * cos(t * 1.1 + 5.7));
        rad = 0.088 * (1.0 + 0.04 * sin(t * 1.5 + 5.7) * audio_bass);
        d = length(p - c); inside = smoothstep(rad + 0.008, rad - 0.006, d); rim = smoothstep(0.28, 0.98, d / rad) * inside;
        col = mix(col, cPink, rim * 0.62); col = mix(col, cDeep * 1.25, inside * 0.22);
        spec = smoothstep(rad * 0.26, rad * 0.05, length(p - (c + vec2(-rad * 0.34, rad * 0.34))));
        col = mix(col, cWhite, spec * (0.85 + 0.12 * audio_mid));""",
    },
    {
        "slug": "brick-arch-sun",
        "name": "Brick Arch Sun",
        "palette": "khatam-olive-brick",
        "reference_loop": "snap-2026-12-19-alpha-ember-flame-n",
        "tags": ["arch", "sun", "warm", "water", "calm"],
        "description": "Layered olive, brick, and plum doorway arches framing a warm cream sun over gentle horizontal water stripes, using the Creative Studio khatam-olive-brick palette.",
        "renderer": render_brick_arch_sun,
        "field_code": """// Brick Arch Sun — inspired by Creative Studio khatam-olive-brick palette
param float speed = 0.9 [0.1..3.0];
param float ripples = 95.0 [20.0..180.0];
vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float d = (p.y > 0.02) ? length(vec2(p.x, p.y - 0.02)) : abs(p.x);
vec3 col = vec3(0.337, 0.243, 0.173);
col = mix(col, vec3(0.443, 0.404, 0.239), smoothstep(0.63, 0.61, d));
col = mix(col, vec3(0.843, 0.259, 0.212), smoothstep(0.49, 0.47, d));
col = mix(col, vec3(0.514, 0.361, 0.776), smoothstep(0.36, 0.34, d));
float inner = smoothstep(0.24, 0.225, d);
float sun = smoothstep(0.115, 0.102, length(p - vec2(0.0, 0.04 + 0.03 * sin(t * speed))));
out = vec4(mix(col, mix(vec3(0.75, 0.23, 0.19), vec3(0.953, 0.918, 0.816), sun), inner), 1.0);""",
        "glsl_body": """        vec3 cBrown = {c0};
        vec3 cOlive = {c1};
        vec3 cBrick = {c2};
        vec3 cPlum = {c3};
        vec3 cCream = {c4};
        col = cBrown;
        float dArch = (p.y > 0.02) ? length(vec2(p.x, p.y - 0.02)) : abs(p.x);
        col = mix(col, cOlive, smoothstep(0.63, 0.61, dArch));
        col = mix(col, cBrick, smoothstep(0.49, 0.47, dArch));
        col = mix(col, cPlum, smoothstep(0.36, 0.34, dArch));
        float innerMask = smoothstep(0.24, 0.225, dArch);
        float sunY = 0.04 + 0.03 * sin(t * 0.9);
        float sun = smoothstep(0.115 * (1.0 + 0.06 * audio_bass), 0.102, length(p - vec2(0.0, sunY)));
        vec3 skyCol = mix(cBrick * 0.9, cCream * 0.92, clamp((p.y + 0.3) * 1.4, 0.0, 1.0));
        skyCol = mix(skyCol, cCream, sun);
        if (p.y < -0.14) {
          float st = smoothstep(0.15, 0.65, sin((p.y + 0.14) * 95.0 - t * 2.2) * 0.5 + 0.5);
          skyCol = mix(cBrown, cCream, st * (0.42 + 0.15 * audio_mid));
        }
        col = mix(col, skyCol, innerMask);""",
    },
    {
        "slug": "sky-stripe-weave",
        "name": "Sky Stripe Weave",
        "palette": "crosswalk",
        "reference_loop": "taste-thermal-metronome-beats-out-concen",
        "tags": ["weave", "stripes", "ribbon", "bright", "motion"],
        "description": "Diagonal woven ribbons in purple, red, sky blue, and warm sand sliding smoothly over dark ink to the rhythm, coloured with the Creative Studio crosswalk palette.",
        "renderer": render_sky_stripe_weave,
        "field_code": """// Sky Stripe Weave — inspired by Creative Studio crosswalk palette
param float density = 5.2 [2.0..12.0];
param float speed = 0.35 [0.05..2.0];
vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float d1 = (p.x + p.y) * density + t * speed;
float d2 = (p.x - p.y) * density - t * speed;
float m1 = smoothstep(0.27, 0.22, abs(fract(d1) - 0.5));
float m2 = smoothstep(0.27, 0.22, abs(fract(d2) - 0.5));
vec3 bg = vec3(0.133, 0.137, 0.200);
vec3 c1 = vec3(0.616, 0.141, 0.890);
vec3 c2 = vec3(0.220, 0.722, 0.910);
out = vec4(mix(mix(bg, c1, m1), c2, m2 * (1.0 - 0.5 * m1)), 1.0);""",
        "glsl_body": """        vec3 cPurple = {c0};
        vec3 cRed = {c1};
        vec3 cSky = {c2};
        vec3 cSand = {c3};
        vec3 cWhite = {c4};
        vec3 cDark = {c5};
        col = cDark;
        float d1 = (p.x + p.y) * 5.2 + t * 0.35;
        float d2 = (p.x - p.y) * 5.2 - t * 0.35;
        float b1 = abs(fract(d1) - 0.5);
        float b2 = abs(fract(d2) - 0.5);
        float idx1 = mod(floor(d1), 3.0);
        float idx2 = mod(floor(d2), 3.0);
        float w1 = 0.24 + 0.04 * audio_bass;
        float w2 = 0.24 + 0.04 * audio_mid;
        float m1 = smoothstep(w1 + 0.03, w1 - 0.02, b1);
        float m2 = smoothstep(w2 + 0.03, w2 - 0.02, b2);
        vec3 col1 = (idx1 < 0.5) ? cPurple : ((idx1 < 1.5) ? cSky : cSand);
        vec3 col2 = (idx2 < 0.5) ? cRed : ((idx2 < 1.5) ? cWhite : cSky);
        float over = mod(floor(d1) + floor(d2), 2.0);
        if (over < 0.5) {
          col = mix(col, col1, m1);
          col = mix(col, col2, m2 * (1.0 - m1));
        } else {
          col = mix(col, col2, m2);
          col = mix(col, col1, m1 * (1.0 - m2));
        }
        col = mix(col, cDark, m1 * m2 * 0.20);""",
    },
]


def build_embed_html(item: dict, pal_colors: list[str]) -> str:
    body = item["glsl_body"]
    for i, hx in enumerate(pal_colors):
        body = body.replace(f"{{c{i}}}", csb.hex_to_glsl_vec3(hx))
    title = item["name"]
    desc = item["description"]
    slug = item["slug"]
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
