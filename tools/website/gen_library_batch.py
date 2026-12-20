#!/usr/bin/env python3
"""Generate a batch of original Infinite library patches & audio-reactive WebGL embeds.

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


def render_warm_prism_beam(pal):
    # cobalt-yolk: #4334DE #F8DC61 #F2393B #F6EAD2 #140F15
    c_cobalt, c_yolk, c_red, c_cream, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 2.1
    bass, mid, high = 0.65, 0.55, 0.5
    col = np.broadcast_to(c_ink, (H, W, 3)).copy()
    # Soft triangle prism glow centered near (-0.12, 0.0)
    q_x = px + 0.14
    q_y = py + 0.02
    beam_in = np.exp(-np.abs(q_y + q_x * 0.12) * 32.0) * smoothstep(0.02, -0.05, q_x)
    col = mix(col, c_cream, np.clip(beam_in * (0.95 + 0.2 * bass), 0.0, 1.0))

    # Three crisp fanned colour ribbons leaving the prism
    dx = np.maximum(q_x, 0.0)
    spread = 0.16 + 0.06 * np.sin(t * 0.9) + 0.05 * bass
    gate = smoothstep(-0.02, 0.04, q_x)
    for idx, (col_band, slope, w) in enumerate([
        (c_cobalt, -spread * 1.15, 0.045),
        (c_yolk, 0.02 * np.sin(t * 1.3), 0.052),
        (c_red, spread * 1.1, 0.045),
    ]):
        center_y = slope * (dx * 2.1) + 0.025 * np.sin(dx * 9.0 - t * 2.2 + idx * 1.8)
        bw = w * (0.6 + dx * 1.45) * (0.85 + 0.3 * mid)
        band = np.exp(-((q_y - center_y) / np.maximum(bw, 0.01)) ** 2) * gate
        col = np.clip(col + col_band * band[..., None] * 0.92, 0.0, 1.0)

    # Crisp cream prism outline (equilateral triangle)
    tx, ty = q_x * 1.0, q_y + 0.03
    k = 1.7320508
    ax = np.abs(tx) - 0.16
    ay = ty + 0.16 / k
    cond = (ax + k * ay) > 0.0
    nx = np.where(cond, (ax - k * ay) * 0.5, ax)
    ny = np.where(cond, (-k * ax - ay) * 0.5, ay)
    nx -= np.clip(nx, -0.32, 0.0)
    tri_d = -np.hypot(nx, ny) * np.sign(ny)
    fill = smoothstep(0.008, -0.006, tri_d)
    edge = np.exp(-np.abs(tri_d) * 95.0)
    col = mix(col, c_cobalt * 0.35 + c_ink * 0.65, fill * 0.65)
    col = np.clip(col + c_cream * edge[..., None] * (0.95 + 0.25 * high), 0.0, 1.0)
    # Soft outer halo
    halo = np.exp(-np.maximum(tri_d, 0.0) * 10.0) * (0.28 + 0.12 * bass)
    col = np.clip(col + c_yolk * halo[..., None] * 0.45, 0.0, 1.0)
    return col


def render_spinning_groove_print(pal):
    # riso-pop: #F6EAD2 #F2393B #2733D1 #1ECCB9 #F1DE21 #1D1216
    c_paper, c_red, c_blue, c_teal, c_yellow, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:6]]
    u, v, px, py, _ = make_grid()
    t = 1.8
    bass, mid, high = 0.6, 0.55, 0.5
    col = np.broadcast_to(c_paper, (H, W, 3)).copy()

    # Offset two-ink halftone dot backdrop
    cell = 26.0
    gx = (px * cell) % 1.0 - 0.5
    gy = (py * cell) % 1.0 - 0.5
    gd = np.hypot(gx, gy)
    rad_bg = 0.12 + 0.11 * np.clip(0.5 + 0.5 * np.sin(px * 4.0 + py * 3.0 + t * 0.8), 0.0, 1.0)
    col = mix(col, c_yellow, smoothstep(rad_bg + 0.04, rad_bg - 0.03, gd) * 0.65)

    # Shifted red & blue vinyl rings (riso misregistration feel)
    off = 0.022 + 0.014 * bass
    p_red_x, p_red_y = px - off * np.cos(t * 0.6), py - off * np.sin(t * 0.6)
    p_blue_x, p_blue_y = px + off * np.cos(t * 0.6), py + off * np.sin(t * 0.6)

    for (cx, cy, ink_col, alpha_k, phase) in [
        (p_blue_x, p_blue_y, c_blue, 0.82, 0.0),
        (p_red_x, p_red_y, c_red, 0.78, 1.2),
    ]:
        r = np.hypot(cx, cy)
        ang = np.arctan2(cy, cx) + t * 0.9
        wob = 0.008 * np.sin(ang * 5.0 + phase) * mid
        grooves = 0.5 + 0.5 * np.sin((r + wob) * 78.0)
        disc = smoothstep(0.41, 0.40, r) * smoothstep(0.11, 0.12, r)
        ring = smoothstep(0.58, 0.92, grooves) * disc
        col = mix(col, ink_col, ring * alpha_k)

    # Teal center label & ink spindle dot
    r0 = np.hypot(px, py)
    ang0 = np.arctan2(py, px) + t * 1.1
    label = smoothstep(0.135, 0.128, r0)
    stripe = smoothstep(0.2, 0.35, np.abs(np.sin(ang0 * 2.0))) * label * smoothstep(0.055, 0.06, r0)
    col = mix(col, c_teal, label)
    col = mix(col, c_yellow, stripe * 0.75)
    spindle = smoothstep(0.028, 0.022, r0)
    col = mix(col, c_ink, spindle)
    return np.clip(col, 0.0, 1.0)


def render_pulsing_moon_jelly(pal):
    # violet-orb: #090410 #361D6A #D15B8A #A1BA6D #F9F8F5
    c_bg, c_violet, c_pink, c_sage, c_white = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 2.4
    bass, mid, high = 0.62, 0.55, 0.48
    r_bg = np.hypot(px, py)
    col = mix(c_violet * 0.85, c_bg, smoothstep(0.05, 0.95, r_bg))

    # Soft floating circular water specks
    gx_s = (u * 24.0) % 1.0 - 0.5
    gy_s = (v * 15.0) % 1.0 - 0.5
    cell_x = np.floor(u * 24.0)
    cell_y = np.floor(v * 15.0)
    h = np.mod(np.sin(cell_x * 12.9898 + cell_y * 78.233) * 43758.5453, 1.0)
    h = np.where(h < 0, h + 1.0, h)
    jx = (np.mod(h * 13.7, 1.0) - 0.5) * 0.55
    jy = (np.mod(h * 29.3, 1.0) - 0.5) * 0.55
    sd = np.hypot(gx_s - jx, gy_s - jy)
    speck = (h > 0.72).astype(np.float32) * np.exp(-sd * 22.0) * (0.45 + 0.55 * np.sin(t * 1.2 + h * 18.0))
    col = np.clip(col + c_sage * speck[..., None] * 0.55, 0.0, 1.0)

    # Pulsing jelly bell
    bob = 0.06 + 0.03 * np.sin(t * 1.1)
    pulse = 1.0 + 0.1 * np.sin(t * 2.0) + 0.08 * bass
    bx = px / (0.21 * pulse)
    by = (py - bob) / (0.17 / pulse)
    br = np.hypot(bx, by)
    scallop = 0.05 * np.sin(np.arctan2(by, bx) * 9.0 + t * 0.9) * smoothstep(0.05, -0.35, by)
    bell = smoothstep(1.02 + scallop, 0.72 + scallop, br) * smoothstep(-0.38, -0.02, by)
    rim = np.exp(-np.abs(br - 0.86) * 7.0) * smoothstep(-0.4, 0.1, by)
    inner_glow = np.exp(-br * br * 2.1) * smoothstep(-0.4, 0.15, by)

    # Trailing ribbons under the bell
    ty = (bob - 0.03) - py
    gate = smoothstep(0.0, 0.04, ty) * np.exp(-np.maximum(ty, 0.0) * 2.2)
    rib_sum = np.zeros_like(px)
    rib_sage = np.zeros_like(px)
    for k in range(5):
        off_x = (k - 2) * 0.055
        sway = 0.038 * np.sin(ty * 9.5 - t * 1.8 + k * 1.3) * (0.35 + ty * 1.9)
        d = np.abs(px - (off_x + sway))
        ribbon = np.exp(-d * 58.0) * gate
        if k % 2 == 0:
            rib_sum += ribbon
        else:
            rib_sage += ribbon

    col = np.clip(col + c_pink * rib_sum[..., None] * (0.75 + 0.25 * mid), 0.0, 1.0)
    col = np.clip(col + c_sage * rib_sage[..., None] * (0.65 + 0.25 * high), 0.0, 1.0)
    col = mix(col, mix(c_pink, c_violet, 0.35), np.clip(bell * 0.82, 0.0, 1.0))
    col = np.clip(col + c_white * (rim * 0.55 + inner_glow * 0.45)[..., None], 0.0, 1.0)
    return np.clip(col, 0.0, 1.0)


def render_circling_koi_pond(pal):
    # flower-teal: #347A83 #EA5B34 #32AFC2 #FFFFFF #030303
    c_teal, c_orange, c_aqua, c_white, c_dark = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.6
    bass, mid, high = 0.55, 0.55, 0.5
    r = np.hypot(px, py)
    col = mix(c_teal, c_dark * 0.5 + c_teal * 0.45, smoothstep(0.05, 0.85, r))

    # Gentle pond ripple rings around center blossom
    rip = 0.5 + 0.5 * np.sin(r * 34.0 - t * 2.4)
    ring_mask = smoothstep(0.62, 0.96, rip) * np.exp(-r * 1.45)
    col = mix(col, c_aqua, ring_mask * (0.48 + 0.2 * mid))

    # Two orange koi gliding smoothly around the center
    for i in range(2):
        base_a = t * 0.68 + i * np.pi
        rad_k = 0.25 + 0.025 * np.sin(t * 1.4 + i * 2.0)
        cx = np.cos(base_a) * rad_k
        cy = np.sin(base_a) * rad_k
        tx = -np.sin(base_a)
        ty = np.cos(base_a)
        dx = px - cx
        dy = py - cy
        along = dx * tx + dy * ty
        side = -dx * ty + dy * tx
        tail_wiggle = 0.022 * np.sin(along * 18.0 - t * 4.5 + i) * smoothstep(0.04, -0.14, along)
        width = 0.048 * np.exp(-((along - 0.01) / 0.115) ** 2) * (0.85 + 0.2 * bass)
        width += 0.018 * smoothstep(-0.08, -0.14, along) * smoothstep(-0.18, -0.12, along)
        fish = smoothstep(width + 0.008, width - 0.006, np.abs(side - tail_wiggle)) * smoothstep(0.11, 0.06, along) * smoothstep(-0.17, -0.12, along)
        spot = smoothstep(0.032, 0.018, np.hypot(along - 0.025, side))
        col = mix(col, mix(c_orange, c_white, spot * 0.85), fish)

    # Center white lotus blossom
    ang = np.arctan2(py, px) - t * 0.25
    petals = 0.072 + 0.026 * np.cos(ang * 6.0)
    blossom = smoothstep(petals + 0.008, petals - 0.005, r)
    core = smoothstep(0.026, 0.015, r)
    col = mix(col, c_white, blossom * 0.96)
    col = mix(col, c_orange, core)
    return np.clip(col, 0.0, 1.0)


def render_turning_sun_rings(pal):
    # psych-heat: #261811 #F61D77 #F26723 #E3D676 #F6EAD2
    c_espresso, c_magenta, c_orange, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.9
    bass, mid, high = 0.65, 0.55, 0.5
    r = np.hypot(px, py)
    ang = np.arctan2(py, px)

    # Warm wavy backdrop
    wave = 0.5 + 0.5 * np.sin(px * 6.5 + np.sin(py * 5.0 + t * 0.9) * 1.4 - t * 0.8)
    col = mix(c_espresso, c_magenta * 0.55 + c_espresso * 0.45, wave * 0.72)

    # Soft golden sun glow
    sun_halo = np.exp(-r * 3.8) * (0.65 + 0.2 * bass)
    col = np.clip(col + c_orange * sun_halo[..., None] * 0.75, 0.0, 1.0)

    # Concentric turning brass-like astrolabe rings with subtle notches
    for (rad, thick, spd, col_r, notches) in [
        (0.16, 0.012, 0.9, c_cream, 8.0),
        (0.26, 0.014, -0.55, c_gold, 12.0),
        (0.37, 0.011, 0.35, c_orange, 16.0),
        (0.47, 0.009, -0.25, c_magenta, 6.0),
    ]:
        wob = 0.008 * np.sin(ang * 3.0 + t * spd)
        d = np.abs(r - (rad + wob))
        gap = 0.35 + 0.65 * smoothstep(-0.15, 0.25, np.sin(ang * notches + t * spd * 2.2))
        ring = smoothstep(thick, thick * 0.25, d) * gap
        col = mix(col, col_r, ring * (0.88 + 0.12 * mid))

    # Bright cream sun core
    sun = smoothstep(0.105 + 0.015 * bass, 0.09, r)
    col = mix(col, mix(c_gold, c_cream, 0.65), sun)
    return np.clip(col, 0.0, 1.0)


def render_night_rain_ripples(pal):
    # neon-hit: #140F16 #F4F1EA #B8FF3C #FF8FD8 #38E8FF
    c_ink, c_cream, c_lime, c_pink, c_sky = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 2.2
    bass, mid, high = 0.65, 0.55, 0.52
    col = mix(c_ink, c_ink * 1.35 + c_sky * 0.06, smoothstep(0.0, 0.9, np.hypot(px, py)))

    drops = [
        (-0.34, 0.12, 0.0, c_lime),
        (0.28, -0.10, 0.33, c_pink),
        (0.02, 0.16, 0.61, c_sky),
        (-0.14, -0.18, 0.17, c_cream),
        (0.42, 0.20, 0.78, c_lime),
        (-0.46, -0.14, 0.49, c_sky),
        (0.12, -0.02, 0.85, c_pink),
    ]
    for (dx, dy, ph, dcol) in drops:
        p_t = (t * 0.38 + ph) % 1.0
        dist = np.hypot(px - dx, py - dy)
        r_ring = p_t * 0.38
        fade = (1.0 - p_t) ** 1.35
        ring = np.exp(-np.abs(dist - r_ring) * 85.0) * fade
        echo = np.exp(-np.abs(dist - np.maximum(r_ring - 0.045, 0.0)) * 95.0) * fade * 0.55 * (r_ring > 0.05)
        dot = np.exp(-dist * 55.0) * smoothstep(0.16, 0.0, p_t)
        col = np.clip(col + dcol * (ring + echo + dot * 0.8)[..., None] * (0.95 + 0.2 * bass), 0.0, 1.0)
    return np.clip(col, 0.0, 1.0)


ITEMS = [
    {
        "slug": "warm-prism-beam",
        "name": "Warm Prism Beam",
        "palette": "cobalt-yolk",
        "reference_loop": "taste-floating-prism-splits-one-beam-int",
        "tags": ["prism", "light", "beam", "bold", "music", "pixel"],
        "description": "A bright cream beam splitting into bold cobalt, yellow, and red ribbons, inspired by Creative Studio loop references and the cobalt-yolk palette.",
        "renderer": render_warm_prism_beam,
        "field_code": """# Warm Prism Beam (Field Pixel)
# Palette: Creative Studio "cobalt-yolk"
# Reference mood: crisp light beam splitting into warm colour bands
param float spread = 0.22 [0.08, 0.45];
param float glow = 1.0 [0.4, 1.8];
param float drift = 0.9 [0.1, 2.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
q = vec2(p.x + 0.14, p.y + 0.02);
cobalt = vec3(0.263, 0.204, 0.871);
yolk = vec3(0.973, 0.863, 0.380);
red = vec3(0.949, 0.224, 0.231);
cream = vec3(0.965, 0.918, 0.824);
ink = vec3(0.078, 0.059, 0.082);

beamIn = exp(-abs(q.y + q.x * 0.12) * 32.0) * smoothstep(0.02, -0.05, q.x);
col = mix(ink, cream, clamp(beamIn * glow, 0.0, 1.0));

dx = max(q.x, 0.0);
gate = smoothstep(-0.02, 0.04, q.x);
c1 = -spread * 1.15 * dx * 2.1 + 0.025 * sin(dx * 9.0 - t * drift * 2.2);
c2 = 0.02 * sin(t * drift * 1.3) * dx * 2.1 + 0.025 * sin(dx * 9.0 - t * drift * 2.2 + 1.8);
c3 = spread * 1.1 * dx * 2.1 + 0.025 * sin(dx * 9.0 - t * drift * 2.2 + 3.6);
bw = 0.045 * (0.6 + dx * 1.45);
col = clamp(col + cobalt * exp(-pow((q.y - c1) / max(bw, 0.01), 2.0)) * gate * 0.92, 0.0, 1.0);
col = clamp(col + yolk * exp(-pow((q.y - c2) / max(bw * 1.15, 0.01), 2.0)) * gate * 0.92, 0.0, 1.0);
col = clamp(col + red * exp(-pow((q.y - c3) / max(bw, 0.01), 2.0)) * gate * 0.92, 0.0, 1.0);
""",
        "glsl_body": """        // Palette: Creative Studio "cobalt-yolk"
        vec3 cCobalt = {c0};
        vec3 cYolk = {c1};
        vec3 cRed = {c2};
        vec3 cCream = {c3};
        vec3 cInk = {c4};

        vec2 q = vec2(p.x + 0.14, p.y + 0.02);
        col = cInk;
        float beamIn = exp(-abs(q.y + q.x * 0.12) * 32.0) * smoothstep(0.02, -0.05, q.x);
        col = mix(col, cCream, clamp(beamIn * (0.95 + 0.25 * audio_bass), 0.0, 1.0));

        float dx = max(q.x, 0.0);
        float spread = 0.16 + 0.06 * sin(t * 0.9) + 0.05 * audio_bass;
        float gate = smoothstep(-0.02, 0.04, q.x);
        float bw = 0.045 * (0.6 + dx * 1.45) * (0.85 + 0.3 * audio_mid);

        float cy0 = -spread * 1.15 * (dx * 2.1) + 0.025 * sin(dx * 9.0 - t * 2.2);
        float cy1 = 0.02 * sin(t * 1.3) * (dx * 2.1) + 0.025 * sin(dx * 9.0 - t * 2.2 + 1.8);
        float cy2 = spread * 1.1 * (dx * 2.1) + 0.025 * sin(dx * 9.0 - t * 2.2 + 3.6);

        col = clamp(col + cCobalt * exp(-pow((q.y - cy0) / max(bw, 0.01), 2.0)) * gate * 0.92, 0.0, 1.0);
        col = clamp(col + cYolk * exp(-pow((q.y - cy1) / max(bw * 1.15, 0.01), 2.0)) * gate * 0.92, 0.0, 1.0);
        col = clamp(col + cRed * exp(-pow((q.y - cy2) / max(bw, 0.01), 2.0)) * gate * 0.92, 0.0, 1.0);

        float k = 1.7320508;
        vec2 tp = vec2(abs(q.x) - 0.16, q.y + 0.03 + 0.16 / k);
        if (tp.x + k * tp.y > 0.0) tp = vec2(tp.x - k * tp.y, -k * tp.x - tp.y) * 0.5;
        tp.x -= clamp(tp.x, -0.32, 0.0);
        float triD = -length(tp) * sign(tp.y);
        float fill = smoothstep(0.008, -0.006, triD);
        float edge = exp(-abs(triD) * 95.0);
        col = mix(col, cCobalt * 0.35 + cInk * 0.65, fill * 0.65);
        col = clamp(col + cCream * edge * (0.95 + 0.25 * audio_high), 0.0, 1.0);
        float halo = exp(-max(triD, 0.0) * 10.0) * (0.28 + 0.12 * audio_bass);
        col = clamp(col + cYolk * halo * 0.45, 0.0, 1.0);""",
    },
    {
        "slug": "spinning-groove-print",
        "name": "Spinning Groove Print",
        "palette": "riso-pop",
        "reference_loop": "taste-cracked-vinyl-disc-spins-a-hypnoti",
        "tags": ["vinyl", "print", "dots", "groovy", "retro", "pixel"],
        "description": "Bold spinning record grooves printed in shifted red, blue, and teal ink on warm cream paper, inspired by Creative Studio loop references and the riso-pop palette.",
        "renderer": render_spinning_groove_print,
        "field_code": """# Spinning Groove Print (Field Pixel)
# Palette: Creative Studio "riso-pop"
# Reference mood: spinning vinyl disc with two-ink offset print
param float spin = 0.9 [0.1, 2.0];
param float offset = 0.022 [0.0, 0.06];
param float grooves = 78.0 [30.0, 120.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
paper = vec3(0.965, 0.918, 0.824);
red = vec3(0.949, 0.224, 0.231);
blue = vec3(0.153, 0.200, 0.820);
teal = vec3(0.118, 0.800, 0.725);
yellow = vec3(0.945, 0.871, 0.129);
ink = vec3(0.114, 0.071, 0.086);

pr = p - vec2(cos(t * 0.6), sin(t * 0.6)) * offset;
pb = p + vec2(cos(t * 0.6), sin(t * 0.6)) * offset;
rb = length(pb);
rr = length(pr);
angb = atan2(pb.y, pb.x) + t * spin;
angr = atan2(pr.y, pr.x) + t * spin;

gb = smoothstep(0.58, 0.92, 0.5 + 0.5 * sin((rb + 0.008 * sin(angb * 5.0)) * grooves)) * smoothstep(0.41, 0.40, rb) * smoothstep(0.11, 0.12, rb);
gr = smoothstep(0.58, 0.92, 0.5 + 0.5 * sin((rr + 0.008 * sin(angr * 5.0 + 1.2)) * grooves)) * smoothstep(0.41, 0.40, rr) * smoothstep(0.11, 0.12, rr);

col = mix(paper, blue, gb * 0.82);
col = mix(col, red, gr * 0.78);
r0 = length(p);
col = mix(col, teal, smoothstep(0.135, 0.128, r0));
col = mix(col, ink, smoothstep(0.028, 0.022, r0));
""",
        "glsl_body": """        // Palette: Creative Studio "riso-pop"
        vec3 cPaper = {c0};
        vec3 cRed = {c1};
        vec3 cBlue = {c2};
        vec3 cTeal = {c3};
        vec3 cYellow = {c4};
        vec3 cInk = {c5};

        col = cPaper;
        vec2 g = fract(p * 26.0) - 0.5;
        float gd = length(g);
        float radBg = 0.12 + 0.11 * clamp(0.5 + 0.5 * sin(p.x * 4.0 + p.y * 3.0 + t * 0.8), 0.0, 1.0);
        col = mix(col, cYellow, smoothstep(radBg + 0.04, radBg - 0.03, gd) * 0.65);

        float off = 0.022 + 0.014 * audio_bass;
        vec2 pr = p - vec2(cos(t * 0.6), sin(t * 0.6)) * off;
        vec2 pb = p + vec2(cos(t * 0.6), sin(t * 0.6)) * off;

        float rb = length(pb);
        float ab = atan(pb.y, pb.x) + t * 0.9;
        float gb = smoothstep(0.58, 0.92, 0.5 + 0.5 * sin((rb + 0.008 * sin(ab * 5.0) * audio_mid) * 78.0)) * smoothstep(0.41, 0.40, rb) * smoothstep(0.11, 0.12, rb);
        col = mix(col, cBlue, gb * 0.82);

        float rr = length(pr);
        float ar = atan(pr.y, pr.x) + t * 0.9;
        float gr = smoothstep(0.58, 0.92, 0.5 + 0.5 * sin((rr + 0.008 * sin(ar * 5.0 + 1.2) * audio_mid) * 78.0)) * smoothstep(0.41, 0.40, rr) * smoothstep(0.11, 0.12, rr);
        col = mix(col, cRed, gr * 0.78);

        float r0 = length(p);
        float a0 = atan(p.y, p.x) + t * 1.1;
        float label = smoothstep(0.135, 0.128, r0);
        float stripe = smoothstep(0.2, 0.35, abs(sin(a0 * 2.0))) * label * smoothstep(0.055, 0.06, r0);
        col = mix(col, cTeal, label);
        col = mix(col, cYellow, stripe * (0.65 + 0.2 * audio_high));
        col = mix(col, cInk, smoothstep(0.028, 0.022, r0));""",
    },
    {
        "slug": "pulsing-moon-jelly",
        "name": "Pulsing Moon Jelly",
        "palette": "violet-orb",
        "reference_loop": "taste-moon-jelly-pulsing-in-the-dark",
        "tags": ["ambient", "calm", "glow", "sea", "night", "pixel"],
        "description": "A soft glowing moon jelly breathing slowly with trailing pink and sage ribbons in deep violet water, inspired by Creative Studio loop references and the violet-orb palette.",
        "renderer": render_pulsing_moon_jelly,
        "field_code": """# Pulsing Moon Jelly (Field Pixel)
# Palette: Creative Studio "violet-orb"
# Reference mood: moon jelly breathing slowly in deep dark water
param float pulseRate = 2.0 [0.4, 4.0];
param float glow = 1.0 [0.4, 1.8];
param float sway = 0.038 [0.01, 0.09];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
bg = vec3(0.035, 0.016, 0.063);
violet = vec3(0.212, 0.114, 0.416);
pink = vec3(0.820, 0.357, 0.541);
sage = vec3(0.631, 0.729, 0.427);
white = vec3(0.976, 0.973, 0.961);

col = mix(violet * 0.85, bg, smoothstep(0.05, 0.95, length(p)));
bob = 0.06 + 0.03 * sin(t * 1.1);
pulse = 1.0 + 0.1 * sin(t * pulseRate);
b = vec2(p.x / (0.21 * pulse), (p.y - bob) / (0.17 / pulse));
br = length(b);
bell = smoothstep(1.02, 0.72, br) * smoothstep(-0.38, -0.02, b.y);
rim = exp(-abs(br - 0.86) * 7.0) * smoothstep(-0.4, 0.1, b.y);
col = mix(col, mix(pink, violet, 0.35), clamp(bell * 0.82, 0.0, 1.0));
col = clamp(col + white * rim * 0.55 * glow + sage * exp(-length(p) * 3.0) * 0.08, 0.0, 1.0);
""",
        "glsl_body": """        // Palette: Creative Studio "violet-orb"
        vec3 cBg = {c0};
        vec3 cViolet = {c1};
        vec3 cPink = {c2};
        vec3 cSage = {c3};
        vec3 cWhite = {c4};

        col = mix(cViolet * 0.85, cBg, smoothstep(0.05, 0.95, length(p)));
        vec2 suv = uv * vec2(24.0, 15.0);
        vec2 sc = floor(suv);
        vec2 sg = fract(suv) - 0.5;
        float sh = fract(sin(dot(sc, vec2(12.9898, 78.233))) * 43758.5453);
        vec2 sj = vec2(fract(sh * 13.7) - 0.5, fract(sh * 29.3) - 0.5) * 0.55;
        float sd = length(sg - sj);
        float speck = step(0.72, sh) * exp(-sd * 22.0) * (0.45 + 0.55 * sin(t * 1.2 + sh * 18.0));
        col = clamp(col + cSage * speck * 0.55, 0.0, 1.0);

        float bob = 0.06 + 0.03 * sin(t * 1.1);
        float pulse = 1.0 + 0.1 * sin(t * 2.0) + 0.08 * audio_bass;
        vec2 b = vec2(p.x / (0.21 * pulse), (p.y - bob) / (0.17 / pulse));
        float br = length(b);
        float scallop = 0.05 * sin(atan(b.y, b.x) * 9.0 + t * 0.9) * smoothstep(0.05, -0.35, b.y);
        float bell = smoothstep(1.02 + scallop, 0.72 + scallop, br) * smoothstep(-0.38, -0.02, b.y);
        float rim = exp(-abs(br - 0.86) * 7.0) * smoothstep(-0.4, 0.1, b.y);
        float innerGlow = exp(-br * br * 2.1) * smoothstep(-0.4, 0.15, b.y);

        float ty = (bob - 0.03) - p.y;
        float gate = smoothstep(0.0, 0.04, ty) * exp(-max(ty, 0.0) * 2.2);
        float ribP = 0.0;
        float ribS = 0.0;
        for (int k = 0; k < 5; k++) {
          float fk = float(k);
          float ox = (fk - 2.0) * 0.055;
          float sw = 0.038 * sin(ty * 9.5 - t * 1.8 + fk * 1.3) * (0.35 + ty * 1.9);
          float rline = exp(-abs(p.x - (ox + sw)) * 58.0) * gate;
          if (mod(fk, 2.0) < 0.5) ribP += rline;
          else ribS += rline;
        }

        col = clamp(col + cPink * ribP * (0.75 + 0.25 * audio_mid), 0.0, 1.0);
        col = clamp(col + cSage * ribS * (0.65 + 0.25 * audio_high), 0.0, 1.0);
        col = mix(col, mix(cPink, cViolet, 0.35), clamp(bell * 0.82, 0.0, 1.0));
        col = clamp(col + cWhite * (rim * 0.55 + innerGlow * 0.45), 0.0, 1.0);""",
    },
    {
        "slug": "circling-koi-pond",
        "name": "Circling Koi Pond",
        "palette": "flower-teal",
        "reference_loop": "taste-two-koi-circling-a-fallen-blossom",
        "tags": ["ambient", "water", "ripples", "calm", "nature", "pixel"],
        "description": "Gentle pond ripples spreading around two bright orange koi circling a white blossom in calm teal water, inspired by Creative Studio loop references and the flower-teal palette.",
        "renderer": render_circling_koi_pond,
        "field_code": """# Circling Koi Pond (Field Pixel)
# Palette: Creative Studio "flower-teal"
# Reference mood: two koi circling a white blossom in calm water
param float speed = 0.68 [0.1, 1.8];
param float ripples = 34.0 [12.0, 60.0];
param float orbit = 0.25 [0.14, 0.38];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
teal = vec3(0.204, 0.478, 0.514);
orange = vec3(0.918, 0.357, 0.204);
aqua = vec3(0.196, 0.686, 0.761);
white = vec3(1.0, 1.0, 1.0);
dark = vec3(0.012, 0.012, 0.012);

r = length(p);
col = mix(teal, dark * 0.5 + teal * 0.45, smoothstep(0.05, 0.85, r));
rip = smoothstep(0.62, 0.96, 0.5 + 0.5 * sin(r * ripples - t * 2.4)) * exp(-r * 1.45);
col = mix(col, aqua, rip * 0.48);

ang = atan2(p.y, p.x) - t * 0.25;
petals = 0.072 + 0.026 * cos(ang * 6.0);
col = mix(col, white, smoothstep(petals + 0.008, petals - 0.005, r) * 0.96);
col = mix(col, orange, smoothstep(0.026, 0.015, r));
""",
        "glsl_body": """        // Palette: Creative Studio "flower-teal"
        vec3 cTeal = {c0};
        vec3 cOrange = {c1};
        vec3 cAqua = {c2};
        vec3 cWhite = {c3};
        vec3 cDark = {c4};

        float r = length(p);
        col = mix(cTeal, cDark * 0.5 + cTeal * 0.45, smoothstep(0.05, 0.85, r));
        float rip = 0.5 + 0.5 * sin(r * 34.0 - t * 2.4);
        float ringMask = smoothstep(0.62, 0.96, rip) * exp(-r * 1.45);
        col = mix(col, cAqua, ringMask * (0.48 + 0.2 * audio_mid));

        for (int i = 0; i < 2; i++) {
          float fi = float(i);
          float baseA = t * 0.68 + fi * 3.14159265;
          float radK = 0.25 + 0.025 * sin(t * 1.4 + fi * 2.0);
          vec2 c = vec2(cos(baseA), sin(baseA)) * radK;
          vec2 dir = vec2(-sin(baseA), cos(baseA));
          vec2 d = p - c;
          float along = dot(d, dir);
          float side = -d.x * dir.y + d.y * dir.x;
          float wiggle = 0.022 * sin(along * 18.0 - t * 4.5 + fi) * smoothstep(0.04, -0.14, along);
          float w = 0.048 * exp(-pow((along - 0.01) / 0.115, 2.0)) * (0.85 + 0.2 * audio_bass);
          w += 0.018 * smoothstep(-0.08, -0.14, along) * smoothstep(-0.18, -0.12, along);
          float fish = smoothstep(w + 0.008, w - 0.006, abs(side - wiggle)) * smoothstep(0.11, 0.06, along) * smoothstep(-0.17, -0.12, along);
          float spot = smoothstep(0.032, 0.018, length(vec2(along - 0.025, side)));
          col = mix(col, mix(cOrange, cWhite, spot * 0.85), fish);
        }

        float ang = atan(p.y, p.x) - t * 0.25;
        float petals = 0.072 + 0.026 * cos(ang * 6.0);
        col = mix(col, cWhite, smoothstep(petals + 0.008, petals - 0.005, r) * (0.94 + 0.06 * audio_high));
        col = mix(col, cOrange, smoothstep(0.026, 0.015, r));""",
    },
    {
        "slug": "turning-sun-rings",
        "name": "Turning Sun Rings",
        "palette": "psych-heat",
        "reference_loop": "taste-celestial-astrolabe-rings-orbit-a-",
        "tags": ["warm", "sun", "rings", "psychedelic", "glow", "pixel"],
        "description": "Warm turning golden rings orbiting a bright cream sun over magenta and burnt orange waves, inspired by Creative Studio loop references and the psych-heat palette.",
        "renderer": render_turning_sun_rings,
        "field_code": """# Turning Sun Rings (Field Pixel)
# Palette: Creative Studio "psych-heat"
# Reference mood: turning golden rings orbiting a warm sun
param float spin = 0.6 [0.1, 1.8];
param float glow = 0.75 [0.3, 1.5];
param float wave = 6.5 [2.0, 14.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
espresso = vec3(0.149, 0.094, 0.067);
magenta = vec3(0.965, 0.114, 0.467);
orange = vec3(0.949, 0.404, 0.137);
gold = vec3(0.890, 0.839, 0.463);
cream = vec3(0.965, 0.918, 0.824);

r = length(p);
ang = atan2(p.y, p.x);
bgWave = 0.5 + 0.5 * sin(p.x * wave + sin(p.y * 5.0 + t * 0.9) * 1.4 - t * 0.8);
col = mix(espresso, magenta * 0.55 + espresso * 0.45, bgWave * 0.72);
col = clamp(col + orange * exp(-r * 3.8) * glow, 0.0, 1.0);
ring1 = smoothstep(0.014, 0.004, abs(r - 0.26));
ring2 = smoothstep(0.011, 0.003, abs(r - 0.37));
col = mix(col, gold, ring1 * 0.9);
col = mix(col, cream, smoothstep(0.105, 0.09, r) + ring2 * 0.35);
""",
        "glsl_body": """        // Palette: Creative Studio "psych-heat"
        vec3 cEspresso = {c0};
        vec3 cMagenta = {c1};
        vec3 cOrange = {c2};
        vec3 cGold = {c3};
        vec3 cCream = {c4};

        float r = length(p);
        float ang = atan(p.y, p.x);
        float wave = 0.5 + 0.5 * sin(p.x * 6.5 + sin(p.y * 5.0 + t * 0.9) * 1.4 - t * 0.8);
        col = mix(cEspresso, cMagenta * 0.55 + cEspresso * 0.45, wave * 0.72);
        col = clamp(col + cOrange * exp(-r * 3.8) * (0.65 + 0.25 * audio_bass) * 0.75, 0.0, 1.0);

        float w0 = 0.008 * sin(ang * 3.0 + t * 0.9);
        float r0 = smoothstep(0.012, 0.003, abs(r - (0.16 + w0))) * (0.35 + 0.65 * smoothstep(-0.15, 0.25, sin(ang * 8.0 + t * 1.98)));
        col = mix(col, cCream, r0 * (0.88 + 0.12 * audio_mid));

        float w1 = 0.008 * sin(ang * 3.0 - t * 0.55);
        float r1 = smoothstep(0.014, 0.0035, abs(r - (0.26 + w1))) * (0.35 + 0.65 * smoothstep(-0.15, 0.25, sin(ang * 12.0 - t * 1.21)));
        col = mix(col, cGold, r1 * (0.88 + 0.12 * audio_mid));

        float w2 = 0.008 * sin(ang * 3.0 + t * 0.35);
        float r2 = smoothstep(0.011, 0.003, abs(r - (0.37 + w2))) * (0.35 + 0.65 * smoothstep(-0.15, 0.25, sin(ang * 16.0 + t * 0.77)));
        col = mix(col, cOrange, r2 * (0.88 + 0.12 * audio_high));

        float w3 = 0.008 * sin(ang * 3.0 - t * 0.25);
        float r3 = smoothstep(0.009, 0.0025, abs(r - (0.47 + w3))) * (0.35 + 0.65 * smoothstep(-0.15, 0.25, sin(ang * 6.0 - t * 0.55)));
        col = mix(col, cMagenta, r3 * 0.88);

        col = mix(col, mix(cGold, cCream, 0.65), smoothstep(0.105 + 0.015 * audio_bass, 0.09, r));""",
    },
    {
        "slug": "night-rain-ripples",
        "name": "Night Rain Ripples",
        "palette": "neon-hit",
        "reference_loop": "taste-rain-rings-between-the-lily-pads",
        "tags": ["rain", "ripples", "neon", "beat", "night", "pixel"],
        "description": "Bright lime, pink, and sky-blue rain circles blooming across quiet dark water to the beat, inspired by Creative Studio loop references and the neon-hit palette.",
        "renderer": render_night_rain_ripples,
        "field_code": """# Night Rain Ripples (Field Pixel)
# Palette: Creative Studio "neon-hit"
# Reference mood: expanding rain rings meeting on dark pond water
param float pace = 0.38 [0.1, 1.0];
param float ringWidth = 85.0 [35.0, 140.0];
param float brightness = 0.95 [0.4, 1.6];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
ink = vec3(0.078, 0.059, 0.086);
lime = vec3(0.722, 1.000, 0.235);
pink = vec3(1.000, 0.561, 0.847);
sky = vec3(0.220, 0.910, 1.000);

pt1 = fract(t * pace);
pt2 = fract(t * pace + 0.33);
pt3 = fract(t * pace + 0.61);

r1 = exp(-abs(length(p - vec2(-0.34, 0.12)) - pt1 * 0.38) * ringWidth) * (1.0 - pt1);
r2 = exp(-abs(length(p - vec2(0.28, -0.10)) - pt2 * 0.38) * ringWidth) * (1.0 - pt2);
r3 = exp(-abs(length(p - vec2(0.02, 0.16)) - pt3 * 0.38) * ringWidth) * (1.0 - pt3);

col = clamp(ink + (lime * r1 + pink * r2 + sky * r3) * brightness, 0.0, 1.0);
""",
        "glsl_body": """        // Palette: Creative Studio "neon-hit"
        vec3 cInk = {c0};
        vec3 cCream = {c1};
        vec3 cLime = {c2};
        vec3 cPink = {c3};
        vec3 cSky = {c4};

        col = mix(cInk, cInk * 1.35 + cSky * 0.06, smoothstep(0.0, 0.9, length(p)));

        for (int i = 0; i < 7; i++) {
          vec2 pos = vec2(0.0);
          float ph = 0.0;
          vec3 dcol = cLime;
          if (i == 0) { pos = vec2(-0.34, 0.12); ph = 0.0; dcol = cLime; }
          else if (i == 1) { pos = vec2(0.28, -0.10); ph = 0.33; dcol = cPink; }
          else if (i == 2) { pos = vec2(0.02, 0.16); ph = 0.61; dcol = cSky; }
          else if (i == 3) { pos = vec2(-0.14, -0.18); ph = 0.17; dcol = cCream; }
          else if (i == 4) { pos = vec2(0.42, 0.20); ph = 0.78; dcol = cLime; }
          else if (i == 5) { pos = vec2(-0.46, -0.14); ph = 0.49; dcol = cSky; }
          else { pos = vec2(0.12, -0.02); ph = 0.85; dcol = cPink; }

          float pt = fract(t * 0.38 + ph);
          float dist = length(p - pos);
          float rr = pt * 0.38;
          float fade = pow(1.0 - pt, 1.35);
          float ring = exp(-abs(dist - rr) * 85.0) * fade;
          float echo = exp(-abs(dist - max(rr - 0.045, 0.0)) * 95.0) * fade * 0.55 * step(0.05, rr);
          float dotG = exp(-dist * 55.0) * smoothstep(0.16, 0.0, pt);
          col = clamp(col + dcol * (ring + echo + dotG * 0.8) * (0.95 + 0.22 * audio_bass + 0.08 * audio_high), 0.0, 1.0);
        }""",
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

        # 1. Write .field file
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
        # Extract default params from field_code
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

        # 2. Render 720x450 .jpg preview and .webp thumbnail
        arr = item["renderer"](pal_colors)
        img = Image.fromarray((np.clip(arr, 0.0, 1.0) * 255.0 + 0.5).astype(np.uint8), mode="RGB")
        prev_path = os.path.join(PREV_DIR, f"{slug}.jpg")
        thumb_path = os.path.join(THUMB_DIR, f"{slug}.webp")
        img.save(prev_path, format="JPEG", quality=92, optimize=True)
        img.save(thumb_path, format="WEBP", quality=88)

        # 3. Write WebGL ES 1.00 embed HTML
        embed_html = build_embed_html(item, pal_colors)
        embed_path = os.path.join(EMBEDS_DIR, f"{slug}.html")
        with open(embed_path, "w", encoding="utf-8") as f:
            f.write(embed_html)

        # 4. Register in index.json and embeds.json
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
