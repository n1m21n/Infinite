#!/usr/bin/env python3
"""Generate batch 6 of original Infinite library patches & audio-reactive WebGL embeds.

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


def seg_dist(px, py, ax, ay, bx, by):
    pax, pay = px - ax, py - ay
    bax, bay = bx - ax, by - ay
    h = np.clip((pax * bax + pay * bay) / (bax * bax + bay * bay + 1e-12), 0.0, 1.0)
    return np.hypot(pax - bax * h, pay - bay * h)


def rotate2d(x, y, ang):
    c, s = np.cos(ang), np.sin(ang)
    return x * c - y * s, x * s + y * c


def render_daylight_kite_tail(pal):
    # connection-daylight: #5EB0FF #FFC9CF #FF4E1A #F0177A #0010F2 #FFC400 #0F9F5C #121114
    c_sky, c_blush, c_orange, c_pink, c_cobalt, c_gold, c_green, c_ink = [
        vec3_arr(hex_rgb(x)) for x in pal[:8]
    ]
    u, v, px, py, _ = make_grid()
    t = 1.4
    bass, mid, high = 0.60, 0.54, 0.62

    # Bright daylight sky gradient with soft blush horizon
    col = mix(c_blush, c_sky, smoothstep(-0.46, 0.28, py))

    # Sun halo in upper left
    sun_pos = (-0.52, 0.29)
    sd = np.hypot(px - sun_pos[0], py - sun_pos[1])
    col = mix(col, c_gold, smoothstep(0.115 + 0.015 * bass, 0.095, sd))
    col = mix(col, c_gold, np.exp(-sd * 5.2) * 0.22)

    # Drifting soft clouds
    clouds = [
        (-0.36 + 0.04 * np.sin(t * 0.35), -0.18, 0.16, 0.065),
        (-0.22 + 0.04 * np.sin(t * 0.35), -0.14, 0.11, 0.055),
        (0.42 - 0.03 * np.sin(t * 0.28), 0.18, 0.14, 0.055),
        (0.54 - 0.03 * np.sin(t * 0.28), 0.15, 0.10, 0.045),
    ]
    white = vec3_arr((0.99, 0.98, 0.96))
    for cx, cy, rx, ry in clouds:
        cd = np.hypot((px - cx) / rx, (py - cy) / ry)
        col = mix(col, white, smoothstep(1.04, 0.86, cd) * 0.92)

    # Gentle kite sway
    kx = 0.14 + 0.045 * np.sin(t * 1.1)
    ky = 0.12 + 0.030 * np.cos(t * 1.6)
    ang = 0.24 + 0.10 * np.sin(t * 1.3)

    # Flowing kite tail string + ribbons
    tail_x = kx - 0.02
    tail_y = ky - 0.20
    # Sample curve distance for tail
    d_tail = np.full_like(px, 10.0)
    prev_x, prev_y = tail_x, tail_y
    bow_colors = [c_pink, c_gold, c_green, c_cobalt, c_orange]
    bows = []
    for i in range(1, 20):
        s = i / 19.0
        nx = tail_x - s * 0.72 + 0.048 * np.sin(s * 7.5 - t * 2.8) * (0.75 + 0.45 * mid)
        ny = tail_y - s * 0.34 + 0.036 * np.cos(s * 6.2 - t * 2.2)
        d_tail = np.minimum(d_tail, seg_dist(px, py, prev_x, prev_y, nx, ny))
        if i in (3, 6, 9, 12, 15):
            bows.append((nx, ny, np.arctan2(ny - prev_y, nx - prev_x), bow_colors[(i // 3 - 1) % 5]))
        prev_x, prev_y = nx, ny
    col = mix(col, c_ink, smoothstep(0.008, 0.0025, d_tail) * 0.88)

    # Ribbon bows along tail
    for bx, by, ba, bc in bows:
        lx, ly = rotate2d(px - bx, py - by, -ba)
        bow = np.maximum(
            smoothstep(0.006, 0.001, np.abs(ly) - 0.030 * np.abs(lx) / 0.055) * smoothstep(0.060, 0.050, np.abs(lx)),
            smoothstep(0.016, 0.010, np.hypot(lx, ly)),
        )
        col = mix(col, bc, bow)
        col = mix(col, c_ink, smoothstep(0.005, 0.0015, np.abs(np.hypot(lx, ly) - 0.015)) * 0.75)

    # Diamond kite body with four crisp coloured quadrants
    qx, qy = rotate2d(px - kx, py - ky, -ang)
    sx, sy = qx / 0.165, qy / 0.225
    kite_d = np.abs(sx) + np.abs(sy)
    inside = smoothstep(1.02, 0.98, kite_d)
    # Four colour panels
    panel_col = np.where((qx >= 0)[..., None], c_orange, c_pink)
    panel_col = np.where((qy >= 0)[..., None], np.where((qx >= 0)[..., None], c_gold, c_cobalt), panel_col)
    # Inner stripe accent
    inner = smoothstep(0.56, 0.52, kite_d)
    panel_col = mix(panel_col, c_green, inner * 0.25 * high)
    col = mix(col, panel_col, inside)
    # Crisp dark outline + cross spars
    outline = smoothstep(0.045, 0.015, np.abs(kite_d - 1.0))
    spar_v = smoothstep(0.006, 0.002, np.abs(qx)) * inside
    spar_h = smoothstep(0.006, 0.002, np.abs(qy - 0.02)) * inside
    col = mix(col, c_ink, np.clip(outline + spar_v + spar_h, 0.0, 1.0))

    # Small rolling hill at very bottom
    hill = -0.37 + 0.055 * np.sin(px * 3.1 + 0.7)
    col = mix(col, c_green, smoothstep(hill + 0.008, hill - 0.006, py))
    col = mix(col, c_ink, smoothstep(0.006, 0.002, np.abs(py - hill)) * 0.55)
    return np.clip(col, 0.0, 1.0)


def render_cable_patch_loops(pal):
    # connection-cable: #DCDFE4 #0C0D11 #FF4B1F #2036FF #FFA3D7 #CFFF3D #FF3D9A #7B4DFF
    c_plate, c_ink, c_orange, c_cobalt, c_blush, c_lime, c_pink, c_violet = [
        vec3_arr(hex_rgb(x)) for x in pal[:8]
    ]
    u, v, px, py, _ = make_grid()
    t = 1.6
    bass, mid, high = 0.62, 0.56, 0.60

    # Brushed studio panel surface
    grain = 0.012 * np.sin(py * 240.0) + 0.008 * np.sin(px * 18.0)
    col = np.clip(c_plate + grain[..., None], 0.0, 1.0)

    # Subtle panel divider lines & corner screws
    col = mix(col, c_ink, smoothstep(0.004, 0.001, np.abs(px + 0.36)) * 0.14)
    col = mix(col, c_ink, smoothstep(0.004, 0.001, np.abs(px - 0.36)) * 0.14)
    col = mix(col, c_ink, smoothstep(0.005, 0.0015, np.abs(py - 0.39)) * 0.18)

    # Grid of circular patch jacks
    jacks_x = [-0.52, -0.26, 0.0, 0.26, 0.52]
    jacks_y = [0.22, -0.02, -0.26]
    for jy in jacks_y:
        for jx in jacks_x:
            jd = np.hypot(px - jx, py - jy)
            # Outer nut ring
            col = mix(col, c_ink, smoothstep(0.060, 0.054, jd) * 0.14)
            col = mix(col, vec3_arr((0.95, 0.96, 0.98)), smoothstep(0.050, 0.044, jd))
            col = mix(col, c_ink, smoothstep(0.048, 0.042, np.abs(jd - 0.046)) * 0.08)
            col = mix(col, c_ink, smoothstep(0.027, 0.022, jd))

    # Braided looping patch cords draping with gravity + audio sway
    cables = [
        ((-0.52, 0.22), (0.00, -0.02), c_orange, 0.24, 0.0),
        ((-0.26, 0.22), (0.52, 0.22), c_cobalt, 0.31, 1.1),
        ((-0.52, -0.02), (0.26, -0.26), c_lime, 0.26, 2.2),
        ((0.00, 0.22), (-0.26, -0.26), c_pink, 0.28, 3.0),
        ((0.26, 0.22), (0.52, -0.26), c_violet, 0.22, 4.1),
    ]
    for (ax, ay), (bx, by), cc, sag, ph in cables:
        sway = 0.032 * np.sin(t * 1.5 + ph) * (0.7 + 0.6 * bass)
        cx = 0.5 * (ax + bx) + sway
        cy = 0.5 * (ay + by) - sag - 0.028 * mid
        d_c = np.full_like(px, 10.0)
        d_s = np.full_like(px, 10.0)
        px0, py0 = ax, ay
        for i in range(1, 20):
            s = i / 19.0
            om = 1.0 - s
            nx = om * om * ax + 2.0 * om * s * cx + s * s * bx
            ny = om * om * ay + 2.0 * om * s * cy + s * s * by
            d_c = np.minimum(d_c, seg_dist(px, py, px0, py0, nx, ny))
            d_s = np.minimum(d_s, seg_dist(px - 0.012, py + 0.018, px0, py0, nx, ny))
            px0, py0 = nx, ny
        # Soft drop shadow
        col = mix(col, c_ink, smoothstep(0.028, 0.008, d_s) * 0.16)
        # Ink outline + cable body + crisp highlight
        col = mix(col, c_ink, smoothstep(0.025, 0.020, d_c))
        col = mix(col, cc, smoothstep(0.018, 0.013, d_c))
        col = mix(col, vec3_arr((1.0, 1.0, 1.0)), smoothstep(0.007, 0.002, np.abs(d_c - 0.005)) * 0.35)
        # Plug barrels
        for ex, ey in ((ax, ay), (bx, by)):
            ed = np.hypot(px - ex, py - ey)
            col = mix(col, c_ink, smoothstep(0.040, 0.035, ed))
            col = mix(col, cc, smoothstep(0.031, 0.026, ed))
            col = mix(col, c_blush, smoothstep(0.012, 0.007, ed) * (0.65 + 0.35 * high))

    return np.clip(col, 0.0, 1.0)


def render_crosswalk_rain_stripes(pal):
    # crosswalk: #9D24E3 #DD2841 #38B8E8 #E3B57D #FFFFFF #222333
    c_violet, c_red, c_cyan, c_sand, c_white, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:6]]
    u, v, px, py, _ = make_grid()
    t = 1.8
    bass, mid, high = 0.60, 0.58, 0.66

    # Slight tilted top-down wet asphalt view
    rx, ry = rotate2d(px, py, -0.22)

    # Dark wet street base with subtle grain
    sheen = 0.5 + 0.5 * np.sin(rx * 5.0 + ry * 3.0)
    col = mix(c_ink, c_violet * 0.35, sheen * 0.25)

    # Bold zebra crosswalk stripes
    stripe_band = smoothstep(0.28, 0.25, np.abs(ry))
    stripe_wave = np.sin(rx * 18.0)
    stripe = smoothstep(-0.08, 0.08, stripe_wave) * stripe_band
    stripe_col = mix(c_white * 0.94, c_sand, smoothstep(-0.28, 0.28, ry) * 0.35)
    col = mix(col, stripe_col, stripe * 0.92)

    # Curb edge stripes top and bottom
    col = mix(col, c_red, smoothstep(0.032, 0.024, np.abs(ry - 0.31)) * 0.90)
    col = mix(col, c_cyan, smoothstep(0.032, 0.024, np.abs(ry + 0.31)) * 0.90)

    # Rain puddles reflecting bright colours with widening rings
    drops = [
        (-0.34, 0.08, 0.0, c_cyan),
        (0.05, -0.10, 0.33, c_violet),
        (0.36, 0.14, 0.66, c_red),
        (-0.12, -0.22, 0.52, c_sand),
        (0.22, -0.02, 0.18, c_cyan),
    ]
    for dx, dy, ph, dc in drops:
        d = np.hypot(px - dx, py - dy)
        # Soft puddle tint
        col = mix(col, dc, np.exp(-d * 5.5) * 0.28 * (0.7 + 0.5 * bass))
        # Two expanding ripple rings
        for k in (0.0, 0.5):
            r = ((t * 0.24 + ph + k) % 1.0) * 0.36
            ring = smoothstep(0.012, 0.002, np.abs(d - r)) * (1.0 - r / 0.36)
            col = mix(col, dc, ring * (0.65 + 0.35 * high))
            col = mix(col, c_white, ring * 0.28)

    # Slanted rain streaks
    rain_u = (px * 11.0 + py * 3.5 + t * 2.2) % 1.0
    rain_v = (py * 5.0 + t * 5.0) % 1.0
    streak = smoothstep(0.045, 0.008, np.abs(rain_u - 0.5)) * smoothstep(0.32, 0.06, np.abs(rain_v - 0.5))
    col = mix(col, c_white, streak * 0.26 * mid)

    return np.clip(col, 0.0, 1.0)


def render_cobalt_ferris_lights(pal):
    # cobalt-yolk: #4334DE #F8DC61 #F2393B #F6EAD2 #140F15
    c_cobalt, c_yolk, c_red, c_cream, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.1
    bass, mid, high = 0.62, 0.55, 0.64

    # Deep evening sky gradient
    col = mix(c_cobalt, c_ink, smoothstep(-0.35, 0.52, py) * 0.72)

    # Tiny cream stars
    star_gx = np.floor((px + 1.0) * 18.0)
    star_gy = np.floor((py + 1.0) * 18.0)
    star_fx = ((px + 1.0) * 18.0) % 1.0 - 0.5
    star_fy = ((py + 1.0) * 18.0) % 1.0 - 0.5
    sh = (np.sin(star_gx * 127.1 + star_gy * 311.7) * 43758.5453) % 1.0
    sd = np.hypot(star_fx, star_fy)
    twinkle = 0.5 + 0.5 * np.sin(t * 2.4 + sh * 24.0)
    stars = (sh > 0.90) * smoothstep(0.11, 0.03, sd) * twinkle * smoothstep(-0.12, 0.12, py)
    col = mix(col, c_cream, stars * (0.65 + 0.35 * high))

    # Wheel center & radius
    wx, wy = 0.0, 0.02
    rx, ry = px - wx, py - wy
    rad = np.hypot(rx, ry)
    wheel_r = 0.335

    # Warm glow behind wheel
    col = mix(col, c_yolk, np.exp(-rad * 3.6) * 0.18 * bass)

    # Support A-frame legs
    leg1 = smoothstep(0.016, 0.010, seg_dist(px, py, wx, wy, wx - 0.24, -0.49))
    leg2 = smoothstep(0.016, 0.010, seg_dist(px, py, wx, wy, wx + 0.24, -0.49))
    col = mix(col, c_ink, np.clip(leg1 + leg2, 0.0, 1.0))

    # Turning wheel spokes
    ang = np.arctan2(ry, rx) - t * 0.22
    spoke_n = 12.0
    spoke_a = np.abs(np.sin(ang * spoke_n * 0.5))
    spokes = smoothstep(0.038, 0.012, spoke_a * np.maximum(rad, 0.02)) * smoothstep(wheel_r + 0.005, wheel_r - 0.005, rad)
    col = mix(col, c_yolk, spokes * 0.85)

    # Outer and inner rims
    rim_out = smoothstep(0.016, 0.008, np.abs(rad - wheel_r))
    rim_in = smoothstep(0.011, 0.005, np.abs(rad - wheel_r * 0.72))
    col = mix(col, c_ink, smoothstep(0.024, 0.014, np.abs(rad - wheel_r)) * 0.7)
    col = mix(col, c_yolk, rim_out)
    col = mix(col, c_cream, rim_in * 0.85)

    # Cabins + glowing rim bulbs
    for i in range(12):
        theta = i * (2.0 * np.pi / 12.0) + t * 0.22
        cx = wx + np.cos(theta) * wheel_r
        cy = wy + np.sin(theta) * wheel_r
        # Bulb on rim
        bd = np.hypot(px - cx, py - cy)
        bulb_pulse = 0.75 + 0.25 * np.sin(t * 3.0 + i * 1.1)
        col = mix(col, c_cream, smoothstep(0.022, 0.010, bd) * bulb_pulse)
        # Hanging gondola cabin
        rock = 0.012 * np.sin(t * 1.7 + i) * (0.6 + 0.6 * mid)
        gx, gy = cx + rock, cy - 0.036
        g_box = np.maximum(np.abs(px - gx) - 0.026, np.abs(py - gy) - 0.020)
        cabin_col = c_red if (i % 2 == 0) else c_cream
        col = mix(col, c_ink, smoothstep(0.008, 0.002, g_box))
        col = mix(col, cabin_col, smoothstep(0.002, -0.003, g_box))
        # Cabin window
        win = np.maximum(np.abs(px - gx) - 0.015, np.abs(py - (gy + 0.004)) - 0.007)
        col = mix(col, c_yolk, smoothstep(0.002, -0.002, win))

    # Center hub
    col = mix(col, c_red, smoothstep(0.056, 0.048, rad))
    col = mix(col, c_yolk, smoothstep(0.030, 0.024, rad))

    # Foreground skyline hill
    col = mix(col, c_ink, smoothstep(-0.37, -0.39, py))
    return np.clip(col, 0.0, 1.0)


def render_olive_brick_courtyard(pal):
    # khatam-olive-brick: #563E2C #71673D #D74236 #835CC6 #F3EAD0
    c_brown, c_olive, c_brick, c_violet, c_ivory = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.3
    bass, mid, high = 0.58, 0.56, 0.62

    # Diamond courtyard tile grid
    scale = 7.2
    gx = px * scale
    gy = py * scale
    ax = (gx + gy)
    ay = (gx - gy)
    ix = np.floor(ax)
    iy = np.floor(ay)
    fx = (ax % 1.0) - 0.5
    fy = (ay % 1.0) - 0.5

    checker = (ix + iy) % 2.0
    tile_col = mix(c_olive, c_brick, checker)
    # Warm sunlit border variation
    edge = np.maximum(np.abs(fx), np.abs(fy))
    col = mix(tile_col, c_ivory, smoothstep(0.42, 0.48, edge) * 0.68)
    col = mix(col, c_brown, smoothstep(0.46, 0.50, edge) * 0.85)

    # Sunken octagonal-feeling circular courtyard fountain basin
    rad = np.hypot(px, py)
    # Outer ivory stone step
    col = mix(col, c_ivory, smoothstep(0.355, 0.340, rad))
    col = mix(col, c_brown, smoothstep(0.012, 0.004, np.abs(rad - 0.345)))
    # Terracotta coping ring
    col = mix(col, c_brick, smoothstep(0.312, 0.298, rad))
    col = mix(col, c_brown, smoothstep(0.010, 0.003, np.abs(rad - 0.275)))

    # Calm violet-indigo water pool inside basin
    water = smoothstep(0.272, 0.258, rad)
    w_col = mix(c_brown * 0.85, c_violet, smoothstep(0.26, 0.04, rad) * 0.88)
    # Animated concentric water ripples
    rip1 = np.sin(rad * 48.0 - t * 2.6 + bass * 1.4)
    rip2 = np.cos(rad * 28.0 - t * 1.8)
    rings = smoothstep(0.55, 0.92, rip1) * 0.55 + smoothstep(0.65, 0.95, rip2) * 0.35
    w_col = mix(w_col, c_ivory, rings * (0.45 + 0.35 * high))
    col = mix(col, w_col, water)

    # Central carved stone spout + eight petals around hub
    ang = np.arctan2(py, px) + t * 0.14
    petal_r = 0.068 + 0.022 * np.cos(ang * 8.0) + 0.008 * mid
    col = mix(col, c_ivory, smoothstep(petal_r + 0.006, petal_r - 0.004, rad))
    col = mix(col, c_brick, smoothstep(0.036, 0.028, rad))
    col = mix(col, c_ivory, smoothstep(0.016, 0.010, rad))

    return np.clip(col, 0.0, 1.0)


def render_riso_drum_dial(pal):
    # riso-pop: #F6EAD2 #F2393B #2733D1 #1ECCB9 #F1DE21 #1D1216
    c_paper, c_red, c_blue, c_teal, c_yellow, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:6]]
    u, v, px, py, _ = make_grid()
    t = 1.5
    bass, mid, high = 0.62, 0.55, 0.60

    # Warm cream riso paper with very soft ink speckle
    grain = 0.015 * np.sin(px * 95.0) * np.cos(py * 95.0)
    col = np.clip(c_paper + grain[..., None], 0.0, 1.0)

    # Subtle outer halftone dot corner bands
    gx = ((px * 22.0) % 1.0) - 0.5
    gy = ((py * 22.0) % 1.0) - 0.5
    hd = np.hypot(gx, gy)
    rad = np.hypot(px, py)
    corner_mask = smoothstep(0.38, 0.66, rad)
    col = mix(col, c_teal, smoothstep(0.24, 0.18, hd) * corner_mask * 0.40)

    # Slightly offset riso shadow circle
    col = mix(col, c_yellow, smoothstep(0.365, 0.355, np.hypot(px - 0.016, py + 0.014)) * 0.90)
    # Main dial plate
    col = mix(col, c_ink, smoothstep(0.362, 0.354, rad))
    col = mix(col, c_paper, smoothstep(0.348, 0.340, rad))

    # Concentric drum step rings
    ring_specs = [
        (0.295, 16, c_red, 0.028, 0.0),
        (0.220, 12, c_blue, 0.026, 0.45),
        (0.145, 8, c_teal, 0.024, 0.90),
    ]
    for rr, count, rc, dot_r, ph in ring_specs:
        col = mix(col, c_ink, smoothstep(0.005, 0.002, np.abs(rad - rr)) * 0.35)
        for i in range(count):
            a = i * (2.0 * np.pi / count) + t * (0.28 if count == 12 else -0.18) + ph
            dx = np.cos(a) * rr
            dy = np.sin(a) * rr
            dd = np.hypot(px - dx, py - dy)
            active = (i % 3 == 0)
            sz = dot_r * (1.22 + 0.18 * bass if active else 0.72)
            col = mix(col, rc if active else c_ink, smoothstep(sz + 0.004, sz - 0.003, dd))
            if active:
                col = mix(col, c_paper, smoothstep(sz * 0.38, sz * 0.28, dd) * (0.65 + 0.3 * high))

    # Sweeping dial hand
    ha = -t * 1.15 + 0.22 * mid
    hx = np.cos(ha) * 0.315
    hy = np.sin(ha) * 0.315
    hand = seg_dist(px, py, 0.0, 0.0, hx, hy)
    col = mix(col, c_ink, smoothstep(0.016, 0.010, hand))
    col = mix(col, c_yellow, smoothstep(0.009, 0.004, hand))

    # Center cap
    col = mix(col, c_ink, smoothstep(0.068, 0.060, rad))
    col = mix(col, c_red, smoothstep(0.054, 0.046, rad))
    col = mix(col, c_paper, smoothstep(0.020, 0.014, rad))

    return np.clip(col, 0.0, 1.0)


ITEMS = [
    {
        "slug": "daylight-kite-tail",
        "name": "Daylight Kite Tail",
        "description": "A bright paper kite swaying across a clear sky with colour ribbon bows trailing in the wind.",
        "tags": ["kite", "sky", "playful", "daylight"],
        "palette": "connection-daylight",
        "reference_loop": "taste-fish-climb-a-wheel-and-become-bird",
        "renderer": render_daylight_kite_tail,
        "field_code": """param float kite_sway = 0.045 [0.01, 0.12];
param float ribbon_wave = 0.048 [0.01, 0.12];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 col = mix(vec3(1.000, 0.788, 0.812), vec3(0.369, 0.690, 1.000), smoothstep(-0.46, 0.28, p.y));
float kx = 0.14 + kite_sway * sin(t * 1.1);
float ky = 0.12 + 0.03 * cos(t * 1.6);
vec2 q = p - vec2(kx, ky);
float kite = abs(q.x / 0.165) + abs(q.y / 0.225);
col = mix(col, vec3(0.941, 0.090, 0.478), smoothstep(1.02, 0.98, kite));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cSky = {c0};
        vec3 cBlush = {c1};
        vec3 cOrange = {c2};
        vec3 cPink = {c3};
        vec3 cCobalt = {c4};
        vec3 cGold = {c5};
        vec3 cGreen = {c6};
        vec3 cInk = {c7};
        col = mix(cBlush, cSky, smoothstep(-0.46, 0.28, p.y));
        float sd = length(p - vec2(-0.52, 0.29));
        col = mix(col, cGold, smoothstep(0.115 + 0.015 * audio_bass, 0.095, sd));
        col = mix(col, cGold, exp(-sd * 5.2) * 0.22);
        vec3 white = vec3(0.99, 0.98, 0.96);
        float cDrift = 0.04 * sin(t * 0.35);
        col = mix(col, white, smoothstep(1.04, 0.86, length((p - vec2(-0.36 + cDrift, -0.18)) / vec2(0.16, 0.065))) * 0.92);
        col = mix(col, white, smoothstep(1.04, 0.86, length((p - vec2(-0.22 + cDrift, -0.14)) / vec2(0.11, 0.055))) * 0.92);
        col = mix(col, white, smoothstep(1.04, 0.86, length((p - vec2(0.42 - cDrift, 0.18)) / vec2(0.14, 0.055))) * 0.92);
        col = mix(col, white, smoothstep(1.04, 0.86, length((p - vec2(0.54 - cDrift, 0.15)) / vec2(0.10, 0.045))) * 0.92);
        float kx = 0.14 + 0.045 * sin(t * 1.1);
        float ky = 0.12 + 0.030 * cos(t * 1.6);
        float ang = 0.24 + 0.10 * sin(t * 1.3);
        float ca = cos(-ang), sa = sin(-ang);
        vec2 tp0 = vec2(kx - 0.02, ky - 0.20);
        float dTail = 10.0;
        for (int i = 1; i <= 14; i++) {{
          float s = float(i) / 14.0;
          vec2 tp1 = vec2(tp0.x - s * 0.72 + 0.048 * sin(s * 7.5 - t * 2.8) * (0.75 + 0.45 * audio_mid),
                          tp0.y - s * 0.34 + 0.036 * cos(s * 6.2 - t * 2.2));
          float sp = float(i - 1) / 14.0;
          vec2 prev = vec2(tp0.x - sp * 0.72 + 0.048 * sin(sp * 7.5 - t * 2.8) * (0.75 + 0.45 * audio_mid),
                           tp0.y - sp * 0.34 + 0.036 * cos(sp * 6.2 - t * 2.2));
          vec2 pa = p - prev, ba = tp1 - prev;
          float h = clamp(dot(pa, ba) / (dot(ba, ba) + 0.0001), 0.0, 1.0);
          dTail = min(dTail, length(pa - ba * h));
          if (i == 3 || i == 6 || i == 9 || i == 12) {{
            vec3 bc = (i == 3) ? cPink : ((i == 6) ? cGold : ((i == 9) ? cGreen : cCobalt));
            float bd = length(p - tp1);
            col = mix(col, bc, smoothstep(0.032, 0.022, bd));
            col = mix(col, cInk, smoothstep(0.006, 0.002, abs(bd - 0.030)) * 0.75);
          }}
        }}
        col = mix(col, cInk, smoothstep(0.008, 0.0025, dTail) * 0.88);
        vec2 dp = p - vec2(kx, ky);
        vec2 q = vec2(dp.x * ca - dp.y * sa, dp.x * sa + dp.y * ca);
        float kd = abs(q.x / 0.165) + abs(q.y / 0.225);
        float inside = smoothstep(1.02, 0.98, kd);
        vec3 pc = (q.x >= 0.0) ? cOrange : cPink;
        if (q.y >= 0.0) pc = (q.x >= 0.0) ? cGold : cCobalt;
        pc = mix(pc, cGreen, smoothstep(0.56, 0.52, kd) * 0.25 * audio_high);
        col = mix(col, pc, inside);
        float outline = smoothstep(0.045, 0.015, abs(kd - 1.0));
        float spar = (smoothstep(0.006, 0.002, abs(q.x)) + smoothstep(0.006, 0.002, abs(q.y - 0.02))) * inside;
        col = mix(col, cInk, clamp(outline + spar, 0.0, 1.0));
        float hill = -0.37 + 0.055 * sin(p.x * 3.1 + 0.7);
        col = mix(col, cGreen, smoothstep(hill + 0.008, hill - 0.006, p.y));
        col = mix(col, cInk, smoothstep(0.006, 0.002, abs(p.y - hill)) * 0.55);""",
    },
    {
        "slug": "cable-patch-loops",
        "name": "Cable Patch Loops",
        "description": "Bright braided patch cords looping between studio jacks and swaying softly to the beat.",
        "tags": ["cables", "synth", "studio", "loop"],
        "palette": "connection-cable",
        "reference_loop": "taste-five-serpents-braid-a-turning-mand",
        "renderer": render_cable_patch_loops,
        "field_code": """param float cable_sag = 0.26 [0.10, 0.42];
param float cable_sway = 0.032 [0.00, 0.08];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 col = vec3(0.863, 0.875, 0.894);
vec2 a = vec2(-0.52, 0.22);
vec2 b = vec2(0.00, -0.02);
vec2 c = vec2(0.5 * (a.x + b.x) + cable_sway * sin(t * 1.5), -cable_sag);
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cPlate = {c0};
        vec3 cInk = {c1};
        vec3 cOrange = {c2};
        vec3 cCobalt = {c3};
        vec3 cBlush = {c4};
        vec3 cLime = {c5};
        vec3 cPink = {c6};
        vec3 cViolet = {c7};
        col = clamp(cPlate + 0.012 * sin(p.y * 240.0) + 0.008 * sin(p.x * 18.0), 0.0, 1.0);
        col = mix(col, cInk, smoothstep(0.004, 0.001, abs(p.x + 0.36)) * 0.14);
        col = mix(col, cInk, smoothstep(0.004, 0.001, abs(p.x - 0.36)) * 0.14);
        col = mix(col, cInk, smoothstep(0.005, 0.0015, abs(p.y - 0.39)) * 0.18);
        for (int iy = 0; iy < 3; iy++) {{
          float jy = 0.22 - float(iy) * 0.24;
          for (int ix = 0; ix < 5; ix++) {{
            float jx = -0.52 + float(ix) * 0.26;
            float jd = length(p - vec2(jx, jy));
            col = mix(col, cInk, smoothstep(0.060, 0.054, jd) * 0.14);
            col = mix(col, vec3(0.95, 0.96, 0.98), smoothstep(0.050, 0.044, jd));
            col = mix(col, cInk, smoothstep(0.027, 0.022, jd));
          }}
        }}
        for (int k = 0; k < 5; k++) {{
          vec2 a = (k == 0) ? vec2(-0.52, 0.22) : ((k == 1) ? vec2(-0.26, 0.22) : ((k == 2) ? vec2(-0.52, -0.02) : ((k == 3) ? vec2(0.00, 0.22) : vec2(0.26, 0.22))));
          vec2 b = (k == 0) ? vec2(0.00, -0.02) : ((k == 1) ? vec2(0.52, 0.22) : ((k == 2) ? vec2(0.26, -0.26) : ((k == 3) ? vec2(-0.26, -0.26) : vec2(0.52, -0.26))));
          vec3 cc = (k == 0) ? cOrange : ((k == 1) ? cCobalt : ((k == 2) ? cLime : ((k == 3) ? cPink : cViolet)));
          float sag = (k == 0) ? 0.24 : ((k == 1) ? 0.31 : ((k == 2) ? 0.26 : ((k == 3) ? 0.28 : 0.22)));
          float ph = float(k) * 1.1;
          vec2 ctrl = vec2(0.5 * (a.x + b.x) + 0.032 * sin(t * 1.5 + ph) * (0.7 + 0.6 * audio_bass), 0.5 * (a.y + b.y) - sag - 0.028 * audio_mid);
          float dC = 10.0;
          float dS = 10.0;
          vec2 prev = a;
          for (int i = 1; i <= 14; i++) {{
            float s = float(i) / 14.0;
            float om = 1.0 - s;
            vec2 nxt = om * om * a + 2.0 * om * s * ctrl + s * s * b;
            vec2 pa = p - prev, ba = nxt - prev;
            float h = clamp(dot(pa, ba) / (dot(ba, ba) + 0.0001), 0.0, 1.0);
            dC = min(dC, length(pa - ba * h));
            vec2 pas = p - vec2(0.012, -0.018) - prev;
            float hs = clamp(dot(pas, ba) / (dot(ba, ba) + 0.0001), 0.0, 1.0);
            dS = min(dS, length(pas - ba * hs));
            prev = nxt;
          }}
          col = mix(col, cInk, smoothstep(0.028, 0.008, dS) * 0.16);
          col = mix(col, cInk, smoothstep(0.025, 0.020, dC));
          col = mix(col, cc, smoothstep(0.018, 0.013, dC));
          col = mix(col, vec3(1.0), smoothstep(0.007, 0.002, abs(dC - 0.005)) * 0.35);
          float ea = length(p - a);
          float eb = length(p - b);
          col = mix(col, cInk, smoothstep(0.040, 0.035, min(ea, eb)));
          col = mix(col, cc, smoothstep(0.031, 0.026, min(ea, eb)));
          col = mix(col, cBlush, smoothstep(0.012, 0.007, min(ea, eb)) * (0.65 + 0.35 * audio_high));
        }}""",
    },
    {
        "slug": "crosswalk-rain-stripes",
        "name": "Crosswalk Rain Stripes",
        "description": "Wet painted street stripes seen from above with glowing rain ripples spreading across puddles.",
        "tags": ["rain", "street", "stripes", "ripple"],
        "palette": "crosswalk",
        "reference_loop": "teri-aankhon-mein-chrome-ring",
        "renderer": render_crosswalk_rain_stripes,
        "field_code": """param float ripple_speed = 0.24 [0.08, 0.60];
param float stripe_density = 18.0 [8.0, 28.0];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float c = cos(-0.22), s = sin(-0.22);
vec2 r = vec2(p.x * c - p.y * s, p.x * s + p.y * c);
vec3 col = vec3(0.133, 0.137, 0.200);
float stripe = smoothstep(-0.08, 0.08, sin(r.x * stripe_density)) * smoothstep(0.28, 0.25, abs(r.y));
col = mix(col, vec3(0.95), stripe * 0.92);
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cViolet = {c0};
        vec3 cRed = {c1};
        vec3 cCyan = {c2};
        vec3 cSand = {c3};
        vec3 cWhite = {c4};
        vec3 cInk = {c5};
        float ca = cos(-0.22), sa = sin(-0.22);
        vec2 r = vec2(p.x * ca - p.y * sa, p.x * sa + p.y * ca);
        float sheen = 0.5 + 0.5 * sin(r.x * 5.0 + r.y * 3.0);
        col = mix(cInk, cViolet * 0.35, sheen * 0.25);
        float sBand = smoothstep(0.28, 0.25, abs(r.y));
        float stripe = smoothstep(-0.08, 0.08, sin(r.x * 18.0)) * sBand;
        col = mix(col, mix(cWhite * 0.94, cSand, smoothstep(-0.28, 0.28, r.y) * 0.35), stripe * 0.92);
        col = mix(col, cRed, smoothstep(0.032, 0.024, abs(r.y - 0.31)) * 0.90);
        col = mix(col, cCyan, smoothstep(0.032, 0.024, abs(r.y + 0.31)) * 0.90);
        for (int i = 0; i < 5; i++) {{
          vec2 dp = (i == 0) ? vec2(-0.34, 0.08) : ((i == 1) ? vec2(0.05, -0.10) : ((i == 2) ? vec2(0.36, 0.14) : ((i == 3) ? vec2(-0.12, -0.22) : vec2(0.22, -0.02))));
          vec3 dc = (i == 0) ? cCyan : ((i == 1) ? cViolet : ((i == 2) ? cRed : ((i == 3) ? cSand : cCyan)));
          float ph = float(i) * 0.23;
          float d = length(p - dp);
          col = mix(col, dc, exp(-d * 5.5) * 0.28 * (0.7 + 0.5 * audio_bass));
          for (int k = 0; k < 2; k++) {{
            float rr = mod(t * 0.24 + ph + float(k) * 0.5, 1.0) * 0.36;
            float ring = smoothstep(0.012, 0.002, abs(d - rr)) * (1.0 - rr / 0.36);
            col = mix(col, dc, ring * (0.65 + 0.35 * audio_high));
            col = mix(col, cWhite, ring * 0.28);
          }}
        }}
        float ru = mod(p.x * 11.0 + p.y * 3.5 + t * 2.2, 1.0);
        float rv = mod(p.y * 5.0 + t * 5.0, 1.0);
        float streak = smoothstep(0.045, 0.008, abs(ru - 0.5)) * smoothstep(0.32, 0.06, abs(rv - 0.5));
        col = mix(col, cWhite, streak * 0.26 * audio_mid);""",
    },
    {
        "slug": "cobalt-ferris-lights",
        "name": "Cobalt Ferris Lights",
        "description": "A slow evening fairground wheel glowing in warm butter yellow against a deep cobalt sky.",
        "tags": ["wheel", "lights", "evening", "warm"],
        "palette": "cobalt-yolk",
        "reference_loop": "taste-celestial-astrolabe-rings-orbit-a-",
        "renderer": render_cobalt_ferris_lights,
        "field_code": """param float wheel_speed = 0.22 [0.04, 0.70];
param float wheel_radius = 0.335 [0.18, 0.42];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float rad = length(p - vec2(0.0, 0.02));
vec3 col = mix(vec3(0.263, 0.204, 0.871), vec3(0.078, 0.059, 0.082), smoothstep(-0.35, 0.52, p.y) * 0.72);
col = mix(col, vec3(0.973, 0.863, 0.380), smoothstep(0.016, 0.008, abs(rad - wheel_radius)));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cCobalt = {c0};
        vec3 cYolk = {c1};
        vec3 cRed = {c2};
        vec3 cCream = {c3};
        vec3 cInk = {c4};
        col = mix(cCobalt, cInk, smoothstep(-0.35, 0.52, p.y) * 0.72);
        vec2 sg = floor((p + 1.0) * 18.0);
        vec2 sf = mod((p + 1.0) * 18.0, 1.0) - 0.5;
        float sh = fract(sin(dot(sg, vec2(127.1, 311.7))) * 43758.5453);
        float tw = 0.5 + 0.5 * sin(t * 2.4 + sh * 24.0);
        if (sh > 0.90) col = mix(col, cCream, smoothstep(0.11, 0.03, length(sf)) * tw * smoothstep(-0.12, 0.12, p.y) * (0.65 + 0.35 * audio_high));
        vec2 wp = p - vec2(0.0, 0.02);
        float rad = length(wp);
        float wr = 0.335;
        col = mix(col, cYolk, exp(-rad * 3.6) * 0.18 * audio_bass);
        vec2 pa1 = wp, ba1 = vec2(-0.24, -0.51);
        vec2 pa2 = wp, ba2 = vec2(0.24, -0.51);
        float leg1 = length(pa1 - ba1 * clamp(dot(pa1, ba1) / dot(ba1, ba1), 0.0, 1.0));
        float leg2 = length(pa2 - ba2 * clamp(dot(pa2, ba2) / dot(ba2, ba2), 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.016, 0.010, min(leg1, leg2)));
        float ang = atan(wp.y, wp.x) - t * 0.22;
        float spokes = smoothstep(0.038, 0.012, abs(sin(ang * 6.0)) * max(rad, 0.02)) * smoothstep(wr + 0.005, wr - 0.005, rad);
        col = mix(col, cYolk, spokes * 0.85);
        col = mix(col, cInk, smoothstep(0.024, 0.014, abs(rad - wr)) * 0.7);
        col = mix(col, cYolk, smoothstep(0.016, 0.008, abs(rad - wr)));
        col = mix(col, cCream, smoothstep(0.011, 0.005, abs(rad - wr * 0.72)) * 0.85);
        for (int i = 0; i < 12; i++) {{
          float th = float(i) * 0.5235987 + t * 0.22;
          vec2 cp = vec2(cos(th), sin(th)) * wr;
          float bd = length(wp - cp);
          col = mix(col, cCream, smoothstep(0.022, 0.010, bd) * (0.75 + 0.25 * sin(t * 3.0 + float(i) * 1.1)));
          vec2 gp = cp + vec2(0.012 * sin(t * 1.7 + float(i)) * (0.6 + 0.6 * audio_mid), -0.036);
          float gb = max(abs(wp.x - gp.x) - 0.026, abs(wp.y - gp.y) - 0.020);
          vec3 cab = (mod(float(i), 2.0) < 0.5) ? cRed : cCream;
          col = mix(col, cInk, smoothstep(0.008, 0.002, gb));
          col = mix(col, cab, smoothstep(0.002, -0.003, gb));
          float win = max(abs(wp.x - gp.x) - 0.015, abs(wp.y - (gp.y + 0.004)) - 0.007);
          col = mix(col, cYolk, smoothstep(0.002, -0.002, win));
        }}
        col = mix(col, cRed, smoothstep(0.056, 0.048, rad));
        col = mix(col, cYolk, smoothstep(0.030, 0.024, rad));
        col = mix(col, cInk, smoothstep(-0.37, -0.39, p.y));""",
    },
    {
        "slug": "olive-brick-courtyard",
        "name": "Olive Brick Courtyard",
        "description": "Sunlit terracotta and olive tiles surrounding a calm courtyard fountain with gentle ripples.",
        "tags": ["tiles", "fountain", "warm", "calm"],
        "palette": "khatam-olive-brick",
        "reference_loop": "teri-aankhon-mein-lotus-dial",
        "renderer": render_olive_brick_courtyard,
        "field_code": """param float tile_scale = 7.2 [3.0, 14.0];
param float ripple_rate = 2.6 [0.5, 6.0];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec2 a = vec2(p.x + p.y, p.x - p.y) * tile_scale;
float checker = mod(floor(a.x) + floor(a.y), 2.0);
vec3 col = mix(vec3(0.443, 0.404, 0.239), vec3(0.843, 0.259, 0.212), checker);
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cBrown = {c0};
        vec3 cOlive = {c1};
        vec3 cBrick = {c2};
        vec3 cViolet = {c3};
        vec3 cIvory = {c4};
        vec2 a = vec2(p.x + p.y, p.x - p.y) * 7.2;
        vec2 id = floor(a);
        vec2 f = mod(a, 1.0) - 0.5;
        float checker = mod(id.x + id.y, 2.0);
        col = mix(cOlive, cBrick, checker);
        float edge = max(abs(f.x), abs(f.y));
        col = mix(col, cIvory, smoothstep(0.42, 0.48, edge) * 0.68);
        col = mix(col, cBrown, smoothstep(0.46, 0.50, edge) * 0.85);
        float rad = length(p);
        col = mix(col, cIvory, smoothstep(0.355, 0.340, rad));
        col = mix(col, cBrown, smoothstep(0.012, 0.004, abs(rad - 0.345)));
        col = mix(col, cBrick, smoothstep(0.312, 0.298, rad));
        col = mix(col, cBrown, smoothstep(0.010, 0.003, abs(rad - 0.275)));
        float water = smoothstep(0.272, 0.258, rad);
        vec3 wc = mix(cBrown * 0.85, cViolet, smoothstep(0.26, 0.04, rad) * 0.88);
        float rip1 = sin(rad * 48.0 - t * 2.6 + audio_bass * 1.4);
        float rip2 = cos(rad * 28.0 - t * 1.8);
        wc = mix(wc, cIvory, (smoothstep(0.55, 0.92, rip1) * 0.55 + smoothstep(0.65, 0.95, rip2) * 0.35) * (0.45 + 0.35 * audio_high));
        col = mix(col, wc, water);
        float ang = atan(p.y, p.x) + t * 0.14;
        float pr = 0.068 + 0.022 * cos(ang * 8.0) + 0.008 * audio_mid;
        col = mix(col, cIvory, smoothstep(pr + 0.006, pr - 0.004, rad));
        col = mix(col, cBrick, smoothstep(0.036, 0.028, rad));
        col = mix(col, cIvory, smoothstep(0.016, 0.010, rad));""",
    },
    {
        "slug": "riso-drum-dial",
        "name": "Riso Drum Dial",
        "description": "A playful print-style drum dial with turning dot rings and a bouncing yellow clock hand.",
        "tags": ["drum", "print", "dots", "beat"],
        "palette": "riso-pop",
        "reference_loop": "taste-thermal-metronome-beats-out-concen",
        "renderer": render_riso_drum_dial,
        "field_code": """param float hand_speed = 1.15 [0.20, 3.00];
param float dot_scale = 22.0 [10.0, 36.0];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float rad = length(p);
vec3 col = vec3(0.965, 0.918, 0.824);
col = mix(col, vec3(0.114, 0.071, 0.086), smoothstep(0.362, 0.354, rad));
col = mix(col, vec3(0.965, 0.918, 0.824), smoothstep(0.348, 0.340, rad));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cPaper = {c0};
        vec3 cRed = {c1};
        vec3 cBlue = {c2};
        vec3 cTeal = {c3};
        vec3 cYellow = {c4};
        vec3 cInk = {c5};
        col = clamp(cPaper + 0.015 * sin(p.x * 95.0) * cos(p.y * 95.0), 0.0, 1.0);
        vec2 hf = mod(p * 22.0, 1.0) - 0.5;
        float rad = length(p);
        col = mix(col, cTeal, smoothstep(0.24, 0.18, length(hf)) * smoothstep(0.38, 0.66, rad) * 0.40);
        col = mix(col, cYellow, smoothstep(0.365, 0.355, length(p - vec2(0.016, -0.014))) * 0.90);
        col = mix(col, cInk, smoothstep(0.362, 0.354, rad));
        col = mix(col, cPaper, smoothstep(0.348, 0.340, rad));
        col = mix(col, cInk, smoothstep(0.005, 0.002, abs(rad - 0.295)) * 0.35);
        col = mix(col, cInk, smoothstep(0.005, 0.002, abs(rad - 0.220)) * 0.35);
        col = mix(col, cInk, smoothstep(0.005, 0.002, abs(rad - 0.145)) * 0.35);
        for (int i = 0; i < 16; i++) {{
          float a = float(i) * 0.392699 - t * 0.18;
          float d = length(p - vec2(cos(a), sin(a)) * 0.295);
          bool act = (mod(float(i), 3.0) < 0.5);
          float sz = 0.028 * (act ? (1.22 + 0.18 * audio_bass) : 0.72);
          col = mix(col, act ? cRed : cInk, smoothstep(sz + 0.004, sz - 0.003, d));
          if (act) col = mix(col, cPaper, smoothstep(sz * 0.38, sz * 0.28, d) * (0.65 + 0.3 * audio_high));
        }}
        for (int i = 0; i < 12; i++) {{
          float a = float(i) * 0.5235987 + t * 0.28 + 0.45;
          float d = length(p - vec2(cos(a), sin(a)) * 0.220);
          bool act = (mod(float(i), 3.0) < 0.5);
          float sz = 0.026 * (act ? (1.22 + 0.18 * audio_bass) : 0.72);
          col = mix(col, act ? cBlue : cInk, smoothstep(sz + 0.004, sz - 0.003, d));
          if (act) col = mix(col, cPaper, smoothstep(sz * 0.38, sz * 0.28, d) * (0.65 + 0.3 * audio_high));
        }}
        for (int i = 0; i < 8; i++) {{
          float a = float(i) * 0.7853981 - t * 0.18 + 0.90;
          float d = length(p - vec2(cos(a), sin(a)) * 0.145);
          bool act = (mod(float(i), 3.0) < 0.5);
          float sz = 0.024 * (act ? (1.22 + 0.18 * audio_bass) : 0.72);
          col = mix(col, act ? cTeal : cInk, smoothstep(sz + 0.004, sz - 0.003, d));
          if (act) col = mix(col, cPaper, smoothstep(sz * 0.38, sz * 0.28, d) * (0.65 + 0.3 * audio_high));
        }}
        float ha = -t * 1.15 + 0.22 * audio_mid;
        vec2 hp = vec2(cos(ha), sin(ha)) * 0.315;
        float h = clamp(dot(p, hp) / dot(hp, hp), 0.0, 1.0);
        float hand = length(p - hp * h);
        col = mix(col, cInk, smoothstep(0.016, 0.010, hand));
        col = mix(col, cYellow, smoothstep(0.009, 0.004, hand));
        col = mix(col, cInk, smoothstep(0.068, 0.060, rad));
        col = mix(col, cRed, smoothstep(0.054, 0.046, rad));
        col = mix(col, cPaper, smoothstep(0.020, 0.014, rad));""",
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
