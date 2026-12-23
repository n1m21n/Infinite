#!/usr/bin/env python3
"""Generate batch 4 of original Infinite library patches & audio-reactive WebGL embeds.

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
        a_arr = np.asarray(a)
        b_arr = np.asarray(b)
        if a_arr.ndim in (1, 3) or b_arr.ndim in (1, 3):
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


def render_swaying_lighthouse_beam(pal):
    # yahi-rose-indigo: #11162B #4D4DA4 #CC4764 #D6CD39 #E2E0E1
    c_night, c_indigo, c_rose, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.15
    bass, mid, high = 0.62, 0.54, 0.58

    # Night sky gradient
    col = mix(c_indigo * 0.72, c_night, smoothstep(-0.18, 0.48, py))

    # Stars
    for sx, sy, sr, ph in [
        (-0.62, 0.34, 0.008, 0.2), (-0.42, 0.26, 0.006, 1.4), (-0.25, 0.39, 0.007, 2.7),
        (0.18, 0.36, 0.007, 0.9), (0.38, 0.29, 0.009, 3.1), (0.58, 0.38, 0.006, 2.0),
        (0.49, 0.17, 0.006, 4.2), (-0.54, 0.15, 0.005, 5.1),
    ]:
        tw = 0.55 + 0.45 * np.sin(t * 2.5 + ph + high * 1.4)
        col = mix(col, c_cream, smoothstep(sr * 1.4, sr * 0.3, np.hypot(px - sx, py - sy)) * tw)

    # Sweeping golden beam from lantern room at (0.0, 0.13)
    lx, ly = 0.0, 0.13
    dx, dy = px - lx, py - ly
    dist = np.hypot(dx, dy)
    ang = np.arctan2(dy, dx)
    sweep = 0.28 * np.sin(t * 0.95)
    spread = 0.17 + 0.06 * bass
    b_right = smoothstep(spread, spread * 0.2, np.abs(ang - sweep))
    b_left = smoothstep(spread, spread * 0.2, np.abs(np.abs(ang) - (np.pi - sweep * 0.5)))
    fade = smoothstep(0.95, 0.08, dist) * smoothstep(0.02, 0.07, dist)
    beam = np.clip((b_right + b_left * 0.72) * fade, 0.0, 1.0)
    col = mix(col, c_gold, beam * 0.68)

    # Night sea with gentle wave shimmer
    sea_line = -0.22 + 0.015 * np.sin(px * 7.5 + t * 1.8)
    in_sea = py < sea_line
    sea_col = mix(c_night * 0.9, c_indigo * 0.85, smoothstep(-0.50, sea_line, py))
    wave = smoothstep(0.76, 0.95, np.sin(px * 18.0 + t * 2.2 + np.sin(py * 38.0) * 1.4))
    shimmer = np.exp(-np.abs(px) * 2.2) * (0.4 + 0.6 * mid)
    sea_col = mix(sea_col, c_gold, wave * shimmer * 0.52)
    sea_col = mix(sea_col, c_cream, wave * 0.14)
    col = np.where(in_sea[..., None], sea_col, col)

    # Dark rock mound
    rock = smoothstep(1.03, 0.97, np.hypot(px / 0.26, (py + 0.25) / 0.12))
    col = mix(col, c_night, rock)

    # Striped lighthouse tower
    in_tower = (py > -0.20) & (py < 0.10)
    half_w = mix(0.078, 0.048, np.clip((py + 0.20) / 0.30, 0.0, 1.0))
    tower_mask = np.where(in_tower, smoothstep(half_w + 0.005, half_w - 0.005, np.abs(px)), 0.0)
    stripe = (np.floor((py + 0.20) / 0.06) % 2) < 0.5
    tower_col = np.where(stripe[..., None], c_rose, c_cream)
    col = mix(col, tower_col, tower_mask)

    # Lantern house & roof cap
    balcony = smoothstep(0.008, 0.002, np.maximum(np.abs(px) - 0.064, np.abs(py - 0.10) - 0.011))
    lantern = smoothstep(0.008, 0.002, np.maximum(np.abs(px) - 0.036, np.abs(py - 0.135) - 0.030))
    roof_d = (np.abs(px) / 0.056) + (np.maximum(py - 0.165, 0.0) / 0.048)
    roof = np.where(py >= 0.162, smoothstep(1.04, 0.92, roof_d), 0.0)
    col = mix(col, c_night, balcony)
    col = mix(col, c_gold, lantern)
    col = mix(col, c_rose, roof)
    return np.clip(col, 0.0, 1.0)


def render_night_sky_tide(pal):
    # teri-dusk: #EDE8DB #5C41C0 #40284C #E74562 #160C18
    c_cream, c_violet, c_plum, c_coral, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.4
    bass, mid, high = 0.58, 0.55, 0.60

    col = mix(c_plum, c_ink, smoothstep(-0.08, 0.50, py))

    # Twinkling sky stars
    for i, (sx, sy, sr) in enumerate([
        (-0.60, 0.36, 0.008), (-0.36, 0.29, 0.006), (-0.12, 0.40, 0.007),
        (0.10, 0.28, 0.005), (0.52, 0.35, 0.007), (0.64, 0.20, 0.006),
        (-0.48, 0.16, 0.005), (-0.22, 0.21, 0.006),
    ]):
        tw = 0.55 + 0.45 * np.sin(t * 2.2 + i * 1.7 + high)
        col = mix(col, c_cream, smoothstep(sr * 1.5, sr * 0.2, np.hypot(px - sx, py - sy)) * tw)

    # Soft halo + crisp crescent moon on upper right
    mx, my = 0.30, 0.22
    mr = np.hypot(px - mx, py - my)
    col = mix(col, c_violet, np.exp(-mr * 5.2) * 0.38)
    moon_outer = smoothstep(0.128, 0.118, mr)
    moon_cut = smoothstep(0.115, 0.105, np.hypot(px - (mx + 0.048), py - (my + 0.022)))
    crescent = moon_outer * (1.0 - moon_cut)
    col = mix(col, c_cream, crescent)

    # Five layered rolling tide swells
    layers = [
        (0.03, 4.2, 0.9, 0.048, c_violet * 0.85),
        (-0.07, 5.0, 2.0, 0.052, c_coral),
        (-0.17, 6.2, 3.1, 0.046, c_violet),
        (-0.27, 7.1, 4.3, 0.042, c_plum),
        (-0.37, 8.2, 5.5, 0.036, c_ink),
    ]
    for idx, (base_y, freq, ph, amp, wcol) in enumerate(layers):
        wave_y = base_y + (amp + 0.015 * bass) * np.sin(px * freq + t * (1.1 + idx * 0.15) + ph)
        wave_y += 0.014 * np.cos(px * (freq * 1.9) - t * 1.4)
        mask = smoothstep(wave_y + 0.008, wave_y - 0.008, py)
        crest = smoothstep(0.014, 0.002, np.abs(py - wave_y)) * mask
        col = mix(col, wcol, mask)
        col = mix(col, c_cream, crest * (0.28 + 0.25 * mid))
    return np.clip(col, 0.0, 1.0)


def render_warm_sun_petals(pal):
    # psych-heat: #261811 #F61D77 #F26723 #E3D676 #F6EAD2
    c_bg, c_pink, c_orange, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.25
    bass, mid = 0.62, 0.56
    r = np.hypot(px, py)
    ang = np.arctan2(py, px)

    col = np.broadcast_to(c_bg, (H, W, 3)).copy()
    col = mix(col, c_orange * 0.35, np.exp(-r * 2.8) * 0.45)

    # Back petal ring (10 hot-pink petals)
    n_back = 10.0
    a1 = ang - t * 0.32
    lobe1 = 0.5 + 0.5 * np.cos(a1 * n_back)
    rad1 = 0.20 + (0.21 + 0.04 * bass) * np.power(np.clip(lobe1, 0.0, 1.0), 0.72)
    m1 = smoothstep(rad1 + 0.012, rad1 - 0.010, r)
    col = mix(col, c_pink, m1)

    # Mid petal ring (10 tangerine petals offset half a turn)
    a2 = ang + t * 0.25 + np.pi / n_back
    lobe2 = 0.5 + 0.5 * np.cos(a2 * n_back)
    rad2 = 0.14 + (0.17 + 0.03 * mid) * np.power(np.clip(lobe2, 0.0, 1.0), 0.78)
    m2 = smoothstep(rad2 + 0.010, rad2 - 0.008, r)
    col = mix(col, c_orange, m2)

    # Inner petal ring (8 butter-gold petals)
    a3 = ang - t * 0.55
    lobe3 = 0.5 + 0.5 * np.cos(a3 * 8.0)
    rad3 = 0.10 + (0.10 + 0.025 * bass) * np.power(np.clip(lobe3, 0.0, 1.0), 0.8)
    m3 = smoothstep(rad3 + 0.009, rad3 - 0.008, r)
    col = mix(col, c_gold, m3)

    # Cream sun center + dark ring outline
    center = smoothstep(0.088, 0.076, r)
    ring = smoothstep(0.010, 0.003, np.abs(r - 0.095))
    col = mix(col, c_bg, ring * 0.85)
    col = mix(col, c_cream, center)
    return np.clip(col, 0.0, 1.0)


def render_mint_pond_pads(pal):
    # flower-teal: #347A83 #EA5B34 #32AFC2 #FFFFFF #030303
    c_deep, c_coral, c_mint, c_white, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.6
    bass, mid = 0.58, 0.54
    r_center = np.hypot(px, py)

    col = mix(c_deep * 0.88, c_deep, smoothstep(0.85, 0.0, r_center))

    # Expanding water ripple rings
    for ox, oy, ph in [(-0.22, -0.05, 0.0), (0.26, 0.10, 1.4), (0.04, -0.22, 2.8)]:
        rr = np.hypot(px - ox, py - oy)
        wave = np.sin(rr * 26.0 - t * 3.0 + ph)
        ring = smoothstep(0.75, 0.96, wave) * smoothstep(0.60, 0.08, rr)
        col = mix(col, c_white, ring * (0.34 + 0.18 * mid))

    # Notched lily pads
    pads = [
        (-0.34, -0.08, 0.19, 0.65),
        (0.32, 0.09, 0.21, 2.45),
        (0.04, -0.24, 0.14, 4.10),
        (-0.08, 0.25, 0.13, 5.20),
    ]
    for i, (ox, oy, rad, notch_ang) in enumerate(pads):
        dx = px - (ox + 0.015 * np.sin(t * 0.9 + i))
        dy = py - (oy + 0.012 * np.cos(t * 0.8 + i))
        d = np.hypot(dx, dy)
        a = np.arctan2(dy, dx)
        da = np.abs(np.arctan2(np.sin(a - notch_ang), np.cos(a - notch_ang)))
        pad = smoothstep(rad + 0.008, rad - 0.006, d) * smoothstep(0.18, 0.30, da)
        shadow = smoothstep(rad + 0.018, rad - 0.004, np.hypot(dx - 0.012, dy + 0.014)) * smoothstep(0.18, 0.30, da)
        col = mix(col, c_ink, shadow * 0.22)
        col = mix(col, c_mint, pad)
        vein = pad * smoothstep(0.018, 0.004, np.abs(np.sin((a - notch_ang) * 4.5)) * d) * smoothstep(0.02, rad * 0.9, d)
        col = mix(col, c_deep, vein * 0.38)

    # Bright coral lotus blossom resting near center-left
    bx, by = -0.18, 0.04
    bd = np.hypot(px - bx, py - by)
    ba = np.arctan2(py - by, px - bx)
    petal = 0.048 + (0.068 + 0.018 * bass) * np.power(np.clip(0.5 + 0.5 * np.cos(ba * 7.0 + t * 0.4), 0.0, 1.0), 0.75)
    col = mix(col, c_coral, smoothstep(petal + 0.007, petal - 0.006, bd))
    col = mix(col, c_white, smoothstep(0.030, 0.020, bd))
    return np.clip(col, 0.0, 1.0)


def render_plum_tape_reels(pal):
    # plum-butter: #F6E27A #4B1D3F #E74562 #4B1D3F
    c_butter, c_plum, c_coral, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:4]]
    u, v, px, py, _ = make_grid()
    t = 1.5
    bass, mid = 0.60, 0.55

    col = np.broadcast_to(c_butter, (H, W, 3)).copy()

    # Outer deck frame
    box_d = np.maximum(np.abs(px) - 0.56, np.abs(py) - 0.31)
    border = smoothstep(0.014, 0.004, np.abs(box_d))
    col = mix(col, c_plum, border)

    # Connecting coral tape ribbon loop drooping beneath the reels
    rx_l, rx_r, ry = -0.27, 0.27, 0.02
    in_span = (px > rx_l) & (px < rx_r)
    sag = -0.19 - 0.035 * np.cos((px / 0.27) * (np.pi * 0.5)) - 0.02 * bass * np.sin(t * 2.2)
    tape_top = smoothstep(0.014, 0.005, np.abs(py - (ry + 0.165)))
    tape_bot = smoothstep(0.016, 0.005, np.abs(py - sag))
    col = mix(col, c_coral, np.where(in_span, np.clip(tape_top + tape_bot, 0.0, 1.0), 0.0))

    # Two spinning reels
    for idx, rx in enumerate([rx_l, rx_r]):
        dx, dy = px - rx, py - ry
        d = np.hypot(dx, dy)
        ang = np.arctan2(dy, dx) + t * (1.25 + 0.35 * mid) * (1.0 if idx == 0 else -1.0)
        reel = smoothstep(0.205, 0.195, d)
        rim = smoothstep(0.014, 0.005, np.abs(d - 0.175))
        hub = smoothstep(0.068, 0.060, d)
        spokes = smoothstep(0.28, 0.42, np.cos(ang * 3.0)) * smoothstep(0.075, 0.095, d) * smoothstep(0.165, 0.145, d)
        col = mix(col, c_plum, reel)
        col = mix(col, c_coral, rim * reel)
        col = mix(col, c_butter, spokes)
        col = mix(col, c_butter, hub)
        col = mix(col, c_ink, smoothstep(0.032, 0.024, d))

    # Subtle status dot bar along bottom
    for b in range(5):
        bx = -0.14 + b * 0.07
        bd = np.hypot(px - bx, py + 0.255)
        col = mix(col, c_coral if b % 2 == 0 else c_plum, smoothstep(0.016, 0.010, bd))
    return np.clip(col, 0.0, 1.0)


def render_paper_hill_moon(pal):
    # room-riso: #D4BC9D #1F1B90 #B67261 #626853 #0F0D12
    c_paper, c_blue, c_clay, c_sage, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.1
    bass, mid = 0.56, 0.52

    col = np.broadcast_to(c_paper, (H, W, 3)).copy()
    # Gentle print dot grain
    grain = np.sin(px * 260.0) * np.cos(py * 240.0) * 0.018
    col = np.clip(col + grain[..., None], 0.0, 1.0)

    # Big royal-blue moon disk on upper-left
    mx, my = -0.26, 0.19
    mr = np.hypot(px - mx, py - my)
    col = mix(col, c_blue, smoothstep(0.175, 0.165, mr))

    # Small dotted stars on upper right
    for i, (sx, sy) in enumerate([(0.12, 0.30), (0.31, 0.22), (0.48, 0.33), (0.58, 0.15), (0.20, 0.14)]):
        r = 0.011 + 0.004 * np.sin(t * 2.0 + i)
        col = mix(col, c_ink, smoothstep(r + 0.004, r - 0.003, np.hypot(px - sx, py - sy)) * 0.85)

    # Layered cut-paper hills
    h1 = 0.02 + 0.08 * np.sin(px * 2.6 - 0.6 + t * 0.22) + 0.012 * bass
    h2 = -0.11 + 0.075 * np.sin(px * 3.1 + 1.4 - t * 0.28) + 0.015 * mid
    h3 = -0.25 + 0.065 * np.cos(px * 3.8 + 0.3 + t * 0.35) + 0.010 * bass

    m1 = smoothstep(h1 + 0.007, h1 - 0.007, py)
    m2 = smoothstep(h2 + 0.007, h2 - 0.007, py)
    m3 = smoothstep(h3 + 0.007, h3 - 0.007, py)

    col = mix(col, c_sage, m1)
    col = mix(col, c_clay, m2)
    col = mix(col, c_blue, m3)

    # Thin ink ridge lines
    r1 = smoothstep(0.007, 0.002, np.abs(py - h1))
    r2 = smoothstep(0.007, 0.002, np.abs(py - h2))
    r3 = smoothstep(0.007, 0.002, np.abs(py - h3))
    col = mix(col, c_ink, np.clip(r1 + r2 + r3, 0.0, 1.0) * 0.65)
    return np.clip(col, 0.0, 1.0)


ITEMS = [
    {
        "slug": "harbor-beacon-sweep",
        "name": "Harbor Beacon Sweep",
        "description": "A striped rose-and-cream lighthouse sweeping a warm golden beam across a calm indigo night sea as the music plays.",
        "palette": "yahi-rose-indigo",
        "reference_loop": "teri-aankhon-mein-moon-lake",
        "tags": ["lighthouse", "night", "sea", "beam", "audio-reactive"],
        "renderer": render_swaying_lighthouse_beam,
        "field_code": """param float speed = 0.95 [0.1, 3.0];
param float beam_width = 0.17 [0.06, 0.45];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float sweep = 0.28 * sin(t * speed);
float ang = atan(p.y - 0.13, p.x);
float dist = length(p - vec2(0.0, 0.13));
float w = beam_width + 0.06 * audio_bass;
float b1 = smoothstep(w, w * 0.2, abs(ang - sweep));
float b2 = smoothstep(w, w * 0.2, abs(abs(ang) - (3.14159 - sweep * 0.5)));
float beam = clamp((b1 + b2 * 0.72) * smoothstep(0.95, 0.08, dist), 0.0, 1.0);
vec3 sky = mix(vec3(0.302, 0.302, 0.643) * 0.72, vec3(0.067, 0.086, 0.169), smoothstep(-0.18, 0.48, p.y));
vec3 col = mix(sky, vec3(0.839, 0.804, 0.224), beam * 0.68);
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cNight = {c0};
        vec3 cIndigo = {c1};
        vec3 cRose = {c2};
        vec3 cGold = {c3};
        vec3 cCream = {c4};
        col = mix(cIndigo * 0.72, cNight, smoothstep(-0.18, 0.48, p.y));
        vec2 lp = p - vec2(0.0, 0.13);
        float dist = length(lp);
        float ang = atan(lp.y, lp.x);
        float sweep = 0.28 * sin(t * 0.95);
        float spread = 0.17 + 0.06 * audio_bass;
        float bR = smoothstep(spread, spread * 0.2, abs(ang - sweep));
        float bL = smoothstep(spread, spread * 0.2, abs(abs(ang) - (3.14159 - sweep * 0.5)));
        float fade = smoothstep(0.95, 0.08, dist) * smoothstep(0.02, 0.07, dist);
        float beam = clamp((bR + bL * 0.72) * fade, 0.0, 1.0);
        col = mix(col, cGold, beam * 0.68);
        float s1 = smoothstep(0.012, 0.002, length(p - vec2(-0.56, 0.32))) * (0.55 + 0.45 * sin(t * 2.5 + audio_high));
        float s2 = smoothstep(0.010, 0.002, length(p - vec2(0.42, 0.30))) * (0.55 + 0.45 * sin(t * 2.8 + 1.8));
        float s3 = smoothstep(0.011, 0.002, length(p - vec2(-0.22, 0.39))) * (0.55 + 0.45 * sin(t * 2.1 + 3.2));
        col = mix(col, cCream, clamp(s1 + s2 + s3, 0.0, 1.0));
        float seaLine = -0.22 + 0.015 * sin(p.x * 7.5 + t * 1.8);
        if (p.y < seaLine) {
          vec3 sea = mix(cNight * 0.9, cIndigo * 0.85, smoothstep(-0.50, seaLine, p.y));
          float wave = smoothstep(0.76, 0.95, sin(p.x * 18.0 + t * 2.2 + sin(p.y * 38.0) * 1.4));
          float shim = exp(-abs(p.x) * 2.2) * (0.4 + 0.6 * audio_mid);
          sea = mix(sea, cGold, wave * shim * 0.52);
          sea = mix(sea, cCream, wave * 0.14);
          col = sea;
        }
        float rock = smoothstep(1.03, 0.97, length(vec2(p.x / 0.26, (p.y + 0.25) / 0.12)));
        col = mix(col, cNight, rock);
        if (p.y > -0.20 && p.y < 0.10) {
          float hw = mix(0.078, 0.048, clamp((p.y + 0.20) / 0.30, 0.0, 1.0));
          float tm = smoothstep(hw + 0.005, hw - 0.005, abs(p.x));
          vec3 tCol = (mod(floor((p.y + 0.20) / 0.06), 2.0) < 0.5) ? cRose : cCream;
          col = mix(col, tCol, tm);
        }
        float bal = smoothstep(0.008, 0.002, max(abs(p.x) - 0.064, abs(p.y - 0.10) - 0.011));
        float lan = smoothstep(0.008, 0.002, max(abs(p.x) - 0.036, abs(p.y - 0.135) - 0.030));
        float roofD = abs(p.x) / 0.056 + max(p.y - 0.165, 0.0) / 0.048;
        float roof = (p.y >= 0.162) ? smoothstep(1.04, 0.92, roofD) : 0.0;
        col = mix(col, cNight, bal);
        col = mix(col, cGold, lan);
        col = mix(col, cRose, roof);""",
    },
    {
        "slug": "dusk-wave-crescent",
        "name": "Dusk Wave Crescent",
        "description": "Layered violet and coral ocean swells rolling under a crisp cream crescent moon and softly twinkling stars.",
        "palette": "teri-dusk",
        "reference_loop": "teri-aankhon-mein-moon-tears",
        "tags": ["moon", "waves", "tide", "dusk", "audio-reactive"],
        "renderer": render_night_sky_tide,
        "field_code": """param float tide_speed = 1.1 [0.2, 3.0];
param float swell_height = 0.05 [0.01, 0.12];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 col = mix(vec3(0.251, 0.157, 0.298), vec3(0.086, 0.047, 0.094), smoothstep(-0.08, 0.50, p.y));
float mOuter = smoothstep(0.128, 0.118, length(p - vec2(0.30, 0.22)));
float mCut = smoothstep(0.115, 0.105, length(p - vec2(0.348, 0.242)));
col = mix(col, vec3(0.929, 0.910, 0.859), mOuter * (1.0 - mCut));
float w1 = -0.07 + (swell_height + 0.015 * audio_bass) * sin(p.x * 5.0 + t * tide_speed);
col = mix(col, vec3(0.906, 0.271, 0.384), smoothstep(w1 + 0.008, w1 - 0.008, p.y));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cCream = {c0};
        vec3 cViolet = {c1};
        vec3 cPlum = {c2};
        vec3 cCoral = {c3};
        vec3 cInk = {c4};
        col = mix(cPlum, cInk, smoothstep(-0.08, 0.50, p.y));
        float st1 = smoothstep(0.011, 0.002, length(p - vec2(-0.56, 0.34))) * (0.55 + 0.45 * sin(t * 2.2 + audio_high));
        float st2 = smoothstep(0.009, 0.002, length(p - vec2(-0.30, 0.28))) * (0.55 + 0.45 * sin(t * 2.6 + 1.5));
        float st3 = smoothstep(0.010, 0.002, length(p - vec2(-0.08, 0.40))) * (0.55 + 0.45 * sin(t * 1.9 + 3.0));
        col = mix(col, cCream, clamp(st1 + st2 + st3, 0.0, 1.0));
        vec2 mp = p - vec2(0.30, 0.22);
        float mr = length(mp);
        col = mix(col, cViolet, exp(-mr * 5.2) * 0.38);
        float mOut = smoothstep(0.128, 0.118, mr);
        float mCut = smoothstep(0.115, 0.105, length(p - vec2(0.348, 0.242)));
        col = mix(col, cCream, mOut * (1.0 - mCut));
        for (int i = 0; i < 5; i++) {
          float fi = float(i);
          float by = 0.03 - fi * 0.10;
          float fq = 4.2 + fi * 1.0;
          float wy = by + (0.044 + 0.015 * audio_bass) * sin(p.x * fq + t * (1.1 + fi * 0.15) + fi * 1.1 + 0.9);
          wy += 0.014 * cos(p.x * fq * 1.9 - t * 1.4);
          float mask = smoothstep(wy + 0.008, wy - 0.008, p.y);
          float crest = smoothstep(0.014, 0.002, abs(p.y - wy)) * mask;
          vec3 wc = cInk;
          if (i == 0) wc = cViolet * 0.85;
          else if (i == 1) wc = cCoral;
          else if (i == 2) wc = cViolet;
          else if (i == 3) wc = cPlum;
          col = mix(col, wc, mask);
          col = mix(col, cCream, crest * (0.28 + 0.25 * audio_mid));
        }""",
    },
    {
        "slug": "warm-sun-petals",
        "name": "Warm Sun Petals",
        "description": "Layered pink, tangerine, and butter-gold flower petals turning slowly around a cream sun center that blooms with the bass.",
        "palette": "psych-heat",
        "reference_loop": "taste-beating-heart-grows-a-flowering-tr",
        "tags": ["flower", "petals", "sun", "warm", "audio-reactive"],
        "renderer": render_warm_sun_petals,
        "field_code": """param float spin = 0.32 [0.05, 1.5];
param float bloom = 0.21 [0.08, 0.35];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float r = length(p);
float ang = atan(p.y, p.x);
float lobe = 0.5 + 0.5 * cos((ang - t * spin) * 10.0);
float rad = 0.20 + (bloom + 0.04 * audio_bass) * pow(max(lobe, 0.0), 0.72);
vec3 col = mix(vec3(0.149, 0.094, 0.067), vec3(0.965, 0.114, 0.467), smoothstep(rad + 0.012, rad - 0.010, r));
col = mix(col, vec3(0.965, 0.918, 0.824), smoothstep(0.088, 0.076, r));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cBg = {c0};
        vec3 cPink = {c1};
        vec3 cOrange = {c2};
        vec3 cGold = {c3};
        vec3 cCream = {c4};
        float r = length(p);
        float ang = atan(p.y, p.x);
        col = mix(cBg, cOrange * 0.35, exp(-r * 2.8) * 0.45);
        float l1 = 0.5 + 0.5 * cos((ang - t * 0.32) * 10.0);
        float r1 = 0.20 + (0.21 + 0.04 * audio_bass) * pow(max(l1, 0.0), 0.72);
        col = mix(col, cPink, smoothstep(r1 + 0.012, r1 - 0.010, r));
        float l2 = 0.5 + 0.5 * cos((ang + t * 0.25 + 0.31416) * 10.0);
        float r2 = 0.14 + (0.17 + 0.03 * audio_mid) * pow(max(l2, 0.0), 0.78);
        col = mix(col, cOrange, smoothstep(r2 + 0.010, r2 - 0.008, r));
        float l3 = 0.5 + 0.5 * cos((ang - t * 0.55) * 8.0);
        float r3 = 0.10 + (0.10 + 0.025 * audio_bass) * pow(max(l3, 0.0), 0.8);
        col = mix(col, cGold, smoothstep(r3 + 0.009, r3 - 0.008, r));
        float ring = smoothstep(0.010, 0.003, abs(r - 0.095));
        col = mix(col, cBg, ring * 0.85);
        col = mix(col, cCream, smoothstep(0.088, 0.076, r));""",
    },
    {
        "slug": "mint-pond-pads",
        "name": "Mint Pond Pads",
        "description": "Gentle white water ripples spreading around drifting mint lily pads and a bright coral blossom.",
        "palette": "flower-teal",
        "reference_loop": "snap-2026-12-19-alpha-jelly-bell-n",
        "tags": ["pond", "ripples", "lily", "calm", "audio-reactive"],
        "renderer": render_mint_pond_pads,
        "field_code": """param float ripple_speed = 3.0 [0.5, 6.0];
param float ripple_scale = 26.0 [10.0, 50.0];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float rr = length(p - vec2(-0.22, -0.05));
float ring = smoothstep(0.75, 0.96, sin(rr * ripple_scale - t * ripple_speed)) * smoothstep(0.60, 0.08, rr);
vec3 col = mix(vec3(0.204, 0.478, 0.514), vec3(1.0), ring * (0.34 + 0.18 * audio_mid));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cDeep = {c0};
        vec3 cCoral = {c1};
        vec3 cMint = {c2};
        vec3 cWhite = {c3};
        vec3 cInk = {c4};
        col = mix(cDeep * 0.88, cDeep, smoothstep(0.85, 0.0, length(p)));
        float rr1 = length(p - vec2(-0.22, -0.05));
        float rr2 = length(p - vec2(0.26, 0.10));
        float rr3 = length(p - vec2(0.04, -0.22));
        float rg = 0.0;
        rg += smoothstep(0.75, 0.96, sin(rr1 * 26.0 - t * 3.0)) * smoothstep(0.60, 0.08, rr1);
        rg += smoothstep(0.75, 0.96, sin(rr2 * 26.0 - t * 3.0 + 1.4)) * smoothstep(0.60, 0.08, rr2);
        rg += smoothstep(0.75, 0.96, sin(rr3 * 26.0 - t * 3.0 + 2.8)) * smoothstep(0.60, 0.08, rr3);
        col = mix(col, cWhite, clamp(rg, 0.0, 1.0) * (0.34 + 0.18 * audio_mid));
        for (int i = 0; i < 4; i++) {
          vec2 c = vec2(-0.34, -0.08);
          float rad = 0.19;
          float nA = 0.65;
          if (i == 1) { c = vec2(0.32, 0.09); rad = 0.21; nA = 2.45; }
          else if (i == 2) { c = vec2(0.04, -0.24); rad = 0.14; nA = 4.10; }
          else if (i == 3) { c = vec2(-0.08, 0.25); rad = 0.13; nA = 5.20; }
          float fi = float(i);
          vec2 d = p - (c + vec2(0.015 * sin(t * 0.9 + fi), 0.012 * cos(t * 0.8 + fi)));
          float dist = length(d);
          float a = atan(d.y, d.x);
          float da = abs(atan(sin(a - nA), cos(a - nA)));
          float pad = smoothstep(rad + 0.008, rad - 0.006, dist) * smoothstep(0.18, 0.30, da);
          float sh = smoothstep(rad + 0.018, rad - 0.004, length(d - vec2(0.012, -0.014))) * smoothstep(0.18, 0.30, da);
          col = mix(col, cInk, sh * 0.22);
          col = mix(col, cMint, pad);
          float vein = pad * smoothstep(0.018, 0.004, abs(sin((a - nA) * 4.5)) * dist) * smoothstep(0.02, rad * 0.9, dist);
          col = mix(col, cDeep, vein * 0.38);
        }
        vec2 bp = p - vec2(-0.18, 0.04);
        float bd = length(bp);
        float ba = atan(bp.y, bp.x);
        float pet = 0.048 + (0.068 + 0.018 * audio_bass) * pow(max(0.5 + 0.5 * cos(ba * 7.0 + t * 0.4), 0.0), 0.75);
        col = mix(col, cCoral, smoothstep(pet + 0.007, pet - 0.006, bd));
        col = mix(col, cWhite, smoothstep(0.030, 0.020, bd));""",
    },
    {
        "slug": "plum-tape-reels",
        "name": "Plum Tape Reels",
        "description": "Two deep plum tape reels spinning on a butter-yellow card while a coral tape loop bounces with the beat.",
        "palette": "plum-butter",
        "reference_loop": "taste-five-serpents-braid-a-turning-mand",
        "tags": ["tape", "reels", "retro", "music", "audio-reactive"],
        "renderer": render_plum_tape_reels,
        "field_code": """param float spin_speed = 1.25 [0.2, 4.0];
param float tape_sag = 0.19 [0.08, 0.32];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 col = vec3(0.965, 0.886, 0.478);
float dl = length(p - vec2(-0.27, 0.02));
float dr = length(p - vec2(0.27, 0.02));
col = mix(col, vec3(0.294, 0.114, 0.247), smoothstep(0.205, 0.195, min(dl, dr)));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cButter = {c0};
        vec3 cPlum = {c1};
        vec3 cCoral = {c2};
        vec3 cInk = {c3};
        col = cButter;
        float boxD = max(abs(p.x) - 0.56, abs(p.y) - 0.31);
        col = mix(col, cPlum, smoothstep(0.014, 0.004, abs(boxD)));
        if (p.x > -0.27 && p.x < 0.27) {
          float sag = -0.19 - 0.035 * cos((p.x / 0.27) * 1.5708) - 0.02 * audio_bass * sin(t * 2.2);
          float topT = smoothstep(0.014, 0.005, abs(p.y - 0.185));
          float botT = smoothstep(0.016, 0.005, abs(p.y - sag));
          col = mix(col, cCoral, clamp(topT + botT, 0.0, 1.0));
        }
        for (int i = 0; i < 2; i++) {
          float rx = (i == 0) ? -0.27 : 0.27;
          float dir = (i == 0) ? 1.0 : -1.0;
          vec2 dp = p - vec2(rx, 0.02);
          float d = length(dp);
          float ang = atan(dp.y, dp.x) + t * (1.25 + 0.35 * audio_mid) * dir;
          float reel = smoothstep(0.205, 0.195, d);
          float rim = smoothstep(0.014, 0.005, abs(d - 0.175));
          float hub = smoothstep(0.068, 0.060, d);
          float sp = smoothstep(0.28, 0.42, cos(ang * 3.0)) * smoothstep(0.075, 0.095, d) * smoothstep(0.165, 0.145, d);
          col = mix(col, cPlum, reel);
          col = mix(col, cCoral, rim * reel);
          col = mix(col, cButter, sp);
          col = mix(col, cButter, hub);
          col = mix(col, cInk, smoothstep(0.032, 0.024, d));
        }
        for (int b = 0; b < 5; b++) {
          float bx = -0.14 + float(b) * 0.07;
          float bd = length(p - vec2(bx, -0.255));
          vec3 dc = (mod(float(b), 2.0) < 0.5) ? cCoral : cPlum;
          col = mix(col, dc, smoothstep(0.016, 0.010, bd));
        }""",
    },
    {
        "slug": "paper-hill-moon",
        "name": "Paper Hill Moon",
        "description": "Soft sage, clay, and royal-blue cut-paper hills swaying beneath a big indigo moon on a warm sand print.",
        "palette": "room-riso",
        "reference_loop": "teri-aankhon-mein-parda",
        "tags": ["hills", "paper", "moon", "print", "audio-reactive"],
        "renderer": render_paper_hill_moon,
        "field_code": """param float hill_drift = 0.28 [0.05, 1.5];
param float moon_size = 0.17 [0.08, 0.28];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 col = vec3(0.831, 0.737, 0.616);
col = mix(col, vec3(0.122, 0.106, 0.565), smoothstep(moon_size + 0.005, moon_size - 0.005, length(p - vec2(-0.26, 0.19))));
float h1 = 0.02 + 0.08 * sin(p.x * 2.6 - 0.6 + t * hill_drift) + 0.012 * audio_bass;
col = mix(col, vec3(0.384, 0.408, 0.325), smoothstep(h1 + 0.007, h1 - 0.007, p.y));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cPaper = {c0};
        vec3 cBlue = {c1};
        vec3 cClay = {c2};
        vec3 cSage = {c3};
        vec3 cInk = {c4};
        col = cPaper;
        col += sin(p.x * 260.0) * cos(p.y * 240.0) * 0.018;
        col = mix(col, cBlue, smoothstep(0.175, 0.165, length(p - vec2(-0.26, 0.19))));
        float d1 = smoothstep(0.015, 0.008, length(p - vec2(0.12, 0.30))) * (0.65 + 0.35 * sin(t * 2.0));
        float d2 = smoothstep(0.014, 0.007, length(p - vec2(0.31, 0.22))) * (0.65 + 0.35 * sin(t * 2.2 + 1.0));
        float d3 = smoothstep(0.015, 0.008, length(p - vec2(0.48, 0.33))) * (0.65 + 0.35 * sin(t * 1.9 + 2.0));
        float d4 = smoothstep(0.013, 0.006, length(p - vec2(0.58, 0.15))) * (0.65 + 0.35 * sin(t * 2.4 + 3.0));
        col = mix(col, cInk, clamp(d1 + d2 + d3 + d4, 0.0, 1.0) * 0.85);
        float h1 = 0.02 + 0.08 * sin(p.x * 2.6 - 0.6 + t * 0.22) + 0.012 * audio_bass;
        float h2 = -0.11 + 0.075 * sin(p.x * 3.1 + 1.4 - t * 0.28) + 0.015 * audio_mid;
        float h3 = -0.25 + 0.065 * cos(p.x * 3.8 + 0.3 + t * 0.35) + 0.010 * audio_bass;
        col = mix(col, cSage, smoothstep(h1 + 0.007, h1 - 0.007, p.y));
        col = mix(col, cClay, smoothstep(h2 + 0.007, h2 - 0.007, p.y));
        col = mix(col, cBlue, smoothstep(h3 + 0.007, h3 - 0.007, p.y));
        float r1 = smoothstep(0.007, 0.002, abs(p.y - h1));
        float r2 = smoothstep(0.007, 0.002, abs(p.y - h2));
        float r3 = smoothstep(0.007, 0.002, abs(p.y - h3));
        col = mix(col, cInk, clamp(r1 + r2 + r3, 0.0, 1.0) * 0.65);""",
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
