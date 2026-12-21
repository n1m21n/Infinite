#!/usr/bin/env python3
"""Generate batch 2 of original Infinite library patches & audio-reactive WebGL embeds.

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


def render_ember_rose_lantern(pal):
    # khatam-night-ink: #140F16 #FF2E88 #12C6BE #FFD21F #F6F0E2
    c_ink, c_pink, c_teal, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.9
    bass, mid, high = 0.62, 0.55, 0.58
    col = np.broadcast_to(c_ink, (H, W, 3)).copy()

    r = np.hypot(px, py)
    ang = np.arctan2(py, px)

    # Soft outer teal halo rings
    halo_ring = np.sin(r * 24.0 - t * 2.2) * 0.5 + 0.5
    halo = np.exp(-np.maximum(r - 0.12, 0.0) * 4.5) * smoothstep(0.08, 0.55, r)
    col = np.clip(col + c_teal * (halo * 0.28 + halo * np.power(halo_ring, 4.0) * 0.24)[..., None], 0.0, 1.0)

    # Layered rose petals unfolding around center
    for i in range(4):
        fi = float(i)
        petals = 6.0 + fi * 2.0
        spin = t * (0.28 - fi * 0.06) * (1.0 if i % 2 == 0 else -1.0) + fi * 0.55
        base_r = 0.11 + fi * 0.075 + 0.02 * bass
        wave = 0.032 * (0.65 + 0.35 * mid) * np.cos(ang * petals + spin)
        d = r - (base_r + wave)
        fill = smoothstep(0.015, -0.012, d)
        rim = np.exp(-np.abs(d) * 58.0)
        pcol = mix(c_pink, c_gold, fi / 3.0 * 0.55)
        col = mix(col, pcol * (0.34 + 0.12 * (3.0 - fi)), fill * (0.58 - fi * 0.08))
        col = np.clip(col + mix(c_pink, c_gold, 0.35 + fi * 0.18) * rim[..., None] * (0.78 + 0.18 * high), 0.0, 1.0)

    # Warm gold lantern heart
    core = np.exp(-r * r * 140.0)
    col = np.clip(col + c_gold * core[..., None] * (0.95 + 0.25 * bass), 0.0, 1.0)
    col = np.clip(col + c_cream * np.exp(-r * r * 520.0)[..., None] * 0.85, 0.0, 1.0)

    # Drifting cream sparks
    for j in range(10):
        fj = float(j)
        sa = fj * 2.39996 + t * (0.18 + 0.03 * (j % 3))
        sr = 0.22 + 0.24 * (0.5 + 0.5 * np.sin(t * 0.45 + fj * 1.7))
        sx, sy = np.cos(sa) * sr, np.sin(sa) * sr * 0.85
        sd = np.hypot(px - sx, py - sy)
        spark = np.exp(-sd * sd * 3400.0) * (0.55 + 0.45 * np.sin(t * 3.1 + fj * 2.3))
        col = np.clip(col + c_cream * spark[..., None] * (0.75 + 0.35 * high), 0.0, 1.0)

    return col


def render_quiet_room_sunbeam(pal):
    # room-riso: #D4BC9D #1F1B90 #B67261 #626853 #0F0D12
    c_paper, c_indigo, c_clay, c_sage, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.6
    bass, mid, high = 0.56, 0.5, 0.54

    # Warm paper backdrop with soft corner vignette
    col = mix(c_paper, c_paper * 0.90 + c_clay * 0.10, np.clip(np.hypot(px * 0.65, py * 0.95) * 0.85, 0.0, 1.0))

    # Subtle riso grain
    grain = np.sin(px * 420.0 + py * 210.0) * np.cos(py * 380.0 - px * 170.0) * 0.025
    col = np.clip(col + grain[..., None], 0.0, 1.0)

    # Diagonal window light bars
    rot_x = px * 0.82 - py * 0.57
    rot_y = px * 0.57 + py * 0.82
    sway = 0.05 * np.sin(t * 0.55) + 0.03 * bass
    bar_coord = rot_x + sway
    bars = smoothstep(0.08, 0.02, np.abs(np.mod(bar_coord + 0.24, 0.28) - 0.14))
    window_mask = smoothstep(0.68, 0.25, np.abs(bar_coord)) * smoothstep(0.58, 0.15, np.abs(rot_y - 0.04))
    shadow = np.clip(1.0 - bars * window_mask, 0.0, 1.0)

    # Deep indigo shadow side + sage lower sill
    col = mix(col, c_indigo, shadow * 0.56 * smoothstep(0.55, -0.35, rot_x))
    sill = smoothstep(-0.22, -0.26, py + 0.04 * px)
    col = mix(col, c_sage, sill * 0.42)

    # Warm sunlight highlight stripes
    sun_hit = bars * window_mask
    col = np.clip(col + (c_paper * 0.22 + c_clay * 0.12) * sun_hit[..., None] * (0.85 + 0.25 * mid), 0.0, 1.0)

    # Terracotta framed arch shadow motif
    arch_d = np.hypot(px + 0.22, np.maximum(py + 0.04, 0.0)) - 0.28
    arch_line = np.exp(-np.abs(arch_d) * 90.0) * smoothstep(-0.25, -0.20, py)
    col = mix(col, c_clay, np.clip(arch_line * 0.72, 0.0, 1.0))

    # Fine floating dust specks caught in the beam
    for j in range(14):
        fj = float(j)
        dx = -0.55 + np.mod(fj * 0.19 + t * 0.04 * (0.5 + 0.2 * (j % 3)), 1.1)
        dy = -0.28 + 0.62 * np.mod(fj * 0.37 + 0.08 * np.sin(t * 0.9 + fj), 1.0)
        dd = np.hypot(px - dx, py - dy)
        speck = np.exp(-dd * dd * 5200.0) * (0.45 + 0.55 * sun_hit)
        col = mix(col, c_ink, np.clip(speck * 0.45 * (0.8 + 0.3 * high), 0.0, 1.0))

    return col


def render_floating_jelly_bells(pal):
    # yahi-rose-indigo: #11162B #4D4DA4 #CC4764 #D6CD39 #E2E0E1
    c_night, c_indigo, c_rose, c_gold, c_mist = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 2.0
    bass, mid, high = 0.6, 0.52, 0.55

    # Deep indigo night water gradient
    col = mix(c_night, c_indigo * 0.65 + c_night * 0.35, np.clip(v * 0.92, 0.0, 1.0))

    # Soft water light rays from top
    rays = np.power(np.maximum(0.0, np.cos((px - py * 0.35) * 9.0 + t * 0.4)), 4.0) * smoothstep(0.0, 1.0, v)
    col = np.clip(col + c_mist * rays[..., None] * 0.09, 0.0, 1.0)

    # Three rising rose jelly bells
    specs = [(-0.34, -0.05, 0.14, 0.0), (0.04, 0.10, 0.18, 1.9), (0.40, -0.09, 0.12, 3.7)]
    for cx, base_y, rad, ph in specs:
        cy = base_y + 0.06 * np.sin(t * 0.8 + ph) + 0.02 * bass
        pulse = 1.0 + 0.09 * np.sin(t * 2.1 + ph) + 0.06 * bass
        lx = (px - cx) / pulse
        ly = py - cy

        # Soft trailing ribbons below bell
        for s in range(4):
            fs = float(s) - 1.5
            rx = cx + fs * rad * 0.32 + 0.025 * np.sin(ly * 14.0 - t * 2.4 + ph + fs)
            drop = np.maximum(-ly, 0.0)
            ribbon = np.exp(-np.abs(px - rx) * (105.0 + drop * 120.0)) * smoothstep(0.0, -0.03, ly) * smoothstep(-rad * 2.35, -rad * 0.25, ly)
            col = np.clip(col + mix(c_rose, c_gold, 0.25 + 0.15 * np.abs(fs)) * ribbon[..., None] * (0.48 + 0.18 * mid), 0.0, 1.0)

        # Dome bell
        dome_d = np.hypot(lx, ly * 1.18) - rad
        skirt_cut = smoothstep(-rad * 0.06, rad * 0.04, ly + 0.015 * np.cos(lx * 24.0))
        bell_fill = smoothstep(0.012, -0.01, dome_d) * skirt_cut
        bell_rim = np.exp(-np.abs(dome_d) * 75.0) * skirt_cut
        bell_glow = np.exp(-np.maximum(dome_d, 0.0) * 14.0) * skirt_cut

        col = np.clip(col + c_rose * bell_glow[..., None] * 0.32, 0.0, 1.0)
        col = mix(col, mix(c_indigo, c_rose, 0.72), bell_fill * 0.78)
        col = np.clip(col + c_gold * bell_rim[..., None] * (0.85 + 0.25 * high), 0.0, 1.0)
        inner = np.exp(-np.hypot(lx, ly - rad * 0.24) * 18.0) * bell_fill
        col = np.clip(col + c_mist * inner[..., None] * 0.38, 0.0, 1.0)

    return col


def render_drifting_mist_hills(pal):
    # faded-surreal: #DEE2D9 #AF5F52 #C4AE84 #473EC3 #1D1A23
    c_mist, c_clay, c_sand, c_violet, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.4
    bass, mid, high = 0.55, 0.5, 0.5

    # Calm sky blending mist to warm sand
    col = mix(c_sand * 0.85 + c_mist * 0.15, c_mist, np.clip(v * 1.15 - 0.1, 0.0, 1.0))

    # Glowing cream moon
    moon_d = np.hypot(px - 0.26, py - 0.22)
    moon_fill = smoothstep(0.115, 0.105, moon_d)
    moon_halo = np.exp(-np.maximum(moon_d - 0.10, 0.0) * 7.5) * (0.35 + 0.12 * high)
    col = np.clip(col + c_mist * moon_halo[..., None], 0.0, 1.0)
    col = mix(col, c_mist, moon_fill * 0.96)

    # Soft passing cloud bands
    cloud_y1 = 0.16 + 0.015 * np.sin(px * 4.0 - t * 0.3)
    cloud1 = np.exp(-((py - cloud_y1) / 0.042) ** 2) * smoothstep(0.75, 0.1, np.abs(px + 0.28 - 0.08 * np.sin(t * 0.25)))
    col = mix(col, c_mist, cloud1 * 0.58)

    # Four layered drifting hills
    layers = [
        (0.06, 0.09, 2.2, 0.18, c_violet * 0.72 + c_mist * 0.28),
        (-0.04, 0.075, 2.9, 0.32, c_clay * 0.78 + c_sand * 0.22),
        (-0.15, 0.065, 3.6, 0.52, c_violet),
        (-0.27, 0.055, 4.4, 0.78, c_ink * 0.82 + c_violet * 0.18),
    ]
    for base_h, amp, freq, spd, lcol in layers:
        shift = t * spd * 0.35
        ridge = base_h + amp * np.sin(px * freq + shift) + amp * 0.4 * np.cos(px * freq * 1.9 - shift * 0.6)
        mask = smoothstep(ridge + 0.008, ridge - 0.008, py)
        # Subtle mist band at valley base
        valley_mist = np.exp(-np.abs(py - ridge) * 18.0) * 0.22 * (0.85 + 0.2 * mid)
        col = mix(col, c_mist, valley_mist * smoothstep(ridge - 0.12, ridge + 0.06, py))
        col = mix(col, lcol, mask)

    # Gentle bass breath pulse across horizon glow
    horizon = np.exp(-np.abs(py - 0.02) * 10.0) * (0.08 + 0.06 * bass)
    col = np.clip(col + c_sand * horizon[..., None], 0.0, 1.0)
    return col


def render_neon_beat_waves(pal):
    # crosswalk: #9D24E3 #DD2841 #38B8E8 #E3B57D #FFFFFF #222333
    c_purple, c_red, c_sky, c_sand, c_white, c_navy = [vec3_arr(hex_rgb(x)) for x in pal[:6]]
    u, v, px, py, _ = make_grid()
    t = 1.7
    bass, mid, high = 0.65, 0.58, 0.6

    col = np.broadcast_to(c_navy, (H, W, 3)).copy()

    # Swaying beat pendulum center
    cx = 0.14 * np.sin(t * 1.35)
    cy = 0.05 * np.cos(t * 2.7)
    r = np.hypot(px - cx, py - cy)
    ang = np.arctan2(py - cy, px - cx)

    # Concentric beat bands radiating outward
    wave = np.mod(r * 5.2 - t * 1.15, 4.0)
    b0 = smoothstep(0.0, 0.15, wave) * smoothstep(1.05, 0.85, wave)
    b1 = smoothstep(0.95, 1.1, wave) * smoothstep(2.05, 1.85, wave)
    b2 = smoothstep(1.95, 2.1, wave) * smoothstep(3.05, 2.85, wave)
    b3 = smoothstep(2.95, 3.1, wave) * smoothstep(4.0, 3.82, wave)

    fade = np.exp(-r * 1.15) * (0.85 + 0.25 * bass)
    col = np.clip(col + c_purple * b0[..., None] * fade[..., None] * 0.85, 0.0, 1.0)
    col = np.clip(col + c_red * b1[..., None] * fade[..., None] * 0.82, 0.0, 1.0)
    col = np.clip(col + c_sky * b2[..., None] * fade[..., None] * 0.85, 0.0, 1.0)
    col = np.clip(col + c_sand * b3[..., None] * fade[..., None] * 0.78, 0.0, 1.0)

    # Crisp thin white pulse rings
    ring_edge = np.exp(-np.abs(np.mod(r * 5.2 - t * 1.15 + 0.5, 1.0) - 0.5) * 42.0)
    col = np.clip(col + c_white * ring_edge[..., None] * (0.45 + 0.35 * high) * np.exp(-r * 1.25)[..., None], 0.0, 1.0)

    # Vertical sway stem + bright pendulum dot
    stem = np.exp(-np.abs(px - cx * (v * 1.1)) * 90.0) * smoothstep(cy, cy + 0.02, py)
    col = np.clip(col + c_white * stem[..., None] * 0.45, 0.0, 1.0)
    dot = smoothstep(0.058 + 0.014 * bass, 0.044 + 0.014 * bass, r)
    col = mix(col, c_white, dot)
    dot_halo = np.exp(-r * 14.0) * (0.4 + 0.25 * mid)
    col = np.clip(col + c_sky * dot_halo[..., None] * 0.5, 0.0, 1.0)

    # Slight radial tick marks
    ticks = np.power(np.maximum(0.0, np.cos(ang * 12.0)), 18.0) * np.exp(-np.abs(r - 0.36) * 28.0)
    col = np.clip(col + c_sand * ticks[..., None] * 0.72, 0.0, 1.0)
    return col


def render_firefly_reed_dusk(pal):
    # teri-dusk: #EDE8DB #5C41C0 #40284C #E74562 #160C18
    c_cream, c_lav, c_plum, c_rose, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 2.2
    bass, mid, high = 0.58, 0.54, 0.62

    # Evening dusk sky
    horizon_y = 0.42
    sky_t = np.clip((v - horizon_y) / (1.0 - horizon_y), 0.0, 1.0)
    sky = mix(c_rose * 0.75 + c_plum * 0.25, c_lav * 0.65 + c_plum * 0.35, sky_t)
    sky = mix(sky, c_cream * 0.65 + c_rose * 0.35, np.exp(-np.abs(v - horizon_y) * 10.0) * 0.45)

    # Calm water reflection below horizon
    water_t = np.clip((horizon_y - v) / horizon_y, 0.0, 1.0)
    ripple = 0.014 * np.sin(py * 95.0 - t * 2.2 + px * 6.0)
    water = mix(c_rose * 0.42 + c_plum * 0.58, c_ink, np.clip(water_t * 1.15 + ripple, 0.0, 1.0))
    shimmer = np.power(np.maximum(0.0, np.cos((px + ripple * 2.0) * 18.0)), 6.0) * np.exp(-water_t * 4.5)
    water = np.clip(water + c_cream * shimmer[..., None] * (0.22 + 0.1 * mid), 0.0, 1.0)

    col = mix(water, sky, smoothstep(horizon_y - 0.006, horizon_y + 0.006, v))

    # Gently swaying dark reeds along bottom edges
    for i in range(13):
        fi = float(i)
        bx = -0.72 + fi * 0.12
        top_y = -0.14 + 0.24 * (0.5 + 0.5 * np.sin(fi * 2.1))
        sway = (0.025 + 0.015 * bass) * np.sin(t * 1.1 + fi * 0.9) * smoothstep(-0.5, top_y, py)
        rx = bx + sway
        thick = 0.010 * (1.0 - 0.55 * smoothstep(-0.5, top_y, py))
        stalk = smoothstep(thick, thick * 0.3, np.abs(px - rx)) * smoothstep(top_y + 0.01, top_y - 0.02, py)
        col = mix(col, c_ink, stalk * 0.92)
        # Seed head at top of taller reeds
        head_d = np.hypot((px - (bx + sway)) * 2.2, py - (top_y - 0.02))
        col = mix(col, c_ink, smoothstep(0.036, 0.022, head_d) * 0.9)

    # Warm drifting fireflies
    for j in range(14):
        fj = float(j)
        fx = -0.58 + 1.16 * np.mod(fj * 0.27 + 0.06 * np.sin(t * 0.65 + fj * 1.3), 1.0)
        fy = -0.08 + 0.44 * np.mod(fj * 0.41 + 0.08 * np.cos(t * 0.52 + fj * 1.9), 1.0)
        blink = 0.35 + 0.65 * (0.5 + 0.5 * np.sin(t * (2.2 + 0.4 * (j % 4)) + fj * 2.7))
        fd = np.hypot(px - fx, py - fy)
        glow = np.exp(-fd * 28.0) * 0.45 + np.exp(-fd * fd * 2600.0) * 1.1
        col = np.clip(col + c_cream * glow[..., None] * blink * (0.75 + 0.3 * high), 0.0, 1.0)
        col = np.clip(col + c_rose * np.exp(-fd * 14.0)[..., None] * blink * 0.22, 0.0, 1.0)

    return col


ITEMS = [
    {
        "slug": "ember-rose-lantern",
        "name": "Ember Rose Lantern",
        "palette": "khatam-night-ink",
        "reference_loop": "snap-2026-12-19-alpha-thermal-rose-n",
        "tags": ["rose", "lantern", "glow", "warm", "night", "audio-reactive"],
        "description": "Glowing layered pink and gold petals unfolding over deep night ink with soft teal rings and drifting sparks, inspired by Creative Studio loop references and the khatam-night-ink palette.",
        "renderer": render_ember_rose_lantern,
        "field_code": """# Ember Rose Lantern (Field Pixel)
# Palette: Creative Studio "khatam-night-ink"
param float petals = 8.0 [4.0, 14.0];
param float glow = 1.0 [0.4, 1.8];
param float drift = 0.7 [0.1, 2.0];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
r = length(p);
ang = atan(p.y, p.x);
ink = vec3(0.078, 0.059, 0.086);
pink = vec3(1.000, 0.180, 0.533);
teal = vec3(0.071, 0.776, 0.745);
gold = vec3(1.000, 0.824, 0.122);
cream = vec3(0.965, 0.941, 0.886);

halo = exp(-max(r - 0.12, 0.0) * 4.5) * smoothstep(0.08, 0.55, r);
col = clamp(ink + teal * (halo * (0.28 + 0.22 * pow(sin(r * 24.0 - t * drift * 2.2) * 0.5 + 0.5, 4.0))), 0.0, 1.0);
d1 = r - (0.18 + 0.032 * cos(ang * petals + t * drift * 0.4));
col = mix(col, pink * 0.46, smoothstep(0.015, -0.012, d1) * 0.6);
col = clamp(col + gold * exp(-abs(d1) * 58.0) * 0.85 * glow, 0.0, 1.0);
col = clamp(col + gold * exp(-r * r * 140.0) * glow + cream * exp(-r * r * 520.0) * 0.85, 0.0, 1.0);
""",
        "glsl_body": """
        vec3 cInk = vec3(0.078, 0.059, 0.086);
        vec3 cPink = vec3(1.000, 0.180, 0.533);
        vec3 cTeal = vec3(0.071, 0.776, 0.745);
        vec3 cGold = vec3(1.000, 0.824, 0.122);
        vec3 cCream = vec3(0.965, 0.941, 0.886);

        col = cInk;
        float r = length(p);
        float ang = atan(p.y, p.x);

        float haloRing = sin(r * 24.0 - t * 2.2) * 0.5 + 0.5;
        float halo = exp(-max(r - 0.12, 0.0) * 4.5) * smoothstep(0.08, 0.55, r);
        col = clamp(col + cTeal * (halo * 0.28 + halo * pow(max(haloRing, 0.0), 4.0) * (0.20 + 0.18 * audio_bass)), 0.0, 1.0);

        for (int i = 0; i < 4; i++) {
          float fi = float(i);
          float petals = 6.0 + fi * 2.0;
          float dir = mod(fi, 2.0) < 0.5 ? 1.0 : -1.0;
          float spin = t * (0.28 - fi * 0.06) * dir + fi * 0.55;
          float baseR = 0.11 + fi * 0.075 + 0.025 * audio_bass;
          float wave = 0.032 * (0.65 + 0.35 * audio_mid) * cos(ang * petals + spin);
          float d = r - (baseR + wave);
          float fill = smoothstep(0.015, -0.012, d);
          float rim = exp(-abs(d) * 58.0);
          vec3 pcol = mix(cPink, cGold, fi / 3.0 * 0.55);
          col = mix(col, pcol * (0.34 + 0.12 * (3.0 - fi)), fill * (0.58 - fi * 0.08));
          col = clamp(col + mix(cPink, cGold, 0.35 + fi * 0.18) * rim * (0.78 + 0.22 * audio_high), 0.0, 1.0);
        }

        col = clamp(col + cGold * exp(-r * r * 140.0) * (0.95 + 0.3 * audio_bass), 0.0, 1.0);
        col = clamp(col + cCream * exp(-r * r * 520.0) * 0.85, 0.0, 1.0);

        for (int j = 0; j < 10; j++) {
          float fj = float(j);
          float sa = fj * 2.39996 + t * (0.18 + 0.03 * mod(fj, 3.0));
          float sr = 0.22 + 0.24 * (0.5 + 0.5 * sin(t * 0.45 + fj * 1.7));
          vec2 sp = vec2(cos(sa) * sr, sin(sa) * sr * 0.85);
          float sd = length(p - sp);
          float spark = exp(-sd * sd * 3400.0) * (0.55 + 0.45 * sin(t * 3.1 + fj * 2.3));
          col = clamp(col + cCream * spark * (0.75 + 0.35 * audio_high), 0.0, 1.0);
        }
""",
    },
    {
        "slug": "quiet-room-sunbeam",
        "name": "Quiet Room Sunbeam",
        "palette": "room-riso",
        "reference_loop": "calm-ambient",
        "tags": ["sunbeam", "paper", "calm", "warm", "print", "ambient"],
        "description": "Soft slanted window light drifting across warm cream paper grain, deep indigo shadows, and floating terracotta dust specks, inspired by Creative Studio mood boards and the room-riso palette.",
        "renderer": render_quiet_room_sunbeam,
        "field_code": """# Quiet Room Sunbeam (Field Pixel)
# Palette: Creative Studio "room-riso"
param float sway = 0.05 [0.0, 0.18];
param float shadow = 0.56 [0.2, 0.9];
param float grain = 0.025 [0.0, 0.08];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
paper = vec3(0.831, 0.737, 0.616);
indigo = vec3(0.122, 0.106, 0.565);
clay = vec3(0.714, 0.447, 0.380);
sage = vec3(0.384, 0.408, 0.325);

col = mix(paper, paper * 0.9 + clay * 0.1, clamp(length(vec2(p.x * 0.65, p.y * 0.95)) * 0.85, 0.0, 1.0));
col = clamp(col + sin(p.x * 420.0 + p.y * 210.0) * cos(p.y * 380.0 - p.x * 170.0) * grain, 0.0, 1.0);

rx = p.x * 0.82 - p.y * 0.57 + sway * sin(t * 0.55);
ry = p.x * 0.57 + p.y * 0.82;
bars = smoothstep(0.08, 0.02, abs(mod(rx + 0.24, 0.28) - 0.14));
mask = smoothstep(0.68, 0.25, abs(rx)) * smoothstep(0.58, 0.15, abs(ry - 0.04));
col = mix(col, indigo, clamp(1.0 - bars * mask, 0.0, 1.0) * shadow * smoothstep(0.55, -0.35, rx));
col = mix(col, sage, smoothstep(-0.22, -0.26, p.y + 0.04 * p.x) * 0.42);
col = clamp(col + (paper * 0.22 + clay * 0.12) * bars * mask, 0.0, 1.0);
""",
        "glsl_body": """
        vec3 cPaper = vec3(0.831, 0.737, 0.616);
        vec3 cIndigo = vec3(0.122, 0.106, 0.565);
        vec3 cClay = vec3(0.714, 0.447, 0.380);
        vec3 cSage = vec3(0.384, 0.408, 0.325);
        vec3 cInk = vec3(0.059, 0.051, 0.071);

        col = mix(cPaper, cPaper * 0.90 + cClay * 0.10, clamp(length(vec2(p.x * 0.65, p.y * 0.95)) * 0.85, 0.0, 1.0));
        float g = sin(p.x * 420.0 + p.y * 210.0) * cos(p.y * 380.0 - p.x * 170.0) * 0.025;
        col = clamp(col + g, 0.0, 1.0);

        float rx = p.x * 0.82 - p.y * 0.57 + 0.05 * sin(t * 0.55) + 0.03 * audio_bass;
        float ry = p.x * 0.57 + p.y * 0.82;
        float bars = smoothstep(0.08, 0.02, abs(mod(rx + 0.24, 0.28) - 0.14));
        float wMask = smoothstep(0.68, 0.25, abs(rx)) * smoothstep(0.58, 0.15, abs(ry - 0.04));
        float shadow = clamp(1.0 - bars * wMask, 0.0, 1.0);

        col = mix(col, cIndigo, shadow * 0.56 * smoothstep(0.55, -0.35, rx));
        float sill = smoothstep(-0.22, -0.26, p.y + 0.04 * p.x);
        col = mix(col, cSage, sill * 0.42);

        float sunHit = bars * wMask;
        col = clamp(col + (cPaper * 0.22 + cClay * 0.12) * sunHit * (0.85 + 0.25 * audio_mid), 0.0, 1.0);

        float archD = length(vec2(p.x + 0.22, max(p.y + 0.04, 0.0))) - 0.28;
        float archLine = exp(-abs(archD) * 90.0) * smoothstep(-0.25, -0.20, p.y);
        col = mix(col, cClay, clamp(archLine * 0.72, 0.0, 1.0));

        for (int j = 0; j < 14; j++) {
          float fj = float(j);
          float dx = -0.55 + mod(fj * 0.19 + t * 0.04 * (0.5 + 0.2 * mod(fj, 3.0)), 1.1);
          float dy = -0.28 + 0.62 * mod(fj * 0.37 + 0.08 * sin(t * 0.9 + fj), 1.0);
          float dd = length(p - vec2(dx, dy));
          float speck = exp(-dd * dd * 5200.0) * (0.45 + 0.55 * sunHit);
          col = mix(col, cInk, clamp(speck * 0.45 * (0.8 + 0.3 * audio_high), 0.0, 1.0));
        }
""",
    },
    {
        "slug": "floating-jelly-bells",
        "name": "Floating Jelly Bells",
        "palette": "yahi-rose-indigo",
        "reference_loop": "taste-three-rose-jellies-rising-together",
        "tags": ["jellyfish", "rose", "indigo", "calm", "water", "audio-reactive"],
        "description": "Three glowing rose and indigo bell shapes rising gently through deep night water with gold rims and swaying ribbons, inspired by Creative Studio loop references and the yahi-rose-indigo palette.",
        "renderer": render_floating_jelly_bells,
        "field_code": """# Floating Jelly Bells (Field Pixel)
# Palette: Creative Studio "yahi-rose-indigo"
param float pulse = 0.09 [0.02, 0.22];
param float drift = 0.8 [0.2, 2.0];
param float glow = 1.0 [0.4, 1.8];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
night = vec3(0.067, 0.086, 0.169);
indigo = vec3(0.302, 0.302, 0.643);
rose = vec3(0.800, 0.278, 0.392);
gold = vec3(0.839, 0.804, 0.224);
mist = vec3(0.886, 0.878, 0.882);

col = mix(night, indigo * 0.65 + night * 0.35, clamp(uv.y * 0.92, 0.0, 1.0));
rays = pow(max(0.0, cos((p.x - p.y * 0.35) * 9.0 + t * drift * 0.5)), 4.0) * smoothstep(0.0, 1.0, uv.y);
col = clamp(col + mist * rays * 0.09, 0.0, 1.0);

sc = 1.0 + pulse * sin(t * drift * 2.4);
lp = vec2(p.x / sc, p.y - 0.06 * sin(t * drift));
dd = length(vec2(lp.x, lp.y * 1.18)) - 0.17;
sk = smoothstep(-0.01, 0.008, lp.y + 0.015 * cos(lp.x * 24.0));
col = clamp(col + rose * exp(-max(dd, 0.0) * 14.0) * sk * 0.35 * glow, 0.0, 1.0);
col = mix(col, mix(indigo, rose, 0.72), smoothstep(0.012, -0.01, dd) * sk * 0.78);
col = clamp(col + gold * exp(-abs(dd) * 75.0) * sk * 0.9 * glow, 0.0, 1.0);
""",
        "glsl_body": """
        vec3 cNight = vec3(0.067, 0.086, 0.169);
        vec3 cIndigo = vec3(0.302, 0.302, 0.643);
        vec3 cRose = vec3(0.800, 0.278, 0.392);
        vec3 cGold = vec3(0.839, 0.804, 0.224);
        vec3 cMist = vec3(0.886, 0.878, 0.882);

        col = mix(cNight, cIndigo * 0.65 + cNight * 0.35, clamp(uv.y * 0.92, 0.0, 1.0));
        float rays = pow(max(0.0, cos((p.x - p.y * 0.35) * 9.0 + t * 0.4)), 4.0) * smoothstep(0.0, 1.0, uv.y);
        col = clamp(col + cMist * rays * 0.09, 0.0, 1.0);

        for (int k = 0; k < 3; k++) {
          float cx = k == 0 ? -0.34 : (k == 1 ? 0.04 : 0.40);
          float baseY = k == 0 ? -0.05 : (k == 1 ? 0.10 : -0.09);
          float rad = k == 0 ? 0.14 : (k == 1 ? 0.18 : 0.12);
          float ph = k == 0 ? 0.0 : (k == 1 ? 1.9 : 3.7);

          float cy = baseY + 0.06 * sin(t * 0.8 + ph) + 0.025 * audio_bass;
          float pulse = 1.0 + 0.09 * sin(t * 2.1 + ph) + 0.06 * audio_bass;
          float lx = (p.x - cx) / pulse;
          float ly = p.y - cy;

          for (int s = 0; s < 4; s++) {
            float fs = float(s) - 1.5;
            float rx = cx + fs * rad * 0.32 + 0.025 * sin(ly * 14.0 - t * 2.4 + ph + fs);
            float drop = max(-ly, 0.0);
            float ribbon = exp(-abs(p.x - rx) * (105.0 + drop * 120.0)) * smoothstep(0.0, -0.03, ly) * smoothstep(-rad * 2.35, -rad * 0.25, ly);
            col = clamp(col + mix(cRose, cGold, 0.25 + 0.15 * abs(fs)) * ribbon * (0.48 + 0.22 * audio_mid), 0.0, 1.0);
          }

          float domeD = length(vec2(lx, ly * 1.18)) - rad;
          float skirtCut = smoothstep(-rad * 0.06, rad * 0.04, ly + 0.015 * cos(lx * 24.0));
          float bellFill = smoothstep(0.012, -0.01, domeD) * skirtCut;
          float bellRim = exp(-abs(domeD) * 75.0) * skirtCut;
          float bellGlow = exp(-max(domeD, 0.0) * 14.0) * skirtCut;

          col = clamp(col + cRose * bellGlow * 0.32, 0.0, 1.0);
          col = mix(col, mix(cIndigo, cRose, 0.72), bellFill * 0.78);
          col = clamp(col + cGold * bellRim * (0.85 + 0.25 * audio_high), 0.0, 1.0);
          float inner = exp(-length(vec2(lx, ly - rad * 0.24)) * 18.0) * bellFill;
          col = clamp(col + cMist * inner * 0.38, 0.0, 1.0);
        }
""",
    },
    {
        "slug": "drifting-mist-hills",
        "name": "Drifting Mist Hills",
        "palette": "faded-surreal",
        "reference_loop": "taste-slow-night-train-through-a-misty-v",
        "tags": ["hills", "mist", "moon", "calm", "dream", "ambient"],
        "description": "Soft layered hills drifting beneath a glowing moon with calm mist bands and faded evening clouds, inspired by Creative Studio loop references and the faded-surreal palette.",
        "renderer": render_drifting_mist_hills,
        "field_code": """# Drifting Mist Hills (Field Pixel)
# Palette: Creative Studio "faded-surreal"
param float speed = 0.35 [0.05, 1.5];
param float mist = 0.22 [0.0, 0.6];
param float moon = 0.11 [0.05, 0.2];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
cMist = vec3(0.871, 0.886, 0.851);
cClay = vec3(0.686, 0.373, 0.322);
cSand = vec3(0.769, 0.682, 0.518);
cViolet = vec3(0.278, 0.243, 0.765);
cInk = vec3(0.114, 0.102, 0.137);

col = mix(cSand * 0.85 + cMist * 0.15, cMist, clamp(uv.y * 1.15 - 0.1, 0.0, 1.0));
md = length(p - vec2(0.26, 0.22));
col = clamp(col + cMist * exp(-max(md - moon + 0.01, 0.0) * 7.5) * 0.35, 0.0, 1.0);
col = mix(col, cMist, smoothstep(moon + 0.005, moon - 0.005, md) * 0.96);

r1 = 0.06 + 0.09 * sin(p.x * 2.2 + t * speed * 0.18);
r2 = -0.05 + 0.075 * sin(p.x * 2.9 + t * speed * 0.32);
r3 = -0.17 + 0.065 * sin(p.x * 3.6 + t * speed * 0.52);
col = mix(col, cMist, exp(-abs(p.y - r1) * 18.0) * mist);
col = mix(col, mix(cViolet, cMist, 0.28), smoothstep(r1 + 0.008, r1 - 0.008, p.y));
col = mix(col, mix(cClay, cSand, 0.22), smoothstep(r2 + 0.008, r2 - 0.008, p.y));
col = mix(col, cInk, smoothstep(r3 + 0.008, r3 - 0.008, p.y));
""",
        "glsl_body": """
        vec3 cMist = vec3(0.871, 0.886, 0.851);
        vec3 cClay = vec3(0.686, 0.373, 0.322);
        vec3 cSand = vec3(0.769, 0.682, 0.518);
        vec3 cViolet = vec3(0.278, 0.243, 0.765);
        vec3 cInk = vec3(0.114, 0.102, 0.137);

        col = mix(cSand * 0.85 + cMist * 0.15, cMist, clamp(uv.y * 1.15 - 0.1, 0.0, 1.0));
        float moonD = length(p - vec2(0.26, 0.22));
        float moonFill = smoothstep(0.115, 0.105, moonD);
        float moonHalo = exp(-max(moonD - 0.10, 0.0) * 7.5) * (0.35 + 0.12 * audio_high);
        col = clamp(col + cMist * moonHalo, 0.0, 1.0);
        col = mix(col, cMist, moonFill * 0.96);

        float cloudY1 = 0.16 + 0.015 * sin(p.x * 4.0 - t * 0.3);
        float cloud1 = exp(-pow((p.y - cloudY1) / 0.042, 2.0)) * smoothstep(0.75, 0.1, abs(p.x + 0.28 - 0.08 * sin(t * 0.25)));
        col = mix(col, cMist, cloud1 * 0.58);

        for (int i = 0; i < 4; i++) {
          float baseH = i == 0 ? 0.06 : (i == 1 ? -0.04 : (i == 2 ? -0.15 : -0.27));
          float amp = i == 0 ? 0.09 : (i == 1 ? 0.075 : (i == 2 ? 0.065 : 0.055));
          float freq = i == 0 ? 2.2 : (i == 1 ? 2.9 : (i == 2 ? 3.6 : 4.4));
          float spd = i == 0 ? 0.18 : (i == 1 ? 0.32 : (i == 2 ? 0.52 : 0.78));
          vec3 lcol = i == 0 ? (cViolet * 0.72 + cMist * 0.28) : (i == 1 ? (cClay * 0.78 + cSand * 0.22) : (i == 2 ? cViolet : (cInk * 0.82 + cViolet * 0.18)));
          float shift = t * spd * 0.35;
          float ridge = baseH + amp * sin(p.x * freq + shift) + amp * 0.4 * cos(p.x * freq * 1.9 - shift * 0.6);
          float mask = smoothstep(ridge + 0.008, ridge - 0.008, p.y);
          float vMist = exp(-abs(p.y - ridge) * 18.0) * 0.22 * (0.85 + 0.2 * audio_mid);
          col = mix(col, cMist, vMist * smoothstep(ridge - 0.12, ridge + 0.06, p.y));
          col = mix(col, lcol, mask);
        }

        float horizon = exp(-abs(p.y - 0.02) * 10.0) * (0.08 + 0.06 * audio_bass);
        col = clamp(col + cSand * horizon, 0.0, 1.0);
""",
    },
    {
        "slug": "neon-beat-waves",
        "name": "Neon Beat Waves",
        "palette": "crosswalk",
        "reference_loop": "taste-thermal-metronome-beats-out-concen",
        "tags": ["beat", "waves", "rings", "bright", "music", "audio-reactive"],
        "description": "Bold purple, red, sky-blue, and sand beat rings radiating outward from a swaying pendulum dot on dark navy, inspired by Creative Studio loop references and the crosswalk palette.",
        "renderer": render_neon_beat_waves,
        "field_code": """# Neon Beat Waves (Field Pixel)
# Palette: Creative Studio "crosswalk"
param float speed = 1.15 [0.2, 3.0];
param float rings = 5.2 [2.0, 10.0];
param float sway = 0.14 [0.0, 0.35];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
navy = vec3(0.133, 0.137, 0.200);
purple = vec3(0.616, 0.141, 0.890);
red = vec3(0.867, 0.157, 0.255);
sky = vec3(0.220, 0.722, 0.910);
sand = vec3(0.890, 0.710, 0.490);
white = vec3(1.000, 1.000, 1.000);

cx = sway * sin(t * 1.35);
cy = 0.05 * cos(t * 2.7);
r = length(p - vec2(cx, cy));
w = mod(r * rings - t * speed, 4.0);
fade = exp(-r * 1.15);
col = navy;
col = clamp(col + purple * smoothstep(0.0, 0.15, w) * smoothstep(1.05, 0.85, w) * fade * 0.85, 0.0, 1.0);
col = clamp(col + red * smoothstep(0.95, 1.1, w) * smoothstep(2.05, 1.85, w) * fade * 0.82, 0.0, 1.0);
col = clamp(col + sky * smoothstep(1.95, 2.1, w) * smoothstep(3.05, 2.85, w) * fade * 0.85, 0.0, 1.0);
col = clamp(col + sand * smoothstep(2.95, 3.1, w) * smoothstep(4.0, 3.82, w) * fade * 0.78, 0.0, 1.0);
col = mix(col, white, smoothstep(0.058, 0.044, r));
""",
        "glsl_body": """
        vec3 cPurple = vec3(0.616, 0.141, 0.890);
        vec3 cRed = vec3(0.867, 0.157, 0.255);
        vec3 cSky = vec3(0.220, 0.722, 0.910);
        vec3 cSand = vec3(0.890, 0.710, 0.490);
        vec3 cWhite = vec3(1.000, 1.000, 1.000);
        vec3 cNavy = vec3(0.133, 0.137, 0.200);

        col = cNavy;
        float cx = 0.14 * sin(t * 1.35);
        float cy = 0.05 * cos(t * 2.7);
        float r = length(p - vec2(cx, cy));
        float ang = atan(p.y - cy, p.x - cx);

        float wave = mod(r * 5.2 - t * 1.15, 4.0);
        float b0 = smoothstep(0.0, 0.15, wave) * smoothstep(1.05, 0.85, wave);
        float b1 = smoothstep(0.95, 1.1, wave) * smoothstep(2.05, 1.85, wave);
        float b2 = smoothstep(1.95, 2.1, wave) * smoothstep(3.05, 2.85, wave);
        float b3 = smoothstep(2.95, 3.1, wave) * smoothstep(4.0, 3.82, wave);

        float fade = exp(-r * 1.15) * (0.85 + 0.25 * audio_bass);
        col = clamp(col + cPurple * b0 * fade * 0.85, 0.0, 1.0);
        col = clamp(col + cRed * b1 * fade * 0.82, 0.0, 1.0);
        col = clamp(col + cSky * b2 * fade * 0.85, 0.0, 1.0);
        col = clamp(col + cSand * b3 * fade * 0.78, 0.0, 1.0);

        float ringEdge = exp(-abs(mod(r * 5.2 - t * 1.15 + 0.5, 1.0) - 0.5) * 42.0);
        col = clamp(col + cWhite * ringEdge * (0.45 + 0.35 * audio_high) * exp(-r * 1.25), 0.0, 1.0);

        float stem = exp(-abs(p.x - cx * (uv.y * 1.1)) * 90.0) * smoothstep(cy, cy + 0.02, p.y);
        col = clamp(col + cWhite * stem * 0.45, 0.0, 1.0);
        float dotR = 0.058 + 0.014 * audio_bass;
        float dotMask = smoothstep(dotR, dotR - 0.014, r);
        col = mix(col, cWhite, dotMask);
        col = clamp(col + cSky * exp(-r * 14.0) * (0.4 + 0.25 * audio_mid) * 0.5, 0.0, 1.0);

        float ticks = pow(max(0.0, cos(ang * 12.0)), 18.0) * exp(-abs(r - 0.36) * 28.0);
        col = clamp(col + cSand * ticks * 0.72, 0.0, 1.0);
""",
    },
    {
        "slug": "firefly-reed-dusk",
        "name": "Firefly Reed Dusk",
        "palette": "teri-dusk",
        "reference_loop": "taste-fireflies-over-reeds-and-dusk-wate",
        "tags": ["fireflies", "dusk", "reeds", "water", "calm", "night"],
        "description": "Warm glowing fireflies rising above swaying dark reeds and calm plum water reflecting a rose-and-lavender evening sky, inspired by Creative Studio loop references and the teri-dusk palette.",
        "renderer": render_firefly_reed_dusk,
        "field_code": """# Firefly Reed Dusk (Field Pixel)
# Palette: Creative Studio "teri-dusk"
param float sway = 0.03 [0.0, 0.1];
param float shimmer = 0.22 [0.0, 0.6];
param float glow = 1.0 [0.4, 1.8];

p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
cream = vec3(0.929, 0.910, 0.859);
lav = vec3(0.361, 0.255, 0.753);
plum = vec3(0.251, 0.157, 0.298);
rose = vec3(0.906, 0.271, 0.384);
ink = vec3(0.086, 0.047, 0.094);

hy = 0.42;
sky = mix(rose * 0.75 + plum * 0.25, lav * 0.65 + plum * 0.35, clamp((uv.y - hy) / (1.0 - hy), 0.0, 1.0));
sky = mix(sky, cream * 0.65 + rose * 0.35, exp(-abs(uv.y - hy) * 10.0) * 0.45);
wt = clamp((hy - uv.y) / hy, 0.0, 1.0);
rip = 0.014 * sin(p.y * 95.0 - t * 2.2 + p.x * 6.0);
water = mix(rose * 0.42 + plum * 0.58, ink, clamp(wt * 1.15 + rip, 0.0, 1.0));
water = clamp(water + cream * pow(max(0.0, cos((p.x + rip * 2.0) * 18.0)), 6.0) * exp(-wt * 4.5) * shimmer, 0.0, 1.0);
col = mix(water, sky, smoothstep(hy - 0.006, hy + 0.006, uv.y));
col = clamp(col + cream * exp(-length(p - vec2(0.18 * sin(t * 0.6), 0.08 + 0.06 * cos(t * 0.8))) * 22.0) * glow, 0.0, 1.0);
""",
        "glsl_body": """
        vec3 cCream = vec3(0.929, 0.910, 0.859);
        vec3 cLav = vec3(0.361, 0.255, 0.753);
        vec3 cPlum = vec3(0.251, 0.157, 0.298);
        vec3 cRose = vec3(0.906, 0.271, 0.384);
        vec3 cInk = vec3(0.086, 0.047, 0.094);

        float hy = 0.42;
        float skyT = clamp((uv.y - hy) / (1.0 - hy), 0.0, 1.0);
        vec3 sky = mix(cRose * 0.75 + cPlum * 0.25, cLav * 0.65 + cPlum * 0.35, skyT);
        sky = mix(sky, cCream * 0.65 + cRose * 0.35, exp(-abs(uv.y - hy) * 10.0) * 0.45);

        float wt = clamp((hy - uv.y) / hy, 0.0, 1.0);
        float rip = 0.014 * sin(p.y * 95.0 - t * 2.2 + p.x * 6.0);
        vec3 water = mix(cRose * 0.42 + cPlum * 0.58, cInk, clamp(wt * 1.15 + rip, 0.0, 1.0));
        float shimmer = pow(max(0.0, cos((p.x + rip * 2.0) * 18.0)), 6.0) * exp(-wt * 4.5);
        water = clamp(water + cCream * shimmer * (0.22 + 0.12 * audio_mid), 0.0, 1.0);

        col = mix(water, sky, smoothstep(hy - 0.006, hy + 0.006, uv.y));

        for (int i = 0; i < 13; i++) {
          float fi = float(i);
          float bx = -0.72 + fi * 0.12;
          float topY = -0.14 + 0.24 * (0.5 + 0.5 * sin(fi * 2.1));
          float sway = (0.025 + 0.015 * audio_bass) * sin(t * 1.1 + fi * 0.9) * smoothstep(-0.5, topY, p.y);
          float rx = bx + sway;
          float thick = 0.010 * (1.0 - 0.55 * smoothstep(-0.5, topY, p.y));
          float stalk = smoothstep(thick, thick * 0.3, abs(p.x - rx)) * smoothstep(topY + 0.01, topY - 0.02, p.y);
          col = mix(col, cInk, stalk * 0.92);
          float headD = length(vec2((p.x - rx) * 2.2, p.y - (topY - 0.02)));
          col = mix(col, cInk, smoothstep(0.036, 0.022, headD) * 0.9);
        }

        for (int j = 0; j < 14; j++) {
          float fj = float(j);
          float fx = -0.58 + 1.16 * mod(fj * 0.27 + 0.06 * sin(t * 0.65 + fj * 1.3), 1.0);
          float fy = -0.08 + 0.44 * mod(fj * 0.41 + 0.08 * cos(t * 0.52 + fj * 1.9), 1.0);
          float blink = 0.35 + 0.65 * (0.5 + 0.5 * sin(t * (2.2 + 0.4 * mod(fj, 4.0)) + fj * 2.7));
          float fd = length(p - vec2(fx, fy));
          float g = exp(-fd * 28.0) * 0.45 + exp(-fd * fd * 2600.0) * 1.1;
          col = clamp(col + cCream * g * blink * (0.75 + 0.3 * audio_high), 0.0, 1.0);
          col = clamp(col + cRose * exp(-fd * 14.0) * blink * 0.22, 0.0, 1.0);
        }
""",
    },
]


def build_embed_html(item: dict, pal_colors: list[str]) -> str:
    slug = item["slug"]
    title = item["name"]
    desc = item["description"]
    palette = item["palette"]
    pal_str = " ".join(pal_colors)
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0, viewport-fit=cover">
  <meta name="theme-color" content="#151930">
  <title>{title}: audio-reactive visual | Infinite</title>
  <meta name="description" content="{desc} Free to embed.">
  <link rel="canonical" href="https://infinitedevices.org/embeds/{slug}.html">
  <style>
    :root {{ --ground: #151930; --glass: rgba(32, 38, 63, 0.78); --ink: #EEF1FA; --ember: #FF6B35; --signal: #A7B1FF; --shadow: rgba(4, 5, 14, 0.45); }}
    * {{ box-sizing: border-box; margin: 0; padding: 0; }}
    html, body {{ width: 100%; height: 100%; overflow: hidden; background: var(--ground); font-family: Geist, system-ui, -apple-system, "Segoe UI", sans-serif; }}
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

        // Palette: Creative Studio "{palette}" ({pal_str})
{item["glsl_body"]}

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
