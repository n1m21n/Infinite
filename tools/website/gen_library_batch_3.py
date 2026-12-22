#!/usr/bin/env python3
"""Generate batch 3 of original Infinite library patches & audio-reactive WebGL embeds.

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


def render_lotus_water_bloom(pal):
    # plum-butter: #F6E27A #4B1D3F #E74562 #4B1D3F
    c_butter, c_plum, c_rose = [vec3_arr(hex_rgb(x)) for x in pal[:3]]
    u, v, px, py, _ = make_grid()
    t = 1.8
    bass, mid, high = 0.62, 0.54, 0.58

    r = np.hypot(px, py)
    ang = np.arctan2(py, px)

    # Warm butter pond backdrop with gentle vignette
    col = mix(c_butter, c_butter * 0.88 + c_rose * 0.12, np.clip(r * 1.15, 0.0, 1.0))

    # Expanding calm water rings
    ring_phase = r * 28.0 - t * 1.4 - 0.25 * np.sin(ang * 3.0 + t * 0.6)
    rings = np.power(np.maximum(0.0, np.cos(ring_phase)), 6.0)
    ring_mask = smoothstep(0.16, 0.42, r) * (1.0 - smoothstep(0.68, 1.05, r))
    col = mix(col, c_plum, rings * ring_mask * (0.24 + 0.12 * mid))

    # Subtle curved leaf shadow beneath the lotus
    leaf_wave = 0.34 + 0.025 * np.cos(ang * 5.0 - t * 0.25)
    leaf_cut = smoothstep(0.04, 0.22, np.abs(ang - 0.65))
    leaf_fill = smoothstep(leaf_wave + 0.01, leaf_wave - 0.01, r) * leaf_cut
    col = mix(col, c_plum * 0.72 + c_butter * 0.28, leaf_fill * 0.28)

    # Layered lotus petals breathing open and closed
    for i in range(4):
        fi = float(i)
        count = 8.0 + (i % 2) * 2.0
        spin = fi * 0.38 + t * (0.14 - fi * 0.025) * (1.0 if i % 2 == 0 else -1.0)
        radius = 0.29 - fi * 0.055 + 0.018 * bass
        petal_shape = np.power(np.abs(np.cos((ang + spin) * count * 0.5)), 0.75)
        edge = radius * (0.62 + 0.38 * petal_shape)
        d = r - edge
        fill = smoothstep(0.009, -0.007, d)
        rim = np.exp(-np.abs(d) * 110.0)
        pcol = mix(c_plum, c_rose, fi / 3.0) if i % 2 == 0 else mix(c_rose, c_butter, 0.22 + fi * 0.12)
        col = mix(col, pcol, fill * (0.90 - fi * 0.06))
        col = mix(col, c_plum if i % 2 == 1 else c_butter, rim * (0.45 + 0.20 * high))

    # Warm glowing pollen heart
    core = np.exp(-r * r * 190.0)
    col = np.clip(mix(col, c_butter, core * (0.92 + 0.08 * high)), 0.0, 1.0)
    for k in range(10):
        fk = float(k)
        ka = fk * 0.628318 + t * 0.35
        kr = 0.052 + 0.008 * np.sin(t * 2.0 + fk)
        kd = np.hypot(px - np.cos(ka) * kr, py - np.sin(ka) * kr)
        dot = np.exp(-kd * kd * 9000.0)
        col = mix(col, c_plum, dot * 0.75)

    return col


def render_olive_loom_stripes(pal):
    # khatam-olive-brick: #563E2C #71673D #D74236 #835CC6 #F3EAD0
    c_umber, c_olive, c_brick, c_violet, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.5
    bass, mid, high = 0.60, 0.52, 0.56

    col = np.broadcast_to(c_umber, (H, W, 3)).copy()

    # Woven horizontal linen threads
    warp = 0.5 + 0.5 * np.sin(py * 190.0)
    weft = 0.5 + 0.5 * np.sin(px * 150.0)
    col = mix(col, c_olive, (0.20 + 0.14 * warp) * 0.65)
    col = mix(col, c_umber * 0.78, (1.0 - weft) * 0.18)

    # Interlocking braided loom ribbons
    for i in range(6):
        fi = float(i)
        y_base = (fi - 2.5) * 0.16
        phase = px * (5.2 + 0.35 * (i % 3)) + fi * 1.15 + t * (0.65 + 0.12 * mid) * (1.0 if i % 2 == 0 else -1.0)
        amp = 0.055 + 0.018 * bass
        curve = y_base + amp * np.sin(phase)
        d = np.abs(py - curve)
        half_w = 0.036 + 0.008 * np.cos(phase * 2.0)
        band = smoothstep(half_w + 0.006, half_w - 0.004, d)
        edge = np.exp(-np.abs(d - half_w) * 140.0)
        bcol = c_brick if i % 3 == 0 else (c_violet if i % 3 == 1 else c_olive)
        shade = 0.80 + 0.20 * np.cos(phase)
        col = mix(col, bcol * shade[..., None], band * 0.92)
        col = np.clip(col + c_cream * (edge * (0.38 + 0.24 * high))[..., None], 0.0, 1.0)

        # Cream stitch dashes down the ribbon center
        stitch_wave = np.sin(px * 52.0 + fi * 1.7 + t * 1.2)
        stitch = smoothstep(0.008, 0.002, d) * smoothstep(0.45, 0.65, stitch_wave)
        col = mix(col, c_cream, stitch * (0.78 + 0.18 * high))

    return np.clip(col, 0.0, 1.0)


def render_frost_harbour_lamp(pal):
    # pinjare-ice: #DEDFE6 #869CC5 #C83E57 #3A40BB #191619
    c_ice, c_steel, c_crimson, c_cobalt, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 2.1
    bass, mid, high = 0.58, 0.50, 0.55

    horizon = -0.04
    # Pale winter sky fading into steel-blue harbour fog
    sky_t = np.clip((py - horizon) / 0.55, 0.0, 1.0)
    col = mix(c_steel, c_ice, smoothstep(0.0, 0.85, sky_t))

    # Distant harbour mist banks
    fog1 = horizon + 0.14 + 0.04 * np.sin(px * 3.1 + t * 0.28) + 0.02 * np.cos(px * 6.4 - t * 0.18)
    col = mix(col, c_ice * 0.96 + c_steel * 0.04, smoothstep(fog1 + 0.08, fog1 - 0.06, py) * smoothstep(horizon - 0.02, horizon + 0.04, py) * 0.65)

    # Silhouette pier & lamp post
    lamp_x, lamp_y = 0.18, 0.19
    pier_mask = smoothstep(0.008, 0.0, py - (horizon + 0.03)) * smoothstep(horizon - 0.02, horizon, py) * smoothstep(0.02, 0.05, px + 0.05)
    col = mix(col, c_ink, pier_mask * 0.82)
    post_mask = smoothstep(0.009, 0.002, np.abs(px - lamp_x)) * smoothstep(horizon, horizon + 0.01, py) * smoothstep(lamp_y + 0.005, lamp_y - 0.005, py)
    col = mix(col, c_ink, post_mask * 0.92)

    # Harbour water below horizon
    water = smoothstep(horizon + 0.006, horizon - 0.006, py)
    w_depth = np.clip((horizon - py) / 0.48, 0.0, 1.0)
    w_col = mix(c_steel, c_cobalt, np.power(w_depth, 0.85) * 0.72)
    ripple = np.sin(py * 130.0 + px * 7.0 + t * 2.4 + 0.4 * np.sin(px * 14.0 - t * 1.1))
    w_col = mix(w_col, c_ice, np.maximum(0.0, ripple) * (0.14 + 0.08 * mid) * (1.0 - w_depth * 0.55))

    # Rippling crimson lamp reflection column on the water
    sway = 0.018 * (0.3 + w_depth * 1.4) * np.sin(py * 62.0 - t * 2.6)
    ref_x = np.abs(px - lamp_x - sway)
    ref_w = 0.022 + w_depth * 0.085
    ref_glow = np.exp(-np.power(ref_x / ref_w, 2.0) * 2.4) * np.exp(-w_depth * 1.6)
    ref_shimmer = 0.55 + 0.45 * np.cos(py * 95.0 - t * 3.8 + np.sin(px * 22.0))
    w_col = np.clip(w_col + c_crimson * (ref_glow * ref_shimmer * (0.85 + 0.35 * bass))[..., None], 0.0, 1.0)
    col = mix(col, w_col, water)

    # Glowing crimson lamp halo & bright core
    ld = np.hypot(px - lamp_x, py - lamp_y)
    halo = np.exp(-ld * 7.5) * (0.48 + 0.16 * bass)
    core = np.exp(-ld * ld * 950.0)
    col = np.clip(col + c_crimson * halo[..., None], 0.0, 1.0)
    col = np.clip(mix(col, c_ice, core * 0.90), 0.0, 1.0)

    # Soft drifting mist wisps
    wisp = np.sin(px * 4.5 + t * 0.35) * np.cos(py * 9.0 - t * 0.15)
    col = mix(col, c_ice, np.clip(wisp * 0.12 + 0.04, 0.0, 0.16) * (0.65 + 0.35 * high))

    return np.clip(col, 0.0, 1.0)


def render_silver_pond_rain(pal):
    # mar-gaya-night: #1A1819 #383645 #D7C3BB #B63638 #F0EEEB
    c_night, c_slate, c_ash, c_crimson, c_bone = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 2.3
    bass, mid, high = 0.64, 0.56, 0.60

    r_all = np.hypot(px, py)
    col = mix(c_slate * 0.92, c_night, np.clip(r_all * 1.15, 0.0, 1.0))

    # Expanding silver raindrop ripples
    drops = [
        (-0.34, 0.14, 0.0),
        (0.28, -0.10, 1.2),
        (0.02, 0.22, 2.4),
        (-0.18, -0.22, 3.3),
        (0.42, 0.20, 4.1),
        (-0.46, -0.06, 5.0),
    ]
    for dx, dy, off in drops:
        phase = (t * 0.55 + off * 0.27) % 1.0
        rad = phase * 0.42
        dist = np.hypot(px - dx, py - dy)
        ring = np.exp(-np.abs(dist - rad) * 95.0) * (1.0 - phase)
        ring2 = np.exp(-np.abs(dist - rad * 0.68) * 115.0) * (1.0 - phase) * 0.55
        rc = c_crimson if off == 1.2 else c_ash
        col = np.clip(col + rc * ((ring + ring2) * (0.55 + 0.35 * bass))[..., None], 0.0, 1.0)
        drop_dot = np.exp(-dist * dist * 4200.0) * np.exp(-phase * 7.0)
        col = np.clip(col + c_bone * (drop_dot * (0.85 + 0.35 * high))[..., None], 0.0, 1.0)

    # Dark calm lily pads floating between the rings
    pads = [(-0.22, -0.02, 0.11, 0.4), (0.24, 0.15, 0.095, -0.8), (0.04, -0.28, 0.085, 2.2), (-0.48, 0.25, 0.075, -2.0)]
    for cx, cy, pr, notch in pads:
        lx = px - (cx + 0.012 * np.sin(t * 0.5 + notch))
        ly = py - (cy + 0.008 * np.cos(t * 0.45 + notch))
        ld = np.hypot(lx, ly)
        la = np.arctan2(ly, lx)
        da = np.abs(np.arctan2(np.sin(la - notch), np.cos(la - notch)))
        pad_mask = smoothstep(pr + 0.006, pr - 0.004, ld) * smoothstep(0.14, 0.28, da)
        rim = np.exp(-np.abs(ld - pr) * 120.0) * smoothstep(0.14, 0.28, da)
        col = mix(col, c_night * 0.85, pad_mask * 0.90)
        col = mix(col, c_ash, rim * (0.28 + 0.16 * mid))

    return np.clip(col, 0.0, 1.0)


def render_desert_dune_lamps(pal):
    # naraka-bone-rust: #151417 #6B453B #757981 #DA7F84 #DCD8BE
    c_sky, c_rust, c_slate, c_rose, c_bone = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.7
    bass, mid, high = 0.60, 0.52, 0.56

    # Quiet night sky blending into slate horizon haze
    sky_t = np.clip((py + 0.05) / 0.55, 0.0, 1.0)
    col = mix(c_slate * 0.62 + c_rose * 0.14, c_sky, smoothstep(0.0, 0.95, sky_t))

    # Pale hanging moon
    moon_d = np.hypot(px + 0.36, py - 0.24)
    col = np.clip(col + c_bone * np.exp(-moon_d * 5.2)[..., None] * 0.20, 0.0, 1.0)
    col = mix(col, c_bone, smoothstep(0.078, 0.068, moon_d))

    # Subtle twinkling stars
    for i in range(14):
        fi = float(i)
        sx = (np.sin(fi * 19.7) * 0.68)
        sy = 0.08 + 0.38 * (0.5 + 0.5 * np.cos(fi * 13.3))
        sd = np.hypot(px - sx, py - sy)
        tw = 0.45 + 0.55 * np.sin(t * 2.4 + fi * 1.9)
        col = np.clip(col + c_bone * (np.exp(-sd * sd * 9000.0) * tw * (0.65 + 0.35 * high))[..., None], 0.0, 1.0)

    # Layered rolling dunes + ridge lamps
    layers = [
        (0.06, 0.065, 2.3, 0.14, mix(c_slate, c_rust, 0.35), [-0.18, 0.32]),
        (-0.08, 0.075, 2.9, 1.4, mix(c_rust, c_slate, 0.22), [-0.42, 0.08, 0.52]),
        (-0.24, 0.060, 3.6, 2.7, c_rust * 0.72 + c_sky * 0.28, [0.22]),
    ]
    for base_y, amp, freq, phase, lcol, lamps in layers:
        ridge = base_y + amp * np.sin(px * freq + phase + t * 0.10 * (1.0 + 0.25 * mid)) + 0.02 * np.cos(px * freq * 2.1 - phase)
        mask = smoothstep(ridge + 0.006, ridge - 0.006, py)
        rim = np.exp(-np.abs(py - ridge) * 95.0)
        col = mix(col, lcol, mask)
        col = mix(col, c_rose, rim * 0.22)
        for lx in lamps:
            ly = base_y + amp * np.sin(lx * freq + phase + t * 0.10 * (1.0 + 0.25 * mid)) + 0.02 * np.cos(lx * freq * 2.1 - phase) + 0.058
            # Thin lamp pole
            pole = smoothstep(0.005, 0.001, np.abs(px - lx)) * smoothstep(ly - 0.062, ly - 0.056, py) * smoothstep(ly + 0.002, ly - 0.002, py)
            col = mix(col, c_sky, pole * 0.88)
            ld = np.hypot(px - lx, py - ly)
            col = np.clip(col + c_rose * (np.exp(-ld * 9.0) * (0.42 + 0.18 * bass))[..., None], 0.0, 1.0)
            col = np.clip(mix(col, c_bone, np.exp(-ld * ld * 3200.0)), 0.0, 1.0)

    return np.clip(col, 0.0, 1.0)


def render_sky_kite_ribbon(pal):
    # connection-daylight: #5EB0FF #FFC9CF #FF4E1A #F0177A #0010F2 #FFC400 #0F9F5C #121114
    c_sky, c_blush, c_orange, c_pink, c_blue, c_yellow, c_green, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:8]]
    u, v, px, py, _ = make_grid()
    t = 1.6
    bass, mid, high = 0.62, 0.56, 0.60

    # Daylight sky blending into blush horizon clouds
    sky_t = np.clip((py + 0.5) / 1.0, 0.0, 1.0)
    col = mix(c_blush, c_sky, smoothstep(0.08, 0.72, sky_t))

    # Warm yellow sun disc with soft pulsing halo
    sun_x, sun_y = -0.34, 0.20
    sun_d = np.hypot(px - sun_x, py - sun_y)
    col = np.clip(col + c_yellow * (np.exp(-sun_d * 5.0) * (0.28 + 0.16 * bass))[..., None], 0.0, 1.0)
    col = mix(col, c_yellow, smoothstep(0.115 + 0.01 * bass, 0.105 + 0.01 * bass, sun_d))

    # Soft drifting blush cloud bands
    cloud_y = -0.26 + 0.055 * np.sin(px * 3.8 + t * 0.45) + 0.025 * np.cos(px * 8.2 - t * 0.25)
    col = mix(col, c_blush * 0.92 + np.array([1.0, 1.0, 1.0], dtype=np.float32) * 0.08, smoothstep(cloud_y + 0.03, cloud_y - 0.02, py) * 0.75)

    # Bold soaring kite ribbons
    ribbons = [
        (0.10, 0.13, 3.6, 0.0, 0.038, c_orange),
        (-0.02, 0.11, 4.2, 1.2, 0.032, c_pink),
        (-0.14, 0.09, 3.2, 2.3, 0.028, c_blue),
        (0.22, 0.08, 4.6, 3.4, 0.024, c_green),
    ]
    for y0, amp, freq, ph, hw, rcol in ribbons:
        ry = y0 + amp * np.sin(px * freq - t * 1.15 + ph) + 0.04 * mid * np.cos(px * 2.0 + ph)
        rd = np.abs(py - ry)
        mask = smoothstep(hw + 0.005, hw - 0.003, rd)
        outline = np.exp(-np.abs(rd - hw) * 160.0)
        col = mix(col, rcol, mask * 0.95)
        col = mix(col, c_ink, outline * 0.28)

    # Playful diamond kite at upper right
    kx = 0.36 + 0.03 * np.sin(t * 1.1)
    ky = 0.16 + 0.02 * np.cos(t * 1.4)
    ang = 0.22 * np.sin(t * 0.9)
    ca, sa = np.cos(ang), np.sin(ang)
    rx = (px - kx) * ca - (py - ky) * sa
    ry = (px - kx) * sa + (py - ky) * ca
    kd = np.abs(rx) * 1.15 + np.abs(ry) * 0.85
    kfill = smoothstep(0.11, 0.10, kd)
    col = mix(col, c_pink, kfill * (rx < 0))
    col = mix(col, c_yellow, kfill * (rx >= 0))
    cross = (smoothstep(0.006, 0.002, np.abs(rx)) + smoothstep(0.006, 0.002, np.abs(ry))) * kfill
    col = mix(col, c_ink, np.clip(cross, 0.0, 1.0) * 0.65)

    # Bright wind flecks
    for i in range(8):
        fi = float(i)
        fx = np.mod(fi * 0.37 + t * 0.18, 1.6) - 0.8
        fy = -0.30 + 0.62 * (0.5 + 0.5 * np.sin(fi * 2.7 + t * 0.8))
        fd = np.hypot(px - fx, py - fy)
        col = np.clip(col + c_yellow * (np.exp(-fd * fd * 4500.0) * (0.65 + 0.35 * high))[..., None], 0.0, 1.0)

    return np.clip(col, 0.0, 1.0)


ITEMS = [
    {
        "slug": "lotus-water-bloom",
        "name": "Lotus Water Bloom",
        "palette": "plum-butter",
        "reference_loop": "taste-lotus-breathing-open-on-still-wate",
        "tags": ["lotus", "water", "petals", "calm", "bloom", "warm"],
        "description": "Soft layered rose and plum petals slowly breathing open over rippling warm butter water, inspired by Creative Studio loop references and the plum-butter palette.",
        "renderer": render_lotus_water_bloom,
        "field_code": """// Lotus Water Bloom (Creative Studio palette: plum-butter)
param float open = 0.65 [0.2, 1.2];
param float ripple = 0.55 [0.0, 1.5];
param float glow = 0.8 [0.0, 1.5];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
float r = length(p);
float a = atan(p.y, p.x);

vec3 butter = vec3(0.965, 0.886, 0.478);
vec3 plum   = vec3(0.294, 0.114, 0.247);
vec3 rose   = vec3(0.906, 0.271, 0.384);

vec3 col = mix(butter, butter * 0.88 + rose * 0.12, clamp(r * 1.15, 0.0, 1.0));
float rings = pow(max(0.0, cos(r * 28.0 - time * 1.4 - 0.25 * sin(a * 3.0 + time * 0.6))), 6.0);
col = mix(col, plum, rings * smoothstep(0.16, 0.42, r) * (0.24 * ripple));

for (int i = 0; i < 4; i++) {
    float fi = float(i);
    float count = 8.0 + mod(fi, 2.0) * 2.0;
    float spin = fi * 0.38 + time * (0.14 - fi * 0.025) * (mod(fi, 2.0) < 0.5 ? 1.0 : -1.0);
    float rad = (0.29 - fi * 0.055) * (0.85 + 0.2 * open + 0.06 * bass);
    float ps = pow(abs(cos((a + spin) * count * 0.5)), 0.75);
    float d = r - rad * (0.62 + 0.38 * ps);
    col = mix(col, mod(fi, 2.0) < 0.5 ? mix(plum, rose, fi / 3.0) : mix(rose, butter, 0.22 + fi * 0.12), smoothstep(0.009, -0.007, d) * 0.9);
}
col = mix(col, butter, exp(-r * r * 190.0) * glow);
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
        "glsl_body": """
  vec3 cButter = {c0};
  vec3 cPlum = {c1};
  vec3 cRose = {c2};
  vec2 p = (uv - 0.5) * vec2(uAspect, 1.0);
  float r = length(p);
  float ang = atan(p.y, p.x);

  vec3 col = mix(cButter, cButter * 0.88 + cRose * 0.12, clamp(r * 1.15, 0.0, 1.0));
  float ringPhase = r * 28.0 - uTime * 1.4 - 0.25 * sin(ang * 3.0 + uTime * 0.6);
  float rings = pow(max(0.0, cos(ringPhase)), 6.0);
  float ringMask = smoothstep(0.16, 0.42, r) * (1.0 - smoothstep(0.68, 1.05, r));
  col = mix(col, cPlum, rings * ringMask * (0.24 + 0.12 * uMid));

  float leafWave = 0.34 + 0.025 * cos(ang * 5.0 - uTime * 0.25);
  float leafCut = smoothstep(0.04, 0.22, abs(ang - 0.65));
  float leafFill = smoothstep(leafWave + 0.01, leafWave - 0.01, r) * leafCut;
  col = mix(col, cPlum * 0.72 + cButter * 0.28, leafFill * 0.28);

  for (int i = 0; i < 4; i++) {{
    float fi = float(i);
    float odd = mod(fi, 2.0);
    float count = 8.0 + odd * 2.0;
    float dir = odd < 0.5 ? 1.0 : -1.0;
    float spin = fi * 0.38 + uTime * (0.14 - fi * 0.025) * dir;
    float radius = 0.29 - fi * 0.055 + 0.018 * uBass;
    float petalShape = pow(abs(cos((ang + spin) * count * 0.5)), 0.75);
    float d = r - radius * (0.62 + 0.38 * petalShape);
    float fill = smoothstep(0.009, -0.007, d);
    float rim = exp(-abs(d) * 110.0);
    vec3 pcol = odd < 0.5 ? mix(cPlum, cRose, fi / 3.0) : mix(cRose, cButter, 0.22 + fi * 0.12);
    col = mix(col, pcol, fill * (0.90 - fi * 0.06));
    col = mix(col, odd < 0.5 ? cButter : cPlum, rim * (0.45 + 0.20 * uHigh));
  }}

  float core = exp(-r * r * 190.0);
  col = mix(col, cButter, core * (0.92 + 0.08 * uHigh));
  for (int k = 0; k < 10; k++) {{
    float fk = float(k);
    float ka = fk * 0.628318 + uTime * 0.35;
    float kr = 0.052 + 0.008 * sin(uTime * 2.0 + fk);
    float kd = length(p - vec2(cos(ka) * kr, sin(ka) * kr));
    col = mix(col, cPlum, exp(-kd * kd * 9000.0) * 0.75);
  }}
  gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
    {
        "slug": "olive-loom-stripes",
        "name": "Olive Loom Stripes",
        "palette": "khatam-olive-brick",
        "reference_loop": "taste-five-serpents-braid-a-turning-mand",
        "tags": ["weave", "stripes", "folk", "warm", "rhythm", "audio-reactive"],
        "description": "Woven brick-red, violet, and olive ribbon bands sliding softly across warm linen threads with cream stitch glints, inspired by Creative Studio loop references and the khatam-olive-brick palette.",
        "renderer": render_olive_loom_stripes,
        "field_code": """// Olive Loom Stripes (Creative Studio palette: khatam-olive-brick)
param float wave = 0.055 [0.01, 0.15];
param float speed = 0.65 [0.1, 2.0];
param float stitch = 0.8 [0.0, 1.5];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 umber  = vec3(0.337, 0.243, 0.173);
vec3 olive  = vec3(0.443, 0.404, 0.239);
vec3 brick  = vec3(0.843, 0.259, 0.212);
vec3 violet = vec3(0.514, 0.361, 0.776);
vec3 cream  = vec3(0.953, 0.918, 0.816);

vec3 col = mix(umber, olive, (0.20 + 0.14 * (0.5 + 0.5 * sin(p.y * 190.0))) * 0.65);
for (int i = 0; i < 6; i++) {
    float fi = float(i);
    float y0 = (fi - 2.5) * 0.16;
    float ph = p.x * (5.2 + 0.35 * mod(fi, 3.0)) + fi * 1.15 + time * speed * (mod(fi, 2.0) < 0.5 ? 1.0 : -1.0);
    float d = abs(p.y - (y0 + (wave + 0.018 * bass) * sin(ph)));
    float hw = 0.036 + 0.008 * cos(ph * 2.0);
    vec3 bcol = mod(fi, 3.0) < 0.5 ? brick : (mod(fi, 3.0) < 1.5 ? violet : olive);
    col = mix(col, bcol * (0.8 + 0.2 * cos(ph)), smoothstep(hw + 0.006, hw - 0.004, d) * 0.92);
    float st = smoothstep(0.008, 0.002, d) * smoothstep(0.45, 0.65, sin(p.x * 52.0 + fi * 1.7 + time * 1.2));
    col = mix(col, cream, st * stitch);
}
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
        "glsl_body": """
  vec3 cUmber = {c0};
  vec3 cOlive = {c1};
  vec3 cBrick = {c2};
  vec3 cViolet = {c3};
  vec3 cCream = {c4};
  vec2 p = (uv - 0.5) * vec2(uAspect, 1.0);

  vec3 col = cUmber;
  float warp = 0.5 + 0.5 * sin(p.y * 190.0);
  float weft = 0.5 + 0.5 * sin(p.x * 150.0);
  col = mix(col, cOlive, (0.20 + 0.14 * warp) * 0.65);
  col = mix(col, cUmber * 0.78, (1.0 - weft) * 0.18);

  for (int i = 0; i < 6; i++) {{
    float fi = float(i);
    float m2 = mod(fi, 2.0);
    float m3 = mod(fi, 3.0);
    float yBase = (fi - 2.5) * 0.16;
    float dir = m2 < 0.5 ? 1.0 : -1.0;
    float phase = p.x * (5.2 + 0.35 * m3) + fi * 1.15 + uTime * (0.65 + 0.12 * uMid) * dir;
    float amp = 0.055 + 0.018 * uBass;
    float d = abs(p.y - (yBase + amp * sin(phase)));
    float hw = 0.036 + 0.008 * cos(phase * 2.0);
    float band = smoothstep(hw + 0.006, hw - 0.004, d);
    float edge = exp(-abs(d - hw) * 140.0);
    vec3 bcol = m3 < 0.5 ? cBrick : (m3 < 1.5 ? cViolet : cOlive);
    float shade = 0.80 + 0.20 * cos(phase);
    col = mix(col, bcol * shade, band * 0.92);
    col += cCream * (edge * (0.38 + 0.24 * uHigh));
    float st = smoothstep(0.008, 0.002, d) * smoothstep(0.45, 0.65, sin(p.x * 52.0 + fi * 1.7 + uTime * 1.2));
    col = mix(col, cCream, st * (0.78 + 0.18 * uHigh));
  }}
  gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
    {
        "slug": "frost-harbour-lamp",
        "name": "Frost Harbour Lamp",
        "palette": "pinjare-ice",
        "reference_loop": "taste-foggy-teal-harbour-with-one-lamp",
        "tags": ["harbour", "lamp", "mist", "calm", "water", "reflection"],
        "description": "Soft winter fog drifting across steel-blue harbour water with one crimson lamp shining down in rippling reflections, inspired by Creative Studio loop references and the pinjare-ice palette.",
        "renderer": render_frost_harbour_lamp,
        "field_code": """// Frost Harbour Lamp (Creative Studio palette: pinjare-ice)
param float fog = 0.65 [0.0, 1.2];
param float lamp = 0.85 [0.2, 1.5];
param float ripple = 0.6 [0.0, 1.5];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 ice     = vec3(0.871, 0.875, 0.902);
vec3 steel   = vec3(0.525, 0.612, 0.773);
vec3 crimson = vec3(0.784, 0.243, 0.341);
vec3 cobalt  = vec3(0.227, 0.251, 0.733);
vec3 ink     = vec3(0.098, 0.086, 0.098);

float horizon = -0.04;
vec3 col = mix(steel, ice, smoothstep(0.0, 0.85, clamp((p.y - horizon) / 0.55, 0.0, 1.0)));
float lampX = 0.18;
float lampY = 0.19;
float water = smoothstep(horizon + 0.006, horizon - 0.006, p.y);
float wDepth = clamp((horizon - p.y) / 0.48, 0.0, 1.0);
vec3 wCol = mix(steel, cobalt, pow(wDepth, 0.85) * 0.72);
float sway = 0.018 * (0.3 + wDepth * 1.4) * sin(p.y * 62.0 - time * 2.6);
float refGlow = exp(-pow(abs(p.x - lampX - sway) / (0.022 + wDepth * 0.085), 2.0) * 2.4) * exp(-wDepth * 1.6);
wCol += crimson * refGlow * (0.85 + 0.35 * bass) * lamp;
col = mix(col, wCol, water);
float ld = length(p - vec2(lampX, lampY));
col += crimson * exp(-ld * 7.5) * (0.48 * lamp);
col = mix(col, ice, exp(-ld * ld * 950.0) * 0.9);
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
        "glsl_body": """
  vec3 cIce = {c0};
  vec3 cSteel = {c1};
  vec3 cCrimson = {c2};
  vec3 cCobalt = {c3};
  vec3 cInk = {c4};
  vec2 p = (uv - 0.5) * vec2(uAspect, 1.0);

  float horizon = -0.04;
  float skyT = clamp((p.y - horizon) / 0.55, 0.0, 1.0);
  vec3 col = mix(cSteel, cIce, smoothstep(0.0, 0.85, skyT));
  float fog1 = horizon + 0.14 + 0.04 * sin(p.x * 3.1 + uTime * 0.28) + 0.02 * cos(p.x * 6.4 - uTime * 0.18);
  col = mix(col, cIce * 0.96 + cSteel * 0.04, smoothstep(fog1 + 0.08, fog1 - 0.06, p.y) * smoothstep(horizon - 0.02, horizon + 0.04, p.y) * 0.65);

  float lampX = 0.18;
  float lampY = 0.19;
  float pier = smoothstep(0.008, 0.0, p.y - (horizon + 0.03)) * smoothstep(horizon - 0.02, horizon, p.y) * smoothstep(0.02, 0.05, p.x + 0.05);
  col = mix(col, cInk, pier * 0.82);
  float post = smoothstep(0.009, 0.002, abs(p.x - lampX)) * smoothstep(horizon, horizon + 0.01, p.y) * smoothstep(lampY + 0.005, lampY - 0.005, p.y);
  col = mix(col, cInk, post * 0.92);

  float water = smoothstep(horizon + 0.006, horizon - 0.006, p.y);
  float wDepth = clamp((horizon - p.y) / 0.48, 0.0, 1.0);
  vec3 wCol = mix(cSteel, cCobalt, pow(wDepth, 0.85) * 0.72);
  float rip = sin(p.y * 130.0 + p.x * 7.0 + uTime * 2.4 + 0.4 * sin(p.x * 14.0 - uTime * 1.1));
  wCol = mix(wCol, cIce, max(0.0, rip) * (0.14 + 0.08 * uMid) * (1.0 - wDepth * 0.55));
  float sway = 0.018 * (0.3 + wDepth * 1.4) * sin(p.y * 62.0 - uTime * 2.6);
  float refX = abs(p.x - lampX - sway);
  float refW = 0.022 + wDepth * 0.085;
  float refGlow = exp(-pow(refX / refW, 2.0) * 2.4) * exp(-wDepth * 1.6);
  float refShimmer = 0.55 + 0.45 * cos(p.y * 95.0 - uTime * 3.8 + sin(p.x * 22.0));
  wCol += cCrimson * refGlow * refShimmer * (0.85 + 0.35 * uBass);
  col = mix(col, clamp(wCol, 0.0, 1.0), water);

  float ld = length(p - vec2(lampX, lampY));
  col += cCrimson * exp(-ld * 7.5) * (0.48 + 0.16 * uBass);
  col = mix(col, cIce, exp(-ld * ld * 950.0) * 0.90);
  float wisp = sin(p.x * 4.5 + uTime * 0.35) * cos(p.y * 9.0 - uTime * 0.15);
  col = mix(col, cIce, clamp(wisp * 0.12 + 0.04, 0.0, 0.16) * (0.65 + 0.35 * uHigh));
  gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
    {
        "slug": "silver-pond-rain",
        "name": "Silver Pond Rain",
        "palette": "mar-gaya-night",
        "reference_loop": "taste-rain-rings-between-the-lily-pads",
        "tags": ["rain", "pond", "night", "ripples", "calm", "ambient"],
        "description": "Quiet night rain rings expanding smoothly between drifting dark lily pads with a soft crimson shimmer, inspired by Creative Studio loop references and the mar-gaya-night palette.",
        "renderer": render_silver_pond_rain,
        "field_code": """// Silver Pond Rain (Creative Studio palette: mar-gaya-night)
param float rate = 0.55 [0.1, 1.5];
param float rings = 0.85 [0.2, 1.5];
param float pads = 0.9 [0.0, 1.0];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 night   = vec3(0.102, 0.094, 0.098);
vec3 slate   = vec3(0.220, 0.212, 0.271);
vec3 ash     = vec3(0.843, 0.765, 0.733);
vec3 crimson = vec3(0.714, 0.212, 0.220);
vec3 bone    = vec3(0.941, 0.933, 0.922);

vec3 col = mix(slate * 0.92, night, clamp(length(p) * 1.15, 0.0, 1.0));
for (int i = 0; i < 6; i++) {
    float fi = float(i);
    vec2 dp = vec2(sin(fi * 2.1) * 0.42, cos(fi * 1.7) * 0.24);
    float ph = fract(time * rate + fi * 0.27);
    float d = length(p - dp);
    float rg = exp(-abs(d - ph * 0.42) * 95.0) * (1.0 - ph);
    col += (i == 1 ? crimson : ash) * rg * (0.55 + 0.35 * bass) * rings;
    col += bone * exp(-d * d * 4200.0) * exp(-ph * 7.0);
}
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
        "glsl_body": """
  vec3 cNight = {c0};
  vec3 cSlate = {c1};
  vec3 cAsh = {c2};
  vec3 cCrimson = {c3};
  vec3 cBone = {c4};
  vec2 p = (uv - 0.5) * vec2(uAspect, 1.0);

  vec3 col = mix(cSlate * 0.92, cNight, clamp(length(p) * 1.15, 0.0, 1.0));
  for (int i = 0; i < 6; i++) {{
    vec2 dp = vec2(-0.34, 0.14);
    float off = 0.0;
    if (i == 1) {{ dp = vec2(0.28, -0.10); off = 1.2; }}
    if (i == 2) {{ dp = vec2(0.02, 0.22); off = 2.4; }}
    if (i == 3) {{ dp = vec2(-0.18, -0.22); off = 3.3; }}
    if (i == 4) {{ dp = vec2(0.42, 0.20); off = 4.1; }}
    if (i == 5) {{ dp = vec2(-0.46, -0.06); off = 5.0; }}
    float ph = fract(uTime * 0.55 + off * 0.27);
    float rad = ph * 0.42;
    float d = length(p - dp);
    float ring = exp(-abs(d - rad) * 95.0) * (1.0 - ph);
    float ring2 = exp(-abs(d - rad * 0.68) * 115.0) * (1.0 - ph) * 0.55;
    vec3 rc = (i == 1) ? cCrimson : cAsh;
    col += rc * (ring + ring2) * (0.55 + 0.35 * uBass);
    col += cBone * exp(-d * d * 4200.0) * exp(-ph * 7.0) * (0.85 + 0.35 * uHigh);
  }}

  for (int j = 0; j < 4; j++) {{
    vec2 cp = vec2(-0.22, -0.02);
    float pr = 0.11;
    float notch = 0.4;
    if (j == 1) {{ cp = vec2(0.24, 0.15); pr = 0.095; notch = -0.8; }}
    if (j == 2) {{ cp = vec2(0.04, -0.28); pr = 0.085; notch = 2.2; }}
    if (j == 3) {{ cp = vec2(-0.48, 0.25); pr = 0.075; notch = -2.0; }}
    vec2 lp = p - (cp + vec2(0.012 * sin(uTime * 0.5 + notch), 0.008 * cos(uTime * 0.45 + notch)));
    float ld = length(lp);
    float la = atan(lp.y, lp.x);
    float da = abs(atan(sin(la - notch), cos(la - notch)));
    float pm = smoothstep(pr + 0.006, pr - 0.004, ld) * smoothstep(0.14, 0.28, da);
    float rim = exp(-abs(ld - pr) * 120.0) * smoothstep(0.14, 0.28, da);
    col = mix(col, cNight * 0.85, pm * 0.90);
    col = mix(col, cAsh, rim * (0.28 + 0.16 * uMid));
  }}
  gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
    {
        "slug": "desert-dune-lamps",
        "name": "Desert Dune Lamps",
        "palette": "naraka-bone-rust",
        "reference_loop": "taste-lamps-standing-on-blue-dunes",
        "tags": ["dunes", "lamps", "night", "desert", "calm", "ambient"],
        "description": "Rolling rust dune ridges beneath a pale moon and warm glowing lamps along the crest, inspired by Creative Studio loop references and the naraka-bone-rust palette.",
        "renderer": render_desert_dune_lamps,
        "field_code": """// Desert Dune Lamps (Creative Studio palette: naraka-bone-rust)
param float drift = 0.10 [0.0, 0.5];
param float glow = 0.85 [0.2, 1.5];
param float moon = 0.9 [0.0, 1.2];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 sky   = vec3(0.082, 0.078, 0.090);
vec3 rust  = vec3(0.420, 0.271, 0.231);
vec3 slate = vec3(0.459, 0.475, 0.506);
vec3 rose  = vec3(0.855, 0.498, 0.518);
vec3 bone  = vec3(0.863, 0.847, 0.745);

vec3 col = mix(slate * 0.62 + rose * 0.14, sky, smoothstep(0.0, 0.95, clamp((p.y + 0.05) / 0.55, 0.0, 1.0)));
float md = length(p - vec2(-0.36, 0.24));
col += bone * exp(-md * 5.2) * 0.20 * moon;
col = mix(col, bone, smoothstep(0.078, 0.068, md) * moon);

float r1 = 0.06 + 0.065 * sin(p.x * 2.3 + 0.14 + time * drift);
float r2 = -0.08 + 0.075 * sin(p.x * 2.9 + 1.4 + time * drift);
float r3 = -0.24 + 0.060 * sin(p.x * 3.6 + 2.7 + time * drift);
col = mix(col, mix(slate, rust, 0.35), smoothstep(r1 + 0.006, r1 - 0.006, p.y));
col = mix(col, mix(rust, slate, 0.22), smoothstep(r2 + 0.006, r2 - 0.006, p.y));
col = mix(col, rust * 0.72 + sky * 0.28, smoothstep(r3 + 0.006, r3 - 0.006, p.y));
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
        "glsl_body": """
  vec3 cSky = {c0};
  vec3 cRust = {c1};
  vec3 cSlate = {c2};
  vec3 cRose = {c3};
  vec3 cBone = {c4};
  vec2 p = (uv - 0.5) * vec2(uAspect, 1.0);

  float skyT = clamp((p.y + 0.05) / 0.55, 0.0, 1.0);
  vec3 col = mix(cSlate * 0.62 + cRose * 0.14, cSky, smoothstep(0.0, 0.95, skyT));
  float md = length(p - vec2(-0.36, 0.24));
  col += cBone * exp(-md * 5.2) * 0.20;
  col = mix(col, cBone, smoothstep(0.078, 0.068, md));

  for (int i = 0; i < 14; i++) {{
    float fi = float(i);
    vec2 sp = vec2(sin(fi * 19.7) * 0.68, 0.08 + 0.38 * (0.5 + 0.5 * cos(fi * 13.3)));
    float sd = length(p - sp);
    float tw = 0.45 + 0.55 * sin(uTime * 2.4 + fi * 1.9);
    col += cBone * exp(-sd * sd * 9000.0) * tw * (0.65 + 0.35 * uHigh);
  }}

  float shift = uTime * 0.10 * (1.0 + 0.25 * uMid);
  float r1 = 0.06 + 0.065 * sin(p.x * 2.3 + 0.14 + shift) + 0.02 * cos(p.x * 4.83 - 0.14);
  col = mix(col, mix(cSlate, cRust, 0.35), smoothstep(r1 + 0.006, r1 - 0.006, p.y));
  col = mix(col, cRose, exp(-abs(p.y - r1) * 95.0) * 0.22);

  for (int k = 0; k < 2; k++) {{
    float lx = (k == 0) ? -0.18 : 0.32;
    float ly = 0.06 + 0.065 * sin(lx * 2.3 + 0.14 + shift) + 0.02 * cos(lx * 4.83 - 0.14) + 0.058;
    float pole = smoothstep(0.005, 0.001, abs(p.x - lx)) * smoothstep(ly - 0.062, ly - 0.056, p.y) * smoothstep(ly + 0.002, ly - 0.002, p.y);
    col = mix(col, cSky, pole * 0.88);
    float ld = length(p - vec2(lx, ly));
    col += cRose * exp(-ld * 9.0) * (0.42 + 0.18 * uBass);
    col = mix(col, cBone, exp(-ld * ld * 3200.0));
  }}

  float r2 = -0.08 + 0.075 * sin(p.x * 2.9 + 1.4 + shift) + 0.02 * cos(p.x * 6.09 - 1.4);
  col = mix(col, mix(cRust, cSlate, 0.22), smoothstep(r2 + 0.006, r2 - 0.006, p.y));
  col = mix(col, cRose, exp(-abs(p.y - r2) * 95.0) * 0.22);

  for (int k = 0; k < 3; k++) {{
    float lx = (k == 0) ? -0.42 : ((k == 1) ? 0.08 : 0.52);
    float ly = -0.08 + 0.075 * sin(lx * 2.9 + 1.4 + shift) + 0.02 * cos(lx * 6.09 - 1.4) + 0.058;
    float pole = smoothstep(0.005, 0.001, abs(p.x - lx)) * smoothstep(ly - 0.062, ly - 0.056, p.y) * smoothstep(ly + 0.002, ly - 0.002, p.y);
    col = mix(col, cSky, pole * 0.88);
    float ld = length(p - vec2(lx, ly));
    col += cRose * exp(-ld * 9.0) * (0.42 + 0.18 * uBass);
    col = mix(col, cBone, exp(-ld * ld * 3200.0));
  }}

  float r3 = -0.24 + 0.060 * sin(p.x * 3.6 + 2.7 + shift) + 0.02 * cos(p.x * 7.56 - 2.7);
  col = mix(col, cRust * 0.72 + cSky * 0.28, smoothstep(r3 + 0.006, r3 - 0.006, p.y));
  col = mix(col, cRose, exp(-abs(p.y - r3) * 95.0) * 0.22);
  float lxf = 0.22;
  float lyf = -0.24 + 0.060 * sin(lxf * 3.6 + 2.7 + shift) + 0.02 * cos(lxf * 7.56 - 2.7) + 0.058;
  float ldf = length(p - vec2(lxf, lyf));
  col += cRose * exp(-ldf * 9.0) * (0.42 + 0.18 * uBass);
  col = mix(col, cBone, exp(-ldf * ldf * 3200.0));
  gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
    {
        "slug": "sky-kite-ribbon",
        "name": "Sky Kite Ribbon",
        "palette": "connection-daylight",
        "reference_loop": "taste-swing-from-a-cloud-over-the-dawn-s",
        "tags": ["sky", "clouds", "ribbon", "bright", "daylight", "audio-reactive"],
        "description": "Joyful drifting cloud bands behind bold curved kite ribbons soaring across a bright afternoon sky, inspired by Creative Studio loop references and the connection-daylight palette.",
        "renderer": render_sky_kite_ribbon,
        "field_code": """// Sky Kite Ribbon (Creative Studio palette: connection-daylight)
param float wind = 1.15 [0.2, 2.5];
param float bounce = 0.12 [0.02, 0.25];
param float sun = 0.95 [0.2, 1.5];

vec2 p = (uv - 0.5) * vec2(1.6, 1.0);
vec3 sky    = vec3(0.369, 0.690, 1.000);
vec3 blush  = vec3(1.000, 0.788, 0.812);
vec3 orange = vec3(1.000, 0.306, 0.102);
vec3 pink   = vec3(0.941, 0.090, 0.478);
vec3 blue   = vec3(0.000, 0.063, 0.949);
vec3 yellow = vec3(1.000, 0.769, 0.000);

vec3 col = mix(blush, sky, smoothstep(0.08, 0.72, clamp(p.y + 0.5, 0.0, 1.0)));
float sd = length(p - vec2(-0.34, 0.20));
col += yellow * exp(-sd * 5.0) * 0.28 * sun;
col = mix(col, yellow, smoothstep(0.115 + 0.01 * bass, 0.105 + 0.01 * bass, sd));
float ry1 = 0.10 + bounce * sin(p.x * 3.6 - time * wind);
float ry2 = -0.02 + bounce * 0.85 * sin(p.x * 4.2 - time * wind + 1.2);
float ry3 = -0.14 + bounce * 0.72 * sin(p.x * 3.2 - time * wind + 2.3);
col = mix(col, orange, smoothstep(0.043, 0.035, abs(p.y - ry1)) * 0.95);
col = mix(col, pink,   smoothstep(0.037, 0.029, abs(p.y - ry2)) * 0.95);
col = mix(col, blue,   smoothstep(0.033, 0.025, abs(p.y - ry3)) * 0.95);
output = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
        "glsl_body": """
  vec3 cSky = {c0};
  vec3 cBlush = {c1};
  vec3 cOrange = {c2};
  vec3 cPink = {c3};
  vec3 cBlue = {c4};
  vec3 cYellow = {c5};
  vec3 cGreen = {c6};
  vec3 cInk = {c7};
  vec2 p = (uv - 0.5) * vec2(uAspect, 1.0);

  vec3 col = mix(cBlush, cSky, smoothstep(0.08, 0.72, clamp(p.y + 0.5, 0.0, 1.0)));
  float sd = length(p - vec2(-0.34, 0.20));
  col += cYellow * exp(-sd * 5.0) * (0.28 + 0.16 * uBass);
  float sunR = 0.11 + 0.01 * uBass;
  col = mix(col, cYellow, smoothstep(sunR + 0.006, sunR - 0.004, sd));

  float cy = -0.26 + 0.055 * sin(p.x * 3.8 + uTime * 0.45) + 0.025 * cos(p.x * 8.2 - uTime * 0.25);
  col = mix(col, cBlush * 0.92 + vec3(0.08), smoothstep(cy + 0.03, cy - 0.02, p.y) * 0.75);

  for (int i = 0; i < 4; i++) {{
    float y0 = 0.10; float amp = 0.13; float freq = 3.6; float ph = 0.0; float hw = 0.038; vec3 rc = cOrange;
    if (i == 1) {{ y0 = -0.02; amp = 0.11; freq = 4.2; ph = 1.2; hw = 0.032; rc = cPink; }}
    if (i == 2) {{ y0 = -0.14; amp = 0.09; freq = 3.2; ph = 2.3; hw = 0.028; rc = cBlue; }}
    if (i == 3) {{ y0 = 0.22; amp = 0.08; freq = 4.6; ph = 3.4; hw = 0.024; rc = cGreen; }}
    float ry = y0 + amp * sin(p.x * freq - uTime * 1.15 + ph) + 0.04 * uMid * cos(p.x * 2.0 + ph);
    float rd = abs(p.y - ry);
    col = mix(col, rc, smoothstep(hw + 0.005, hw - 0.003, rd) * 0.95);
    col = mix(col, cInk, exp(-abs(rd - hw) * 160.0) * 0.28);
  }}

  vec2 kp = vec2(0.36 + 0.03 * sin(uTime * 1.1), 0.16 + 0.02 * cos(uTime * 1.4));
  float ka = 0.22 * sin(uTime * 0.9);
  float ca = cos(ka); float sa = sin(ka);
  vec2 rp = p - kp;
  vec2 rk = vec2(rp.x * ca - rp.y * sa, rp.x * sa + rp.y * ca);
  float kd = abs(rk.x) * 1.15 + abs(rk.y) * 0.85;
  float kfill = smoothstep(0.11, 0.10, kd);
  col = mix(col, rk.x < 0.0 ? cPink : cYellow, kfill);
  float cross = clamp(smoothstep(0.006, 0.002, abs(rk.x)) + smoothstep(0.006, 0.002, abs(rk.y)), 0.0, 1.0) * kfill;
  col = mix(col, cInk, cross * 0.65);

  for (int i = 0; i < 8; i++) {{
    float fi = float(i);
    vec2 fp = vec2(mod(fi * 0.37 + uTime * 0.18, 1.6) - 0.8, -0.30 + 0.62 * (0.5 + 0.5 * sin(fi * 2.7 + uTime * 0.8)));
    float fd = length(p - fp);
    col += cYellow * exp(-fd * fd * 4500.0) * (0.65 + 0.35 * uHigh);
  }}
  gl_FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
""",
    },
]


def build_embed_html(item: dict, pal_colors: list[str]) -> str:
    fmt = {f"c{i}": csb.hex_to_glsl_vec3(pal_colors[i]) for i in range(len(pal_colors))}
    body = item["glsl_body"].format(**fmt)
    title = item["name"]
    desc = item["description"]
    slug = item["slug"]
    pal_name = item["palette"]
    hex_str = " ".join(pal_colors)
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="utf-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1" />
  <title>{title} — Infinite Live Embed</title>
  <meta name="description" content="{desc}" />
  <link rel="canonical" href="https://infinitedevices.org/embeds/{slug}.html" />
  <style>
    * {{ box-sizing: border-box; margin: 0; padding: 0; }}
    html, body {{ width: 100%; height: 100%; overflow: hidden; background: #0f0d12; color: #f4f1ea; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif; }}
    main {{ position: relative; width: 100%; height: 100%; overflow: hidden; }}
    canvas {{ display: block; width: 100%; height: 100%; }}
    .hud {{
      position: absolute; left: 12px; right: 12px; bottom: 12px;
      display: flex; align-items: center; justify-content: space-between; gap: 8px;
      pointer-events: none; font-size: 12px;
    }}
    .badge {{
      pointer-events: auto; background: rgba(15, 13, 18, 0.72); color: #f4f1ea;
      border: 1px solid rgba(255, 255, 255, 0.16); border-radius: 999px;
      padding: 6px 11px; backdrop-filter: blur(8px); text-decoration: none;
    }}
    button.badge {{ cursor: pointer; font: inherit; }}
    button.badge:hover {{ background: rgba(255, 255, 255, 0.18); }}
  </style>
</head>
<body>
  <main>
    <!-- Creative Studio palette: {pal_name} ({hex_str}) -->
    <canvas id="glcanvas" aria-label="{title} live audio-reactive visual"></canvas>
    <div class="hud">
      <a class="badge" href="https://infinitedevices.org/library/{slug}.html" target="_blank" rel="noopener">{title} · Infinite</a>
      <button id="audioBtn" class="badge" type="button">Enable Mic Reactivity</button>
    </div>
  </main>
  <script>
    const canvas = document.getElementById("glcanvas");
    const gl = canvas.getContext("webgl", {{ antialias: true, preserveDrawingBuffer: false }});
    const vsSource = `
      attribute vec2 aPos;
      varying vec2 uv;
      void main() {{
        uv = aPos * 0.5 + 0.5;
        gl_Position = vec4(aPos, 0.0, 1.0);
      }}
    `;
    const fsSource = `
      precision highp float;
      varying vec2 uv;
      uniform vec2 uRes;
      uniform float uTime;
      uniform float uAspect;
      uniform float uBass;
      uniform float uMid;
      uniform float uHigh;
      void main() {{
        {body}
      }}
    `;
    function compile(type, src) {{
      const s = gl.createShader(type);
      gl.shaderSource(s, src);
      gl.compileShader(s);
      if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) {{
        console.error(gl.getShaderInfoLog(s));
      }}
      return s;
    }}
    const program = gl.createProgram();
    gl.attachShader(program, compile(gl.VERTEX_SHADER, vsSource));
    gl.attachShader(program, compile(gl.FRAGMENT_SHADER, fsSource));
    gl.linkProgram(program);
    gl.useProgram(program);

    const buf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, buf);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, -1, 1, 1, -1, 1, 1]), gl.STATIC_DRAW);
    const aPos = gl.getAttribLocation(program, "aPos");
    gl.enableVertexAttribArray(aPos);
    gl.vertexAttribPointer(aPos, 2, gl.FLOAT, false, 0, 0);

    const uRes = gl.getUniformLocation(program, "uRes");
    const uTime = gl.getUniformLocation(program, "uTime");
    const uAspect = gl.getUniformLocation(program, "uAspect");
    const uBass = gl.getUniformLocation(program, "uBass");
    const uMid = gl.getUniformLocation(program, "uMid");
    const uHigh = gl.getUniformLocation(program, "uHigh");

    let bass = 0.5, mid = 0.5, high = 0.5;
    let analyser = null, freqData = null;

    document.getElementById("audioBtn").addEventListener("click", async (e) => {{
      if (analyser) return;
      try {{
        const stream = await navigator.mediaDevices.getUserMedia({{ audio: true }});
        const ctx = new (window.AudioContext || window.webkitAudioContext)();
        const src = ctx.createMediaStreamSource(stream);
        analyser = ctx.createAnalyser();
        analyser.fftSize = 128;
        src.connect(analyser);
        freqData = new Uint8Array(analyser.frequencyBinCount);
        e.target.textContent = "Mic Live";
      }} catch (err) {{
        e.target.textContent = "Auto Groove";
      }}
    }});

    function resize() {{
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const w = Math.max(1, Math.floor(canvas.clientWidth * dpr));
      const h = Math.max(1, Math.floor(canvas.clientHeight * dpr));
      if (canvas.width !== w || canvas.height !== h) {{
        canvas.width = w;
        canvas.height = h;
        gl.viewport(0, 0, w, h);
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
