#!/usr/bin/env python3
"""Generate batch 2 of original Infinite library patches & audio-reactive WebGL embeds.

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


def render_ember_lantern_glow(pal):
    # psych-heat: #261811 #F61D77 #F26723 #E3D676 #F6EAD2
    c_bg, c_pink, c_orange, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.9
    bass, mid, high = 0.62, 0.55, 0.52
    col = np.broadcast_to(c_bg, (H, W, 3)).copy()

    r = np.hypot(px, py)
    halo = np.exp(-r * 3.4) * (0.48 + 0.14 * bass)
    col = mix(col, c_pink, np.clip(halo * 0.55, 0.0, 1.0))

    # Layered candle flame teardrop swaying gently
    sway = 0.04 * np.sin(t * 1.9) * smoothstep(-0.22, 0.25, py)
    qx = px - sway
    qy = py + 0.05
    taper = np.clip(1.0 - (qy + 0.18) * 2.1, 0.18, 1.45)
    d_outer = np.hypot(qx / (0.18 * taper), qy / 0.28)
    d_mid = np.hypot(qx / (0.12 * taper), (qy + 0.04) / 0.20)
    d_core = np.hypot(qx / (0.065 * taper), (qy + 0.09) / 0.12)

    col = mix(col, c_pink, smoothstep(1.12, 0.85, d_outer) * 0.82)
    col = mix(col, c_orange, smoothstep(1.02, 0.68, d_mid) * 0.92)
    col = mix(col, c_gold, smoothstep(0.95, 0.52, d_core) * 0.95)
    col = mix(col, c_cream, np.exp(-d_core * d_core * 5.0) * (0.88 + 0.12 * high))

    # Subtle glowing ember sparks rising above
    for i in range(9):
        sx = 0.24 * np.sin(i * 2.7 + t * 0.5)
        sy = ((i * 0.14 + t * 0.16) % 0.85) - 0.36
        sr = 0.008 + 0.006 * (i % 3)
        sd = np.hypot(px - sx, py - sy)
        spark = np.exp(-sd * sd / (sr * sr * 2.2)) * (0.55 + 0.45 * mid)
        col = np.clip(col + c_gold * spark[..., None], 0.0, 1.0)
    return np.clip(col, 0.0, 1.0)


def render_dusk_window_arch(pal):
    # teri-dusk: #EDE8DB #5C41C0 #40284C #E74562 #160C18
    c_paper, c_violet, c_plum, c_rose, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 2.2
    bass, mid = 0.6, 0.54
    col = np.broadcast_to(c_ink, (H, W, 3)).copy()

    # Twilight arch opening
    arch_w = 0.34
    rect_d = np.maximum(np.abs(px) - arch_w, np.abs(py + 0.12) - 0.34)
    circ_d = np.hypot(px, py - 0.08) - arch_w
    arch_d = np.minimum(rect_d, circ_d)
    inside = smoothstep(0.006, -0.006, arch_d)

    # Inside sky gradient with warm dusk ribbon
    sky_t = np.clip((py + 0.4) / 0.85, 0.0, 1.0)
    sky = mix(c_rose, c_violet, smoothstep(0.1, 0.72, sky_t))
    sky = mix(sky, c_paper, np.exp(-((py - 0.12 - 0.03 * np.sin(t * 0.7)) * 7.0) ** 2) * 0.65)

    # Layered cloud bands drifting horizontally
    for idx, (cy, amp, freq, col_c) in enumerate([
        (-0.02, 0.028, 5.5, c_paper),
        (-0.15, 0.022, 4.2, c_plum),
        (-0.27, 0.018, 6.8, c_ink),
    ]):
        band_y = cy + amp * np.sin(px * freq + t * (0.45 + idx * 0.14) + idx * 1.3) * (0.85 + 0.25 * bass)
        fill = smoothstep(band_y + 0.006, band_y - 0.006, py)
        sky = mix(sky, col_c, fill * (0.82 if idx == 0 else 0.92))

    # Moon disc inside arch
    moon_d = np.hypot(px - 0.09, py - 0.21)
    sky = mix(sky, c_paper, smoothstep(0.075, 0.068, moon_d) * (0.9 + 0.1 * mid))

    col = mix(col, sky, inside)
    # Crisp thin cream window rim
    rim = np.exp(-np.abs(arch_d) * 140.0)
    col = np.clip(col + c_paper * rim[..., None] * 0.55, 0.0, 1.0)
    # Subtle outer plum wash
    outer_glow = np.exp(-np.maximum(arch_d, 0.0) * 8.0) * 0.24
    col = np.clip(col + c_violet * outer_glow[..., None], 0.0, 1.0)
    return np.clip(col, 0.0, 1.0)


def render_paper_cloud_drift(pal):
    # room-riso: #D4BC9D #1F1B90 #B67261 #626853 #0F0D12
    c_paper, c_indigo, c_clay, c_olive, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.6
    bass, mid = 0.58, 0.52
    col = np.broadcast_to(c_paper, (H, W, 3)).copy()

    # Warm sun bars behind clouds
    sun_d = np.hypot(px + 0.26, py - 0.18)
    col = mix(col, c_clay, smoothstep(0.24, 0.225, sun_d) * 0.85)

    # Fine riso stipple pattern on paper
    gx = (px * 44.0) % 1.0 - 0.5
    gy = (py * 44.0) % 1.0 - 0.5
    dots = smoothstep(0.22, 0.16, np.hypot(gx, gy))
    col = mix(col, c_ink, dots * 0.08)

    # Layered drifting cloud shapes
    clouds = [
        (0.18, 0.08, 0.22, 0.09, c_indigo, 0.18),
        (-0.22, -0.02, 0.28, 0.11, c_olive, -0.14),
        (0.06, -0.22, 0.42, 0.14, c_indigo, 0.10),
        (-0.18, -0.34, 0.55, 0.13, c_clay, -0.08),
    ]
    for cx, cy, rx, ry, cc, speed in clouds:
        mx = px - cx - 0.06 * np.sin(t * 0.6 + speed * 12.0)
        my = py - cy - 0.015 * np.cos(t * 0.8 + cx * 5.0) * bass
        d1 = np.hypot(mx / rx, my / ry)
        d2 = np.hypot((mx - rx * 0.42) / (rx * 0.62), (my + ry * 0.18) / (ry * 0.72))
        d3 = np.hypot((mx + rx * 0.44) / (rx * 0.56), (my + ry * 0.14) / (ry * 0.68))
        shape = np.minimum(np.minimum(d1, d2), d3)
        mask = smoothstep(1.02, 0.96, shape)
        col = mix(col, cc, mask * 0.92)
        # Offset print shadow edge
        col = mix(col, c_ink, smoothstep(0.99, 0.94, shape) * dots * 0.18 * (0.8 + 0.2 * mid))

    return np.clip(col, 0.0, 1.0)


def render_rose_indigo_compass(pal):
    # yahi-rose-indigo: #11162B #4D4DA4 #CC4764 #D6CD39 #E2E0E1
    c_bg, c_indigo, c_rose, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 2.0
    bass, mid, high = 0.6, 0.55, 0.52
    col = np.broadcast_to(c_bg, (H, W, 3)).copy()

    r = np.hypot(px, py)
    ang = np.arctan2(py, px)

    # Outer soft indigo wash
    col = mix(col, c_indigo, np.exp(-np.abs(r - 0.34) * 9.0) * 0.48)

    # Crisp compass dial rings
    ring1 = np.exp(-np.abs(r - 0.36) * 180.0)
    ring2 = np.exp(-np.abs(r - 0.28) * 200.0)
    col = mix(col, c_cream, np.clip(ring1 * 0.85 + ring2 * 0.45, 0.0, 1.0))

    # 24 radial dial ticks
    tick_band = smoothstep(0.30, 0.31, r) * smoothstep(0.36, 0.35, r)
    ticks = smoothstep(0.88, 0.96, np.abs(np.cos(ang * 12.0))) * tick_band
    col = mix(col, c_gold, ticks * (0.75 + 0.25 * high))

    # Swaying rose & gold pointer needle
    needle_ang = 0.72 * np.sin(t * 0.9) + 0.28 * np.sin(t * 2.1) * bass
    ca, sa = np.cos(-needle_ang), np.sin(-needle_ang)
    nx = px * ca - py * sa
    ny = px * sa + py * ca
    half_w = 0.052 * np.clip(1.0 - np.abs(ny) / 0.31, 0.0, 1.0)
    needle = smoothstep(half_w + 0.005, half_w - 0.003, np.abs(nx)) * smoothstep(0.32, 0.30, np.abs(ny))
    col = mix(col, c_rose, needle * smoothstep(-0.01, 0.01, ny))
    col = mix(col, c_indigo, needle * smoothstep(0.01, -0.01, ny))

    # Center gold pin
    col = mix(col, c_gold, smoothstep(0.036, 0.028, r))
    col = mix(col, c_bg, smoothstep(0.014, 0.010, r) * (0.8 + 0.2 * mid))
    return np.clip(col, 0.0, 1.0)


def render_neon_pulse_rings(pal):
    # neon-hit: #140F16 #F4F1EA #B8FF3C #FF8FD8 #38E8FF
    c_bg, c_cream, c_lime, c_pink, c_sky = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.7
    bass, mid, high = 0.65, 0.56, 0.52
    col = np.broadcast_to(c_bg, (H, W, 3)).copy()

    # Concentric beat rings centered near bottom
    ox, oy = 0.0, -0.34
    r = np.hypot(px - ox, py - oy)
    for idx, (col_r, speed, freq) in enumerate([
        (c_sky, 0.38, 18.0),
        (c_pink, 0.26, 12.0),
        (c_lime, 0.48, 22.0),
    ]):
        wave = np.sin((r - t * speed) * freq + idx * 1.4)
        band = smoothstep(0.84, 0.98, wave) * smoothstep(0.95, 0.12, r)
        col = np.clip(col + col_r * band[..., None] * (0.65 + 0.25 * bass), 0.0, 1.0)

    # Swaying metronome arm
    ang = 0.48 * np.sin(t * 2.1)
    ca, sa = np.cos(-ang), np.sin(-ang)
    qx = px - ox
    qy = py - oy
    rx = qx * ca - qy * sa
    ry = qx * sa + qy * ca
    arm = smoothstep(0.014, 0.008, np.abs(rx)) * smoothstep(0.0, 0.02, ry) * smoothstep(0.72, 0.70, ry)
    col = mix(col, c_cream, arm)

    # Moving weight bob on the arm
    bob_y = 0.46 + 0.06 * np.sin(t * 1.05) * mid
    bob_d = np.hypot(rx, ry - bob_y)
    col = mix(col, c_lime, smoothstep(0.056, 0.048, bob_d))
    col = mix(col, c_pink, smoothstep(0.032, 0.026, bob_d) * (0.85 + 0.15 * high))
    return np.clip(col, 0.0, 1.0)


def render_teal_wave_stripes(pal):
    # flower-teal: #347A83 #EA5B34 #32AFC2 #FFFFFF #030303
    c_teal, c_orange, c_aqua, c_white, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.85
    bass, mid = 0.6, 0.55
    col = np.broadcast_to(c_teal, (H, W, 3)).copy()

    # Flowing curved sea-teal ribbons
    for i in range(6):
        fi = float(i)
        center = -0.36 + fi * 0.145 + 0.042 * np.sin(px * (3.2 + fi * 0.35) + t * (0.8 + fi * 0.12) + fi)
        thick = 0.044 + 0.012 * bass
        stripe = smoothstep(thick, thick - 0.008, np.abs(py - center))
        stripe_col = c_aqua if i % 2 == 0 else c_ink
        col = mix(col, stripe_col, stripe * (0.82 if i % 2 == 0 else 0.24))
        edge = np.exp(-np.abs(np.abs(py - center) - thick) * 140.0)
        col = mix(col, c_white, edge * 0.32)

    # Floating bright orange bubble discs bobbing rhythmically
    bubbles = [
        (-0.34, 0.06, 0.105, 0.0),
        (0.04, 0.16, 0.135, 1.8),
        (0.36, -0.06, 0.095, 3.1),
        (-0.08, -0.21, 0.075, 4.4),
    ]
    for bx, by, br, ph in bubbles:
        cx = bx + 0.025 * np.sin(t * 0.9 + ph)
        cy = by + 0.032 * np.cos(t * 1.2 + ph) * (0.85 + 0.25 * mid)
        d = np.hypot(px - cx, py - cy)
        col = mix(col, c_orange, smoothstep(br + 0.006, br - 0.004, d))
        highlight = np.hypot(px - (cx - br * 0.32), py - (cy + br * 0.32))
        col = mix(col, c_white, smoothstep(br * 0.28, br * 0.16, highlight) * 0.9)
    return np.clip(col, 0.0, 1.0)


ITEMS = [
    {
        "slug": "ember-lantern-glow",
        "name": "Ember Lantern Glow",
        "palette": "psych-heat",
        "reference_loop": "snap-2026-12-19-alpha-ember-flame-n",
        "description": "A warm layered candle flame swaying gently with rising golden sparks, coloured with the Creative Studio psych-heat palette.",
        "tags": ["Pixel", "Warm", "Glow", "Flame", "Audio"],
        "renderer": render_ember_lantern_glow,
        "field_code": """# Ember Lantern Glow (Field Pixel)
# Palette: Creative Studio "psych-heat"
# Reference mood: warm swaying flame with drifting golden sparks
param float sway = 0.04 [0.0, 0.12];
param float glow = 1.0 [0.4, 1.8];
param float speed = 1.9 [0.5, 4.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
bg = vec3(0.149, 0.094, 0.067);
pink = vec3(0.965, 0.114, 0.467);
orange = vec3(0.949, 0.404, 0.137);
gold = vec3(0.890, 0.839, 0.463);
cream = vec3(0.965, 0.918, 0.824);

r = length(p);
col = mix(bg, pink, clamp(exp(-r * 3.4) * 0.28 * glow, 0.0, 1.0));
qx = p.x - sway * sin(t * speed) * smoothstep(-0.22, 0.25, p.y);
qy = p.y + 0.05;
taper = clamp(1.0 - (qy + 0.18) * 2.1, 0.18, 1.45);
dOuter = length(vec2(qx / (0.18 * taper), qy / 0.28));
dMid = length(vec2(qx / (0.12 * taper), (qy + 0.04) / 0.20));
dCore = length(vec2(qx / (0.065 * taper), (qy + 0.09) / 0.12));

col = mix(col, pink, smoothstep(1.12, 0.85, dOuter) * 0.82);
col = mix(col, orange, smoothstep(1.02, 0.68, dMid) * 0.92);
col = mix(col, gold, smoothstep(0.95, 0.52, dCore) * 0.95);
col = mix(col, cream, exp(-dCore * dCore * 5.0) * 0.92);
""",
        "glsl_body": """        // Palette: Creative Studio "psych-heat"
        vec3 cBg = {c0};
        vec3 cPink = {c1};
        vec3 cOrange = {c2};
        vec3 cGold = {c3};
        vec3 cCream = {c4};
        col = cBg;
        float r = length(p);
        float halo = exp(-r * 3.4) * (0.48 + 0.16 * audio_bass);
        col = mix(col, cPink, clamp(halo * 0.55, 0.0, 1.0));
        float sway = 0.045 * sin(t * 1.9) * smoothstep(-0.22, 0.25, p.y);
        float qx = p.x - sway;
        float qy = p.y + 0.05;
        float taper = clamp(1.0 - (qy + 0.18) * 2.1, 0.18, 1.45);
        float dOuter = length(vec2(qx / (0.18 * taper), qy / 0.28));
        float dMid = length(vec2(qx / (0.12 * taper), (qy + 0.04) / 0.20));
        float dCore = length(vec2(qx / (0.065 * taper), (qy + 0.09) / 0.12));
        col = mix(col, cPink, smoothstep(1.12, 0.85, dOuter) * 0.82);
        col = mix(col, cOrange, smoothstep(1.02, 0.68, dMid) * 0.92);
        col = mix(col, cGold, smoothstep(0.95, 0.52, dCore) * 0.95);
        col = mix(col, cCream, exp(-dCore * dCore * 5.0) * (0.85 + 0.15 * audio_high));
        for (int i = 0; i < 9; i++) {
          float fi = float(i);
          float sx = 0.24 * sin(fi * 2.7 + t * 0.55);
          float sy = mod(fi * 0.14 + t * 0.18, 0.85) - 0.36;
          float sr = 0.008 + 0.006 * mod(fi, 3.0);
          float sd = length(p - vec2(sx, sy));
          float spark = exp(-sd * sd / (sr * sr * 2.2)) * (0.55 + 0.45 * audio_mid);
          col = clamp(col + cGold * spark, 0.0, 1.0);
        }""",
    },
    {
        "slug": "dusk-window-arch",
        "name": "Dusk Window Arch",
        "palette": "teri-dusk",
        "reference_loop": "taste-glass-perfume-bottle-exhales-a-dri",
        "description": "An arched twilight window framing layered violet dusk bands, a pale moon, and softly drifting cloud ribbons using the Creative Studio teri-dusk palette.",
        "tags": ["Pixel", "Calm", "Arch", "Dusk", "Audio"],
        "renderer": render_dusk_window_arch,
        "field_code": """# Dusk Window Arch (Field Pixel)
# Palette: Creative Studio "teri-dusk"
# Reference mood: calm arched frame with drifting dusk mist
param float archWidth = 0.34 [0.20, 0.48];
param float drift = 0.45 [0.1, 1.5];
param float mist = 0.65 [0.2, 1.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
paper = vec3(0.929, 0.910, 0.859);
violet = vec3(0.361, 0.255, 0.753);
plum = vec3(0.251, 0.157, 0.298);
rose = vec3(0.906, 0.271, 0.384);
ink = vec3(0.086, 0.047, 0.094);

rectD = max(abs(p.x) - archWidth, abs(p.y + 0.12) - 0.34);
circD = length(vec2(p.x, p.y - 0.08)) - archWidth;
archD = min(rectD, circD);
inside = smoothstep(0.006, -0.006, archD);
skyT = clamp((p.y + 0.4) / 0.85, 0.0, 1.0);
sky = mix(rose, violet, smoothstep(0.1, 0.72, skyT));
sky = mix(sky, paper, exp(-pow((p.y - 0.12) * 7.0, 2.0)) * mist);
b1 = -0.02 + 0.028 * sin(p.x * 5.5 + t * drift);
sky = mix(sky, paper, smoothstep(b1 + 0.006, b1 - 0.006, p.y) * 0.82);
col = mix(ink, sky, inside);
""",
        "glsl_body": """        // Palette: Creative Studio "teri-dusk"
        vec3 cPaper = {c0};
        vec3 cViolet = {c1};
        vec3 cPlum = {c2};
        vec3 cRose = {c3};
        vec3 cInk = {c4};
        col = cInk;
        float archW = 0.34;
        float rectD = max(abs(p.x) - archW, abs(p.y + 0.12) - 0.34);
        float circD = length(p - vec2(0.0, 0.08)) - archW;
        float archD = min(rectD, circD);
        float inside = smoothstep(0.006, -0.006, archD);
        float skyT = clamp((p.y + 0.4) / 0.85, 0.0, 1.0);
        vec3 sky = mix(cRose, cViolet, smoothstep(0.1, 0.72, skyT));
        sky = mix(sky, cPaper, exp(-pow((p.y - 0.12 - 0.03 * sin(t * 0.7)) * 7.0, 2.0)) * 0.65);
        float b1 = -0.02 + 0.028 * sin(p.x * 5.5 + t * 0.45) * (0.85 + 0.25 * audio_bass);
        float b2 = -0.15 + 0.022 * sin(p.x * 4.2 + t * 0.59 + 1.3) * (0.85 + 0.25 * audio_bass);
        float b3 = -0.27 + 0.018 * sin(p.x * 6.8 + t * 0.73 + 2.6) * (0.85 + 0.25 * audio_bass);
        sky = mix(sky, cPaper, smoothstep(b1 + 0.006, b1 - 0.006, p.y) * 0.82);
        sky = mix(sky, cPlum, smoothstep(b2 + 0.006, b2 - 0.006, p.y) * 0.92);
        sky = mix(sky, cInk, smoothstep(b3 + 0.006, b3 - 0.006, p.y) * 0.92);
        float moonD = length(p - vec2(0.09, 0.21 + 0.012 * sin(t * 0.6)));
        sky = mix(sky, cPaper, smoothstep(0.075, 0.068, moonD) * (0.9 + 0.1 * audio_mid));
        col = mix(col, sky, inside);
        float rim = exp(-abs(archD) * 140.0);
        col = clamp(col + cPaper * rim * 0.55, 0.0, 1.0);
        float outerGlow = exp(-max(archD, 0.0) * 8.0) * (0.20 + 0.08 * audio_high);
        col = clamp(col + cViolet * outerGlow, 0.0, 1.0);""",
    },
    {
        "slug": "paper-cloud-drift",
        "name": "Paper Cloud Drift",
        "palette": "room-riso",
        "reference_loop": "cutout-format-library",
        "description": "Soft layered print clouds drifting past a warm clay sun over textured paper ink using the Creative Studio room-riso palette.",
        "tags": ["Pixel", "Print", "Clouds", "Paper", "Audio"],
        "renderer": render_paper_cloud_drift,
        "field_code": """# Paper Cloud Drift (Field Pixel)
# Palette: Creative Studio "room-riso"
# Reference mood: layered ink print clouds drifting over warm paper
param float drift = 0.6 [0.1, 1.6];
param float grain = 0.08 [0.0, 0.25];
param float sunSize = 0.23 [0.1, 0.36];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
paper = vec3(0.831, 0.737, 0.616);
indigo = vec3(0.122, 0.106, 0.565);
clay = vec3(0.714, 0.447, 0.380);
olive = vec3(0.384, 0.408, 0.325);
ink = vec3(0.059, 0.051, 0.071);

sunD = length(vec2(p.x + 0.26, p.y - 0.18));
col = mix(paper, clay, smoothstep(sunSize, sunSize - 0.015, sunD) * 0.85);
gx = fract(p.x * 44.0) - 0.5;
gy = fract(p.y * 44.0) - 0.5;
dots = smoothstep(0.22, 0.16, length(vec2(gx, gy)));
col = mix(col, ink, dots * grain);
mx = p.x - 0.18 - 0.06 * sin(t * drift);
d1 = length(vec2(mx / 0.22, (p.y - 0.08) / 0.09));
col = mix(col, indigo, smoothstep(1.02, 0.96, d1) * 0.92);
""",
        "glsl_body": """        // Palette: Creative Studio "room-riso"
        vec3 cPaper = {c0};
        vec3 cIndigo = {c1};
        vec3 cClay = {c2};
        vec3 cOlive = {c3};
        vec3 cInk = {c4};
        col = cPaper;
        float sunD = length(p - vec2(-0.26, 0.18));
        col = mix(col, cClay, smoothstep(0.24, 0.225, sunD) * 0.85);
        vec2 g = fract(p * 44.0) - 0.5;
        float dots = smoothstep(0.22, 0.16, length(g));
        col = mix(col, cInk, dots * 0.08);
        vec2 q;
        float d, s;
        // Cloud 1
        q = p - vec2(0.18 + 0.06 * sin(t * 0.6 + 2.16), 0.08 + 0.015 * cos(t * 0.8 + 0.9) * audio_bass);
        d = min(length(q / vec2(0.22, 0.09)), min(length((q - vec2(0.092, -0.016)) / vec2(0.136, 0.065)), length((q + vec2(0.097, 0.013)) / vec2(0.123, 0.061))));
        s = smoothstep(1.02, 0.96, d);
        col = mix(col, cIndigo, s * 0.92);
        col = mix(col, cInk, smoothstep(0.99, 0.94, d) * dots * 0.18 * (0.8 + 0.2 * audio_mid));
        // Cloud 2
        q = p - vec2(-0.22 + 0.06 * sin(t * 0.6 - 1.68), -0.02 + 0.015 * cos(t * 0.8 - 1.1) * audio_bass);
        d = min(length(q / vec2(0.28, 0.11)), min(length((q - vec2(0.118, -0.020)) / vec2(0.174, 0.079)), length((q + vec2(0.123, 0.015)) / vec2(0.157, 0.075))));
        s = smoothstep(1.02, 0.96, d);
        col = mix(col, cOlive, s * 0.92);
        // Cloud 3
        q = p - vec2(0.06 + 0.06 * sin(t * 0.6 + 1.2), -0.22 + 0.015 * cos(t * 0.8 + 0.3) * audio_bass);
        d = min(length(q / vec2(0.42, 0.14)), min(length((q - vec2(0.176, -0.025)) / vec2(0.260, 0.101)), length((q + vec2(0.185, 0.020)) / vec2(0.235, 0.095))));
        s = smoothstep(1.02, 0.96, d);
        col = mix(col, cIndigo, s * 0.92);
        // Cloud 4
        q = p - vec2(-0.18 + 0.06 * sin(t * 0.6 - 0.96), -0.34 + 0.012 * cos(t * 0.8 - 0.9) * audio_bass);
        d = min(length(q / vec2(0.55, 0.13)), min(length((q - vec2(0.231, -0.023)) / vec2(0.341, 0.094)), length((q + vec2(0.242, 0.018)) / vec2(0.308, 0.088))));
        s = smoothstep(1.02, 0.96, d);
        col = mix(col, cClay, s * 0.92);""",
    },
    {
        "slug": "rose-indigo-compass",
        "name": "Rose Indigo Compass",
        "palette": "yahi-rose-indigo",
        "reference_loop": "taste-brass-compass-needle-snaps-toward-",
        "description": "Crisp radial dial ticks and a swaying rose-and-gold needle over deep indigo rings, coloured with the Creative Studio yahi-rose-indigo palette.",
        "tags": ["Pixel", "Dial", "Motion", "Indigo", "Audio"],
        "renderer": render_rose_indigo_compass,
        "field_code": """# Rose Indigo Compass (Field Pixel)
# Palette: Creative Studio "yahi-rose-indigo"
# Reference mood: crisp dial ticks with a swaying needle
param float swing = 0.72 [0.1, 2.0];
param float speed = 0.9 [0.2, 2.5];
param float radius = 0.36 [0.22, 0.46];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
bg = vec3(0.067, 0.086, 0.169);
indigo = vec3(0.302, 0.302, 0.643);
rose = vec3(0.800, 0.278, 0.392);
gold = vec3(0.839, 0.804, 0.224);
cream = vec3(0.886, 0.878, 0.882);

r = length(p);
ang = atan(p.y, p.x);
col = mix(bg, indigo, exp(-abs(r - radius + 0.02) * 9.0) * 0.48);
col = mix(col, cream, clamp(exp(-abs(r - radius) * 180.0) * 0.85, 0.0, 1.0));
ticks = smoothstep(0.88, 0.96, abs(cos(ang * 12.0))) * smoothstep(radius - 0.06, radius - 0.05, r) * smoothstep(radius, radius - 0.01, r);
col = mix(col, gold, ticks);
col = mix(col, gold, smoothstep(0.036, 0.028, r));
""",
        "glsl_body": """        // Palette: Creative Studio "yahi-rose-indigo"
        vec3 cBg = {c0};
        vec3 cIndigo = {c1};
        vec3 cRose = {c2};
        vec3 cGold = {c3};
        vec3 cCream = {c4};
        col = cBg;
        float r = length(p);
        float ang = atan(p.y, p.x);
        col = mix(col, cIndigo, exp(-abs(r - 0.34) * 9.0) * 0.48);
        float ring1 = exp(-abs(r - 0.36) * 180.0);
        float ring2 = exp(-abs(r - 0.28) * 200.0);
        col = mix(col, cCream, clamp(ring1 * 0.85 + ring2 * 0.45, 0.0, 1.0));
        float tickBand = smoothstep(0.30, 0.31, r) * smoothstep(0.36, 0.35, r);
        float ticks = smoothstep(0.88, 0.96, abs(cos(ang * 12.0))) * tickBand;
        col = mix(col, cGold, ticks * (0.75 + 0.25 * audio_high));
        float needleAng = 0.72 * sin(t * 0.9) + 0.28 * sin(t * 2.1) * audio_bass;
        float ca = cos(-needleAng);
        float sa = sin(-needleAng);
        vec2 n = vec2(p.x * ca - p.y * sa, p.x * sa + p.y * ca);
        float halfW = 0.052 * clamp(1.0 - abs(n.y) / 0.31, 0.0, 1.0);
        float needle = smoothstep(halfW + 0.005, halfW - 0.003, abs(n.x)) * smoothstep(0.32, 0.30, abs(n.y));
        col = mix(col, cRose, needle * smoothstep(-0.01, 0.01, n.y));
        col = mix(col, cIndigo, needle * smoothstep(0.01, -0.01, n.y));
        col = mix(col, cGold, smoothstep(0.036, 0.028, r));
        col = mix(col, cBg, smoothstep(0.014, 0.010, r) * (0.8 + 0.2 * audio_mid));""",
    },
    {
        "slug": "neon-pulse-rings",
        "name": "Neon Pulse Rings",
        "palette": "neon-hit",
        "reference_loop": "taste-thermal-metronome-beats-out-concen",
        "description": "Concentric tempo rings pulsing outward behind a swaying metronome arm in lime, pink, and sky ink from the Creative Studio neon-hit palette.",
        "tags": ["Pixel", "Beat", "Rings", "Neon", "Audio"],
        "renderer": render_neon_pulse_rings,
        "field_code": """# Neon Pulse Rings (Field Pixel)
# Palette: Creative Studio "neon-hit"
# Reference mood: steady swinging arm sending out rhythmic rings
param float tempo = 2.1 [0.6, 5.0];
param float ringFreq = 18.0 [6.0, 32.0];
param float armSwing = 0.48 [0.1, 0.85];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
bg = vec3(0.078, 0.059, 0.086);
cream = vec3(0.957, 0.945, 0.918);
lime = vec3(0.722, 1.000, 0.235);
pink = vec3(1.000, 0.561, 0.847);
sky = vec3(0.220, 0.910, 1.000);

q = vec2(p.x, p.y + 0.34);
r = length(q);
col = clamp(bg + sky * smoothstep(0.84, 0.98, sin((r - t * 0.38) * ringFreq)) * smoothstep(0.95, 0.12, r) * 0.72, 0.0, 1.0);
col = clamp(col + pink * smoothstep(0.84, 0.98, sin((r - t * 0.26) * 12.0 + 1.4)) * smoothstep(0.95, 0.12, r) * 0.65, 0.0, 1.0);
col = clamp(col + lime * smoothstep(0.84, 0.98, sin((r - t * 0.48) * 22.0 + 2.8)) * smoothstep(0.95, 0.12, r) * 0.70, 0.0, 1.0);
""",
        "glsl_body": """        // Palette: Creative Studio "neon-hit"
        vec3 cBg = {c0};
        vec3 cCream = {c1};
        vec3 cLime = {c2};
        vec3 cPink = {c3};
        vec3 cSky = {c4};
        col = cBg;
        vec2 q = p - vec2(0.0, -0.34);
        float r = length(q);
        float fade = smoothstep(0.95, 0.12, r);
        col = clamp(col + cSky * smoothstep(0.84, 0.98, sin((r - t * 0.38) * 18.0)) * fade * (0.65 + 0.25 * audio_bass), 0.0, 1.0);
        col = clamp(col + cPink * smoothstep(0.84, 0.98, sin((r - t * 0.26) * 12.0 + 1.4)) * fade * (0.60 + 0.25 * audio_mid), 0.0, 1.0);
        col = clamp(col + cLime * smoothstep(0.84, 0.98, sin((r - t * 0.48) * 22.0 + 2.8)) * fade * (0.62 + 0.25 * audio_high), 0.0, 1.0);
        float ang = 0.48 * sin(t * 2.1);
        float ca = cos(-ang);
        float sa = sin(-ang);
        vec2 m = vec2(q.x * ca - q.y * sa, q.x * sa + q.y * ca);
        float arm = smoothstep(0.014, 0.008, abs(m.x)) * smoothstep(0.0, 0.02, m.y) * smoothstep(0.72, 0.70, m.y);
        col = mix(col, cCream, arm);
        float bobY = 0.46 + 0.06 * sin(t * 1.05) * audio_mid;
        float bobD = length(m - vec2(0.0, bobY));
        col = mix(col, cLime, smoothstep(0.056, 0.048, bobD));
        col = mix(col, cPink, smoothstep(0.032, 0.026, bobD) * (0.85 + 0.15 * audio_high));""",
    },
    {
        "slug": "teal-wave-stripes",
        "name": "Teal Wave Stripes",
        "palette": "flower-teal",
        "reference_loop": "snap-2026-12-19-alpha-bubble-chord-n",
        "description": "Curved sea-teal ribbons with bright orange floating bubbles bobbing to the beat, built from the Creative Studio flower-teal palette.",
        "tags": ["Pixel", "Waves", "Bubbles", "Teal", "Audio"],
        "renderer": render_teal_wave_stripes,
        "field_code": """# Teal Wave Stripes (Field Pixel)
# Palette: Creative Studio "flower-teal"
# Reference mood: bobbing bright bubbles over flowing sea ribbons
param float waveAmp = 0.042 [0.01, 0.10];
param float speed = 0.9 [0.2, 2.5];
param float thickness = 0.044 [0.02, 0.08];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
teal = vec3(0.204, 0.478, 0.514);
orange = vec3(0.918, 0.357, 0.204);
aqua = vec3(0.196, 0.686, 0.761);
white = vec3(1.000, 1.000, 1.000);

c1 = -0.22 + waveAmp * sin(p.x * 3.5 + t * speed);
c2 = 0.06 + waveAmp * sin(p.x * 4.2 + t * speed * 1.15 + 1.5);
col = mix(teal, aqua, smoothstep(thickness, thickness - 0.008, abs(p.y - c1)) * 0.85);
col = mix(col, aqua, smoothstep(thickness, thickness - 0.008, abs(p.y - c2)) * 0.85);
b = length(vec2(p.x - 0.04, p.y - 0.16 - 0.03 * cos(t * 1.2)));
col = mix(col, orange, smoothstep(0.135, 0.125, b));
col = mix(col, white, smoothstep(0.036, 0.022, length(vec2(p.x + 0.003, p.y - 0.203 - 0.03 * cos(t * 1.2)))) * 0.9);
""",
        "glsl_body": """        // Palette: Creative Studio "flower-teal"
        vec3 cTeal = {c0};
        vec3 cOrange = {c1};
        vec3 cAqua = {c2};
        vec3 cWhite = {c3};
        vec3 cInk = {c4};
        col = cTeal;
        for (int i = 0; i < 6; i++) {
          float fi = float(i);
          float center = -0.36 + fi * 0.145 + 0.042 * sin(p.x * (3.2 + fi * 0.35) + t * (0.8 + fi * 0.12) + fi);
          float thick = 0.044 + 0.012 * audio_bass;
          float stripe = smoothstep(thick, thick - 0.008, abs(p.y - center));
          vec3 stripeCol = mod(fi, 2.0) < 0.5 ? cAqua : cInk;
          col = mix(col, stripeCol, stripe * (mod(fi, 2.0) < 0.5 ? 0.82 : 0.24));
          float edge = exp(-abs(abs(p.y - center) - thick) * 140.0);
          col = mix(col, cWhite, edge * 0.32);
        }
        vec2 c;
        float d, hi;
        c = vec2(-0.34 + 0.025 * sin(t * 0.9), 0.06 + 0.032 * cos(t * 1.2) * (0.85 + 0.25 * audio_mid));
        d = length(p - c);
        col = mix(col, cOrange, smoothstep(0.111, 0.101, d));
        hi = length(p - (c + vec2(-0.034, 0.034)));
        col = mix(col, cWhite, smoothstep(0.029, 0.017, hi) * 0.9);
        c = vec2(0.04 + 0.025 * sin(t * 0.9 + 1.8), 0.16 + 0.032 * cos(t * 1.2 + 1.8) * (0.85 + 0.25 * audio_mid));
        d = length(p - c);
        col = mix(col, cOrange, smoothstep(0.141, 0.131, d));
        hi = length(p - (c + vec2(-0.043, 0.043)));
        col = mix(col, cWhite, smoothstep(0.038, 0.022, hi) * 0.9);
        c = vec2(0.36 + 0.025 * sin(t * 0.9 + 3.1), -0.06 + 0.032 * cos(t * 1.2 + 3.1) * (0.85 + 0.25 * audio_mid));
        d = length(p - c);
        col = mix(col, cOrange, smoothstep(0.101, 0.091, d));
        hi = length(p - (c + vec2(-0.030, 0.030)));
        col = mix(col, cWhite, smoothstep(0.027, 0.015, hi) * 0.9);
        c = vec2(-0.08 + 0.025 * sin(t * 0.9 + 4.4), -0.21 + 0.032 * cos(t * 1.2 + 4.4) * (0.85 + 0.25 * audio_mid));
        d = length(p - c);
        col = mix(col, cOrange, smoothstep(0.081, 0.071, d));
        hi = length(p - (c + vec2(-0.024, 0.024)));
        col = mix(col, cWhite, smoothstep(0.021, 0.012, hi) * 0.9);""",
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
