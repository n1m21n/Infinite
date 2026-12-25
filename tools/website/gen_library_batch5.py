#!/usr/bin/env python3
"""Generate batch 5 of original Infinite library patches & audio-reactive WebGL embeds.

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


def render_frost_pane_chimes(pal):
    # pinjare-ice: #DEDFE6 #869CC5 #C83E57 #3A40BB #191619
    c_frost, c_blue, c_berry, c_cobalt, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.2
    bass, mid, high = 0.58, 0.56, 0.62

    # Cool glass sky gradient
    col = mix(c_blue, c_frost, smoothstep(-0.45, 0.48, py))

    # Diagonal winter light shafts
    shaft1 = smoothstep(0.24, 0.04, np.abs((px + 0.18) * 0.8 + py * 0.6))
    shaft2 = smoothstep(0.18, 0.03, np.abs((px - 0.28) * 0.8 + py * 0.6))
    col = mix(col, c_frost, np.clip(shaft1 * 0.34 + shaft2 * 0.24, 0.0, 1.0))

    # Window arch frame band at bottom
    sill = smoothstep(-0.29, -0.31, py)
    col = mix(col, c_cobalt * 0.78, sill)
    col = mix(col, c_berry, smoothstep(0.012, 0.004, np.abs(py + 0.295)))

    # Hanging chime bars swaying gently
    chimes = [
        (-0.40, 0.04, 0.30, 0.0, c_cobalt),
        (-0.20, -0.05, 0.38, 1.1, c_berry),
        (0.00, 0.00, 0.44, 2.2, c_ink),
        (0.20, -0.08, 0.34, 3.3, c_cobalt),
        (0.40, 0.02, 0.28, 4.4, c_berry),
    ]
    for cx, y_bot, length, ph, cc in chimes:
        sway = 0.028 * np.sin(t * 1.45 + ph) * (0.7 + 0.6 * mid)
        bx = cx + sway
        # Thin hanging cord
        cord = smoothstep(0.005, 0.0015, seg_dist(px, py, cx, 0.50, bx, y_bot + length))
        col = mix(col, c_ink, cord * 0.85)
        # Chime tube
        tube = smoothstep(0.024, 0.018, seg_dist(px, py, bx, y_bot + length, bx + sway * 0.45, y_bot))
        glow = smoothstep(0.055, 0.018, seg_dist(px, py, bx, y_bot + length, bx + sway * 0.45, y_bot))
        col = mix(col, c_frost, glow * 0.22 * bass)
        col = mix(col, cc, tube)
        # Bright end bead
        bead = smoothstep(0.028, 0.020, np.hypot(px - (bx + sway * 0.45), py - y_bot))
        col = mix(col, c_frost, bead)
        col = mix(col, c_ink, smoothstep(0.030, 0.024, np.abs(np.hypot(px - (bx + sway * 0.45), py - y_bot) - 0.026)) * 0.55)

    # Top bar holding the chimes
    col = mix(col, c_ink, smoothstep(0.43, 0.45, py))

    # Soft falling snow specks
    for i in range(18):
        sx = -0.72 + ((i * 0.193 + 0.07) % 1.44) + 0.025 * np.sin(t * 0.9 + i * 1.7)
        sy = 0.50 - ((i * 0.137 + t * 0.08) % 0.96)
        sr = 0.008 + 0.004 * (i % 3)
        sp = smoothstep(sr, sr * 0.2, np.hypot(px - sx, py - sy)) * (0.55 + 0.45 * high)
        col = mix(col, c_frost, sp * 0.85)

    # Subtle outer window mullion cross
    col = mix(col, c_ink, smoothstep(0.010, 0.004, np.abs(np.abs(px) - 0.68)) * 0.45)
    return np.clip(col, 0.0, 1.0)


def render_faded_stair_arches(pal):
    # faded-surreal: #DEE2D9 #AF5F52 #C4AE84 #473EC3 #1D1A23
    c_paper, c_clay, c_sand, c_indigo, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.3
    bass, mid = 0.60, 0.55

    # Soft parchment wall
    col = mix(c_sand * 0.95, c_paper, smoothstep(-0.35, 0.48, py))
    # Subtle paper grain
    col += (np.sin(px * 220.0) * np.cos(py * 210.0) * 0.012)[..., None]

    # Distant indigo sky inside outermost arch
    outer_r = 0.36
    outer_arch = np.where(
        py >= 0.02,
        smoothstep(outer_r + 0.007, outer_r - 0.007, np.hypot(px, py - 0.02)),
        smoothstep(outer_r + 0.007, outer_r - 0.007, np.abs(px)) * smoothstep(-0.42, -0.40, py),
    )
    col = mix(col, c_indigo, outer_arch)

    # Warm clay sun disc rising gently inside the arch
    sun_y = 0.11 + 0.03 * np.sin(t * 0.9) + 0.025 * bass
    sun_r = 0.145 + 0.018 * bass
    sun_mask = smoothstep(sun_r + 0.008, sun_r - 0.008, np.hypot(px, py - sun_y)) * outer_arch
    col = mix(col, c_clay, sun_mask)
    halo = np.exp(-np.hypot(px, py - sun_y) * 5.0) * outer_arch
    col = mix(col, c_sand, halo * 0.28)

    # Recessed nested arch bands
    for r, band_col, cy in [
        (0.285, c_sand, -0.02),
        (0.215, c_paper, -0.06),
        (0.145, c_ink, -0.10),
    ]:
        rim = np.where(
            py >= cy,
            smoothstep(0.018, 0.006, np.abs(np.hypot(px, py - cy) - r)),
            smoothstep(0.018, 0.006, np.abs(np.abs(px) - r)) * (py > -0.40),
        )
        col = mix(col, band_col, rim * 0.92)

    # Deep doorway void at center bottom
    door_r = 0.125
    door = np.where(
        py >= -0.10,
        smoothstep(door_r + 0.006, door_r - 0.006, np.hypot(px, py + 0.10)),
        smoothstep(door_r + 0.006, door_r - 0.006, np.abs(px)) * (py > -0.26),
    )
    col = mix(col, c_ink, door)

    # Stepping stairs rising toward the doorway
    for i in range(6):
        sy = -0.44 + i * 0.036
        sw = 0.44 - i * 0.048 + 0.008 * np.sin(t * 1.4 + i) * mid
        step_fill = (py >= sy) & (py < sy + 0.036) & (np.abs(px) < sw)
        sc = c_paper if i % 2 == 0 else c_sand
        col = np.where(step_fill[..., None], sc, col)
        edge = smoothstep(0.006, 0.002, np.abs(py - (sy + 0.036))) * (np.abs(px) < sw)
        col = mix(col, c_ink, edge * 0.55)

    # Side accent vertical shadow stripes
    col = mix(col, c_clay, smoothstep(0.012, 0.004, np.abs(np.abs(px) - 0.56)) * 0.65)
    col = mix(col, c_ink, smoothstep(0.006, 0.002, np.abs(np.abs(px) - 0.60)) * 0.35)
    return np.clip(col, 0.0, 1.0)


def render_cutout_bird_mobile(pal):
    # cutout-paper: #EDE9DE #7C5255 #91907D #B63638 #1A1819
    c_paper, c_rosewood, c_sage, c_red, c_ink = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.15
    bass, mid = 0.58, 0.54

    col = np.broadcast_to(c_paper, (H, W, 3)).copy()
    col += (np.sin(px * 250.0) * np.cos(py * 230.0) * 0.016)[..., None]

    # Soft offset sun backing circle
    col = mix(col, c_sage * 0.92, smoothstep(0.28, 0.27, np.hypot(px - 0.28, py + 0.08)) * 0.30)

    # Main vertical stem
    col = mix(col, c_ink, smoothstep(0.0055, 0.0018, seg_dist(px, py, 0.0, 0.50, 0.0, 0.22)))

    # Upper mobile arm
    ang1 = 0.14 * np.sin(t * 0.95) * (0.7 + 0.5 * mid)
    l1x, l1y = -0.34 * np.cos(ang1), 0.22 + 0.34 * np.sin(ang1)
    r1x, r1y = 0.34 * np.cos(ang1), 0.22 - 0.34 * np.sin(ang1)
    col = mix(col, c_ink, smoothstep(0.0055, 0.0018, seg_dist(px, py, l1x, l1y, r1x, r1y)))

    # Left drop to red cutout bead & half-moon
    col = mix(col, c_ink, smoothstep(0.0045, 0.0015, seg_dist(px, py, l1x, l1y, l1x, l1y - 0.26)))
    col = mix(col, c_red, smoothstep(0.056, 0.048, np.hypot(px - l1x, py - (l1y - 0.14))))
    hm = smoothstep(0.095, 0.086, np.hypot(px - l1x, py - (l1y - 0.26))) * (py < (l1y - 0.26))
    col = mix(col, c_rosewood, hm)

    # Right drop to lower mobile arm
    col = mix(col, c_ink, smoothstep(0.0045, 0.0015, seg_dist(px, py, r1x, r1y, r1x, r1y - 0.18)))
    pivot_y = r1y - 0.18
    ang2 = -0.18 * np.sin(t * 1.3 + 1.0) * (0.7 + 0.5 * bass)
    l2x, l2y = r1x - 0.24 * np.cos(ang2), pivot_y + 0.24 * np.sin(ang2)
    r2x, r2y = r1x + 0.24 * np.cos(ang2), pivot_y - 0.24 * np.sin(ang2)
    col = mix(col, c_ink, smoothstep(0.005, 0.0016, seg_dist(px, py, l2x, l2y, r2x, r2y)))

    # Bird 1 silhouette (left of lower arm)
    bx, by = l2x, l2y - 0.11
    col = mix(col, c_ink, smoothstep(0.004, 0.0014, seg_dist(px, py, l2x, l2y, bx, by)))
    body1 = smoothstep(1.03, 0.94, np.hypot((px - bx) / 0.095, (py - by) / 0.048))
    wing1 = smoothstep(1.03, 0.94, np.hypot((px - bx - 0.01) / 0.055, (py - by - 0.042) / 0.030))
    col = mix(col, c_sage, np.clip(body1 + wing1, 0.0, 1.0))
    col = mix(col, c_ink, smoothstep(0.012, 0.006, np.hypot(px - (bx - 0.058), py - (by + 0.010))))

    # Red circle + small sage drop (right of lower arm)
    rx, ry = r2x, r2y - 0.13
    col = mix(col, c_ink, smoothstep(0.004, 0.0014, seg_dist(px, py, r2x, r2y, rx, ry)))
    col = mix(col, c_rosewood, smoothstep(0.072, 0.064, np.hypot(px - rx, py - ry)))
    col = mix(col, c_paper, smoothstep(0.025, 0.019, np.hypot(px - rx, py - ry)))

    # Lower center counterweight bird
    cbx, cby = 0.0, -0.22 + 0.016 * np.sin(t * 1.1)
    col = mix(col, c_ink, smoothstep(0.0045, 0.0015, seg_dist(px, py, 0.0, 0.22, cbx, cby)))
    cbody = smoothstep(1.03, 0.94, np.hypot((px - cbx) / 0.135, (py - cby) / 0.064))
    cwing = smoothstep(1.03, 0.94, np.hypot((px - cbx + 0.02) / 0.075, (py - cby - 0.055) / 0.040))
    col = mix(col, c_red, np.clip(cbody + cwing, 0.0, 1.0))
    col = mix(col, c_paper, smoothstep(0.014, 0.007, np.hypot(px - (cbx + 0.082), py - (cby + 0.012))))
    return np.clip(col, 0.0, 1.0)


def render_ember_record_spin(pal):
    # mar-gaya-night: #1A1819 #383645 #D7C3BB #B63638 #F0EEEB
    c_night, c_slate, c_blush, c_crimson, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.1
    bass, mid, high = 0.60, 0.56, 0.58

    col = mix(c_slate * 0.55, c_night, smoothstep(0.08, 0.72, np.hypot(px, py)))

    # Vinyl record outer body
    r = np.hypot(px, py)
    ang = np.arctan2(py, px)
    disc_r = 0.405 + 0.010 * bass
    disc = smoothstep(disc_r + 0.006, disc_r - 0.006, r)
    col = mix(col, c_night * 0.92, disc)

    # Concentric grooves catching rotating specular sheen
    grooves = 0.5 + 0.5 * np.sin(r * 290.0)
    sheen_ang = ang - t * 0.9
    sheen = np.power(np.clip(np.abs(np.cos(sheen_ang * 2.0 + 0.4)), 0.0, 1.0), 4.0)
    groove_zone = smoothstep(0.145, 0.175, r) * smoothstep(disc_r, disc_r - 0.025, r)
    col = mix(col, c_slate * 1.15, groove_zone * grooves * 0.36)
    col = mix(col, c_blush, groove_zone * sheen * (0.20 + 0.14 * high))

    # Crimson center label
    lbl_r = 0.142
    lbl = smoothstep(lbl_r + 0.005, lbl_r - 0.005, r)
    col = mix(col, c_crimson, lbl)

    # Rotating printed label arc
    arc_ang = np.mod(ang + t * 1.4, np.pi * 2.0)
    label_ring = smoothstep(0.012, 0.004, np.abs(r - 0.098)) * smoothstep(1.2, 0.2, np.abs(arc_ang - 2.0))
    col = mix(col, c_cream, label_ring * lbl * 0.85)
    col = mix(col, c_night, smoothstep(0.022, 0.016, r))
    col = mix(col, c_cream, smoothstep(0.013, 0.008, r))

    # Subtle outer rim highlight
    col = mix(col, c_blush, smoothstep(0.007, 0.002, np.abs(r - disc_r)) * 0.35)

    # Tonearm resting from top-right
    arm_x1, arm_y1 = 0.50, 0.34
    arm_x2, arm_y2 = 0.29 + 0.01 * mid, -0.02
    col = mix(col, c_cream, smoothstep(0.014, 0.007, seg_dist(px, py, arm_x1, arm_y1, arm_x2, arm_y2)) * 0.90)
    # Pivot base & cartridge head
    col = mix(col, c_slate, smoothstep(0.068, 0.060, np.hypot(px - arm_x1, py - arm_y1)))
    col = mix(col, c_cream, smoothstep(0.028, 0.021, np.hypot(px - arm_x1, py - arm_y1)))
    col = mix(col, c_crimson, smoothstep(0.024, 0.017, np.hypot(px - arm_x2, py - arm_y2)))
    return np.clip(col, 0.0, 1.0)


def render_night_ink_lanterns(pal):
    # khatam-night-ink: #140F16 #FF2E88 #12C6BE #FFD21F #F6F0E2
    c_ink, c_magenta, c_teal, c_gold, c_cream = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.15
    bass, mid, high = 0.62, 0.55, 0.60

    # Deep warm-violet ink sky
    col = mix(c_ink, c_magenta * 0.16, smoothstep(-0.55, 0.45, -py))

    # Lanterns rising gently
    lanterns = [
        (-0.46, 0.04, 0.085, 0.115, c_teal, 0.3),
        (-0.19, 0.20, 0.068, 0.092, c_gold, 1.4),
        (0.02, -0.02, 0.115, 0.150, c_magenta, 2.2),
        (0.32, 0.14, 0.078, 0.105, c_gold, 3.1),
        (0.50, -0.18, 0.062, 0.086, c_teal, 4.0),
        (-0.28, -0.26, 0.060, 0.082, c_gold, 5.1),
    ]
    for lx, ly, rx, ry, cc, ph in lanterns:
        ox = lx + 0.025 * np.sin(t * 0.8 + ph)
        oy = ly + 0.02 * np.cos(t * 1.1 + ph)
        d = np.hypot((px - ox) / rx, (py - oy) / ry)
        halo = np.exp(-d * 1.65) * (0.42 + 0.25 * bass)
        col = mix(col, cc, np.clip(halo, 0.0, 1.0) * 0.62)
        body = smoothstep(1.04, 0.94, d)
        col = mix(col, cc, body)
        core = smoothstep(0.62, 0.08, d)
        col = mix(col, c_cream, core * body * 0.72)
        # Top and bottom rim caps
        cap_t = smoothstep(0.014, 0.004, np.maximum(np.abs(px - ox) - rx * 0.42, np.abs(py - (oy + ry * 0.96)) - 0.010))
        cap_b = smoothstep(0.014, 0.004, np.maximum(np.abs(px - ox) - rx * 0.42, np.abs(py - (oy - ry * 0.96)) - 0.010))
        col = mix(col, c_ink, np.clip(cap_t + cap_b, 0.0, 1.0))
        # Hanging tassel
        tx = ox + 0.014 * np.sin(t * 2.1 + ph) * mid
        tassel = smoothstep(0.007, 0.002, seg_dist(px, py, ox, oy - ry, tx, oy - ry - 0.085))
        col = mix(col, c_gold, tassel * 0.9)

    # Shimmering warm sparks
    for i in range(14):
        sx = -0.68 + ((i * 0.27 + 0.13) % 1.36)
        sy = -0.45 + ((i * 0.19 + 0.08) % 0.92)
        tw = 0.5 + 0.5 * np.sin(t * 3.0 + i * 1.9 + high * 1.5)
        col = mix(col, c_cream, smoothstep(0.011, 0.003, np.hypot(px - sx, py - sy)) * tw * 0.85)
    return np.clip(col, 0.0, 1.0)


def render_rust_canyon_bands(pal):
    # naraka-bone-rust: #151417 #6B453B #757981 #DA7F84 #DCD8BE
    c_ink, c_rust, c_stone, c_rose, c_bone = [vec3_arr(hex_rgb(x)) for x in pal[:5]]
    u, v, px, py, _ = make_grid()
    t = 1.25
    bass, mid = 0.58, 0.56

    # Bone-to-rose evening sky
    col = mix(c_rose * 0.92, c_bone, smoothstep(-0.08, 0.45, py))

    # Low soft evening sun
    sun_r = 0.175 + 0.016 * bass
    sun_pos = np.hypot(px - 0.18, py - 0.16)
    col = mix(col, c_bone, smoothstep(sun_r + 0.010, sun_r - 0.010, sun_pos) * 0.85)
    col = mix(col, c_rose, np.exp(-sun_pos * 3.8) * 0.26)

    # Slow drifting cloud ribbons
    for cy, cw, amp, ph in [(0.31, 0.022, 0.22, 0.0), (0.21, 0.016, 0.16, 2.2)]:
        cd = smoothstep(cw, cw * 0.25, np.abs(py - cy - 0.008 * np.sin(px * 6.0 + ph)))
        cd *= smoothstep(amp + 0.15, amp - 0.05, np.abs(px + 0.22 - ph * 0.18))
        col = mix(col, c_bone, cd * 0.55)

    # Stacked canyon ridge silhouettes
    r1 = 0.03 + 0.07 * np.sin(px * 2.8 + 0.8) + 0.025 * np.cos(px * 7.2) + 0.010 * bass
    r2 = -0.09 + 0.065 * np.sin(px * 3.4 - 1.2 + t * 0.12) + 0.02 * np.sin(px * 8.5) + 0.012 * mid
    r3 = -0.22 + 0.055 * np.cos(px * 4.1 + 0.4) + 0.018 * np.sin(px * 10.0)
    r4 = -0.35 + 0.045 * np.sin(px * 5.2 + 2.1)

    col = mix(col, c_stone, smoothstep(r1 + 0.006, r1 - 0.006, py))
    col = mix(col, c_rose * 0.72, smoothstep(r2 + 0.006, r2 - 0.006, py))
    col = mix(col, c_rust, smoothstep(r3 + 0.006, r3 - 0.006, py))
    col = mix(col, c_ink, smoothstep(r4 + 0.006, r4 - 0.006, py))

    # Crisp rim highlights along canyon crests
    col = mix(col, c_bone, smoothstep(0.006, 0.0015, np.abs(py - r1)) * 0.35)
    col = mix(col, c_bone, smoothstep(0.006, 0.0015, np.abs(py - r3)) * 0.22)
    return np.clip(col, 0.0, 1.0)


ITEMS = [
    {
        "slug": "frost-pane-chimes",
        "name": "Frost Pane Chimes",
        "description": "Cool winter glass panes with swaying cobalt and berry chime bars, soft light shafts, and drifting snow dots.",
        "tags": ["glass", "chimes", "winter", "minimal"],
        "palette": "pinjare-ice",
        "reference_loop": "taste-glass-perfume-bottle-exhales-a-dri",
        "renderer": render_frost_pane_chimes,
        "field_code": """param float chime_sway = 1.45 [0.2, 3.0];
param float snow_speed = 0.08 [0.02, 0.4];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 cFrost = vec3(0.871, 0.875, 0.902);
vec3 cBlue = vec3(0.525, 0.612, 0.773);
vec3 col = mix(cBlue, cFrost, smoothstep(-0.45, 0.48, p.y));
float sway = 0.028 * sin(t * chime_sway) * (0.7 + 0.6 * audio_mid);
float bar = smoothstep(0.026, 0.018, abs(p.x - sway)) * smoothstep(0.02, 0.0, abs(p.y - 0.14) - 0.18);
col = mix(col, vec3(0.227, 0.251, 0.733), bar);
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cFrost = {c0};
        vec3 cBlue = {c1};
        vec3 cBerry = {c2};
        vec3 cCobalt = {c3};
        vec3 cInk = {c4};
        col = mix(cBlue, cFrost, smoothstep(-0.45, 0.48, p.y));
        float sh1 = smoothstep(0.24, 0.04, abs((p.x + 0.18) * 0.8 + p.y * 0.6));
        float sh2 = smoothstep(0.18, 0.03, abs((p.x - 0.28) * 0.8 + p.y * 0.6));
        col = mix(col, cFrost, clamp(sh1 * 0.34 + sh2 * 0.24, 0.0, 1.0));
        col = mix(col, cCobalt * 0.78, smoothstep(-0.29, -0.31, p.y));
        col = mix(col, cBerry, smoothstep(0.012, 0.004, abs(p.y + 0.295)));
        for (int i = 0; i < 5; i++) {
          float fi = float(i);
          float cx = -0.40 + fi * 0.20;
          float yb = (i == 0 ? 0.04 : (i == 1 ? -0.05 : (i == 2 ? 0.00 : (i == 3 ? -0.08 : 0.02))));
          float len = (i == 0 ? 0.30 : (i == 1 ? 0.38 : (i == 2 ? 0.44 : (i == 3 ? 0.34 : 0.28))));
          float sway = 0.028 * sin(t * 1.45 + fi * 1.1) * (0.7 + 0.6 * audio_mid);
          vec2 a = vec2(cx, 0.50);
          vec2 b = vec2(cx + sway, yb + len);
          vec2 c = vec2(cx + sway * 1.45, yb);
          vec2 pa = p - a; vec2 ba = b - a;
          float hc = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
          col = mix(col, cInk, smoothstep(0.005, 0.0015, length(pa - ba * hc)) * 0.85);
          vec2 pb = p - b; vec2 cb = c - b;
          float ht = clamp(dot(pb, cb) / max(dot(cb, cb), 1e-6), 0.0, 1.0);
          float dt = length(pb - cb * ht);
          vec3 cc = (i == 2 ? cInk : ((i == 1 || i == 4) ? cBerry : cCobalt));
          col = mix(col, cFrost, smoothstep(0.055, 0.018, dt) * 0.22 * audio_bass);
          col = mix(col, cc, smoothstep(0.024, 0.018, dt));
          float bd = length(p - c);
          col = mix(col, cFrost, smoothstep(0.028, 0.020, bd));
          col = mix(col, cInk, smoothstep(0.030, 0.024, abs(bd - 0.026)) * 0.55);
        }
        col = mix(col, cInk, smoothstep(0.43, 0.45, p.y));
        for (int j = 0; j < 18; j++) {
          float fj = float(j);
          float sx = -0.72 + mod(fj * 0.193 + 0.07, 1.44) + 0.025 * sin(t * 0.9 + fj * 1.7);
          float sy = 0.50 - mod(fj * 0.137 + t * 0.08, 0.96);
          float sr = 0.008 + 0.004 * mod(fj, 3.0);
          float sp = smoothstep(sr, sr * 0.2, length(p - vec2(sx, sy))) * (0.55 + 0.45 * audio_high);
          col = mix(col, cFrost, sp * 0.85);
        }
        col = mix(col, cInk, smoothstep(0.010, 0.004, abs(abs(p.x) - 0.68)) * 0.45);""",
    },
    {
        "slug": "faded-stair-arches",
        "name": "Faded Stair Arches",
        "description": "Sunlit paper archways stepping up toward a deep indigo sky and a breathing clay sun.",
        "tags": ["arch", "steps", "paper", "calm"],
        "palette": "faded-surreal",
        "reference_loop": "taste-fern-coil-unrolls-into-a-seahorse",
        "renderer": render_faded_stair_arches,
        "field_code": """param float sun_rise = 0.11 [0.0, 0.25];
param float sun_size = 0.145 [0.08, 0.24];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 col = mix(vec3(0.769, 0.682, 0.518), vec3(0.871, 0.886, 0.851), smoothstep(-0.35, 0.48, p.y));
float arch = (p.y >= 0.02) ? smoothstep(0.367, 0.353, length(p - vec2(0.0, 0.02))) : smoothstep(0.367, 0.353, abs(p.x));
col = mix(col, vec3(0.278, 0.243, 0.765), arch);
float sun = smoothstep(sun_size + 0.008, sun_size - 0.008, length(p - vec2(0.0, sun_rise + 0.03 * audio_bass))) * arch;
col = mix(col, vec3(0.686, 0.373, 0.322), sun);
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cPaper = {c0};
        vec3 cClay = {c1};
        vec3 cSand = {c2};
        vec3 cIndigo = {c3};
        vec3 cInk = {c4};
        col = mix(cSand * 0.95, cPaper, smoothstep(-0.35, 0.48, p.y));
        col += sin(p.x * 220.0) * cos(p.y * 210.0) * 0.012;
        float outerR = 0.36;
        float outerArch = (p.y >= 0.02)
          ? smoothstep(outerR + 0.007, outerR - 0.007, length(p - vec2(0.0, 0.02)))
          : smoothstep(outerR + 0.007, outerR - 0.007, abs(p.x)) * smoothstep(-0.42, -0.40, p.y);
        col = mix(col, cIndigo, outerArch);
        float sunY = 0.11 + 0.03 * sin(t * 0.9) + 0.025 * audio_bass;
        float sunR = 0.145 + 0.018 * audio_bass;
        float sd = length(p - vec2(0.0, sunY));
        col = mix(col, cClay, smoothstep(sunR + 0.008, sunR - 0.008, sd) * outerArch);
        col = mix(col, cSand, exp(-sd * 5.0) * outerArch * 0.28);
        for (int i = 0; i < 3; i++) {
          float r = (i == 0 ? 0.285 : (i == 1 ? 0.215 : 0.145));
          float cy = (i == 0 ? -0.02 : (i == 1 ? -0.06 : -0.10));
          vec3 bc = (i == 0 ? cSand : (i == 1 ? cPaper : cInk));
          float rim = (p.y >= cy)
            ? smoothstep(0.018, 0.006, abs(length(p - vec2(0.0, cy)) - r))
            : smoothstep(0.018, 0.006, abs(abs(p.x) - r)) * step(-0.40, p.y);
          col = mix(col, bc, rim * 0.92);
        }
        float door = (p.y >= -0.10)
          ? smoothstep(0.131, 0.119, length(p - vec2(0.0, -0.10)))
          : smoothstep(0.131, 0.119, abs(p.x)) * step(-0.26, p.y);
        col = mix(col, cInk, door);
        for (int s = 0; s < 6; s++) {
          float fs = float(s);
          float sy = -0.44 + fs * 0.036;
          float sw = 0.44 - fs * 0.048 + 0.008 * sin(t * 1.4 + fs) * audio_mid;
          if (p.y >= sy && p.y < sy + 0.036 && abs(p.x) < sw) {
            col = (mod(fs, 2.0) < 0.5) ? cPaper : cSand;
          }
          float edge = smoothstep(0.006, 0.002, abs(p.y - (sy + 0.036))) * step(abs(p.x), sw);
          col = mix(col, cInk, edge * 0.55);
        }
        col = mix(col, cClay, smoothstep(0.012, 0.004, abs(abs(p.x) - 0.56)) * 0.65);
        col = mix(col, cInk, smoothstep(0.006, 0.002, abs(abs(p.x) - 0.60)) * 0.35);""",
    },
    {
        "slug": "cutout-bird-mobile",
        "name": "Cutout Bird Mobile",
        "description": "Balanced paper birds, beads, and a half-moon hanging on slim swaying wires over cream stock.",
        "tags": ["paper", "cutout", "mobile", "playful"],
        "palette": "cutout-paper",
        "reference_loop": "taste-fish-climb-a-wheel-and-become-bird",
        "renderer": render_cutout_bird_mobile,
        "field_code": """param float arm_sway = 0.95 [0.2, 2.5];
param float bird_bob = 0.016 [0.005, 0.05];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 col = vec3(0.929, 0.914, 0.871);
float by = -0.22 + bird_bob * sin(t * arm_sway);
float body = smoothstep(1.03, 0.94, length(vec2(p.x / 0.135, (p.y - by) / 0.064)));
col = mix(col, vec3(0.714, 0.212, 0.220), body);
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cPaper = {c0};
        vec3 cRose = {c1};
        vec3 cSage = {c2};
        vec3 cRed = {c3};
        vec3 cInk = {c4};
        col = cPaper;
        col += sin(p.x * 250.0) * cos(p.y * 230.0) * 0.016;
        col = mix(col, cSage * 0.92, smoothstep(0.28, 0.27, length(p - vec2(0.28, -0.08))) * 0.30);
        vec2 s0 = vec2(0.0, 0.50); vec2 s1 = vec2(0.0, 0.22);
        float ds = length((p - s0) - (s1 - s0) * clamp(dot(p - s0, s1 - s0) / dot(s1 - s0, s1 - s0), 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.0055, 0.0018, ds));
        float ang1 = 0.14 * sin(t * 0.95) * (0.7 + 0.5 * audio_mid);
        vec2 l1 = vec2(-0.34 * cos(ang1), 0.22 + 0.34 * sin(ang1));
        vec2 r1 = vec2( 0.34 * cos(ang1), 0.22 - 0.34 * sin(ang1));
        float da1 = length((p - l1) - (r1 - l1) * clamp(dot(p - l1, r1 - l1) / dot(r1 - l1, r1 - l1), 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.0055, 0.0018, da1));
        vec2 l1b = l1 - vec2(0.0, 0.26);
        float dl1 = length((p - l1) - (l1b - l1) * clamp(dot(p - l1, l1b - l1) / dot(l1b - l1, l1b - l1), 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.0045, 0.0015, dl1));
        col = mix(col, cRed, smoothstep(0.056, 0.048, length(p - (l1 - vec2(0.0, 0.14)))));
        float hm = smoothstep(0.095, 0.086, length(p - l1b)) * step(p.y, l1b.y);
        col = mix(col, cRose, hm);
        vec2 pv = r1 - vec2(0.0, 0.18);
        float dr1 = length((p - r1) - (pv - r1) * clamp(dot(p - r1, pv - r1) / dot(pv - r1, pv - r1), 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.0045, 0.0015, dr1));
        float ang2 = -0.18 * sin(t * 1.3 + 1.0) * (0.7 + 0.5 * audio_bass);
        vec2 l2 = pv + vec2(-0.24 * cos(ang2), 0.24 * sin(ang2));
        vec2 r2 = pv + vec2( 0.24 * cos(ang2), -0.24 * sin(ang2));
        float da2 = length((p - l2) - (r2 - l2) * clamp(dot(p - l2, r2 - l2) / dot(r2 - l2, r2 - l2), 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.005, 0.0016, da2));
        vec2 b1 = l2 - vec2(0.0, 0.11);
        float db1 = length((p - l2) - (b1 - l2) * clamp(dot(p - l2, b1 - l2) / dot(b1 - l2, b1 - l2), 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.004, 0.0014, db1));
        float body1 = smoothstep(1.03, 0.94, length(vec2((p.x - b1.x) / 0.095, (p.y - b1.y) / 0.048)));
        float wing1 = smoothstep(1.03, 0.94, length(vec2((p.x - b1.x - 0.01) / 0.055, (p.y - b1.y - 0.042) / 0.030)));
        col = mix(col, cSage, clamp(body1 + wing1, 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.012, 0.006, length(p - (b1 + vec2(-0.058, 0.010)))));
        vec2 rb = r2 - vec2(0.0, 0.13);
        float drb = length((p - r2) - (rb - r2) * clamp(dot(p - r2, rb - r2) / dot(rb - r2, rb - r2), 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.004, 0.0014, drb));
        col = mix(col, cRose, smoothstep(0.072, 0.064, length(p - rb)));
        col = mix(col, cPaper, smoothstep(0.025, 0.019, length(p - rb)));
        vec2 cb = vec2(0.0, -0.22 + 0.016 * sin(t * 1.1));
        float dcb = length((p - s1) - (cb - s1) * clamp(dot(p - s1, cb - s1) / dot(cb - s1, cb - s1), 0.0, 1.0));
        col = mix(col, cInk, smoothstep(0.0045, 0.0015, dcb));
        float cbody = smoothstep(1.03, 0.94, length(vec2(p.x / 0.135, (p.y - cb.y) / 0.064)));
        float cwing = smoothstep(1.03, 0.94, length(vec2((p.x + 0.02) / 0.075, (p.y - cb.y - 0.055) / 0.040)));
        col = mix(col, cRed, clamp(cbody + cwing, 0.0, 1.0));
        col = mix(col, cPaper, smoothstep(0.014, 0.007, length(p - (cb + vec2(0.082, 0.012)))));""",
    },
    {
        "slug": "ember-record-spin",
        "name": "Ember Record Spin",
        "description": "Late-night spinning vinyl grooves with a crimson label, drifting sheen, and a slender resting tonearm.",
        "tags": ["vinyl", "music", "spin", "night"],
        "palette": "mar-gaya-night",
        "reference_loop": "taste-cracked-vinyl-disc-spins-a-hypnoti",
        "renderer": render_ember_record_spin,
        "field_code": """param float spin_speed = 0.9 [0.2, 3.0];
param float sheen_strength = 0.25 [0.05, 0.6];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
float r = length(p);
float ang = atan(p.y, p.x);
vec3 col = mix(vec3(0.12, 0.11, 0.15), vec3(0.102, 0.094, 0.098), smoothstep(0.08, 0.72, r));
float sheen = pow(abs(cos((ang - t * spin_speed) * 2.0)), 4.0) * sheen_strength;
col = mix(col, vec3(0.843, 0.765, 0.733), smoothstep(0.15, 0.40, r) * sheen);
col = mix(col, vec3(0.714, 0.212, 0.220), smoothstep(0.147, 0.137, r));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cNight = {c0};
        vec3 cSlate = {c1};
        vec3 cBlush = {c2};
        vec3 cCrimson = {c3};
        vec3 cCream = {c4};
        float r = length(p);
        float ang = atan(p.y, p.x);
        col = mix(cSlate * 0.55, cNight, smoothstep(0.08, 0.72, r));
        float discR = 0.405 + 0.010 * audio_bass;
        float disc = smoothstep(discR + 0.006, discR - 0.006, r);
        col = mix(col, cNight * 0.92, disc);
        float grooves = 0.5 + 0.5 * sin(r * 290.0);
        float sheen = pow(clamp(abs(cos((ang - t * 0.9) * 2.0 + 0.4)), 0.0, 1.0), 4.0);
        float gZone = smoothstep(0.145, 0.175, r) * smoothstep(discR, discR - 0.025, r);
        col = mix(col, cSlate * 1.15, gZone * grooves * 0.36);
        col = mix(col, cBlush, gZone * sheen * (0.20 + 0.14 * audio_high));
        float lbl = smoothstep(0.147, 0.137, r);
        col = mix(col, cCrimson, lbl);
        float arcA = mod(ang + t * 1.4, 6.283185);
        float lRing = smoothstep(0.012, 0.004, abs(r - 0.098)) * smoothstep(1.2, 0.2, abs(arcA - 2.0));
        col = mix(col, cCream, lRing * lbl * 0.85);
        col = mix(col, cNight, smoothstep(0.022, 0.016, r));
        col = mix(col, cCream, smoothstep(0.013, 0.008, r));
        col = mix(col, cBlush, smoothstep(0.007, 0.002, abs(r - discR)) * 0.35);
        vec2 a1 = vec2(0.50, 0.34);
        vec2 a2 = vec2(0.29 + 0.01 * audio_mid, -0.02);
        vec2 pa = p - a1; vec2 ba = a2 - a1;
        float h = clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0);
        col = mix(col, cCream, smoothstep(0.014, 0.007, length(pa - ba * h)) * 0.90);
        col = mix(col, cSlate, smoothstep(0.068, 0.060, length(p - a1)));
        col = mix(col, cCream, smoothstep(0.028, 0.021, length(p - a1)));
        col = mix(col, cCrimson, smoothstep(0.024, 0.017, length(p - a2)));""",
    },
    {
        "slug": "night-ink-lanterns",
        "name": "Night Ink Lanterns",
        "description": "Glowing magenta, teal, and gold paper lanterns drifting up through a dark night sky with swaying tassels.",
        "tags": ["lanterns", "glow", "night", "warm"],
        "palette": "khatam-night-ink",
        "reference_loop": "snap-2026-12-19-alpha-ember-flame-n",
        "renderer": render_night_ink_lanterns,
        "field_code": """param float lantern_glow = 0.62 [0.1, 1.2];
param float drift_speed = 0.8 [0.2, 2.0];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 col = vec3(0.078, 0.059, 0.086);
vec2 lp = vec2(0.02 + 0.025 * sin(t * drift_speed), -0.02);
float d = length(vec2((p.x - lp.x) / 0.115, (p.y - lp.y) / 0.150));
col = mix(col, vec3(1.0, 0.180, 0.533), clamp(exp(-d * 1.65) * lantern_glow, 0.0, 1.0));
col = mix(col, vec3(0.965, 0.941, 0.886), smoothstep(0.62, 0.08, d) * smoothstep(1.04, 0.94, d));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cInk = {c0};
        vec3 cMagenta = {c1};
        vec3 cTeal = {c2};
        vec3 cGold = {c3};
        vec3 cCream = {c4};
        col = mix(cInk, cMagenta * 0.16, smoothstep(-0.55, 0.45, -p.y));
        for (int i = 0; i < 6; i++) {
          float fi = float(i);
          float lx = (i == 0 ? -0.46 : (i == 1 ? -0.19 : (i == 2 ? 0.02 : (i == 3 ? 0.32 : (i == 4 ? 0.50 : -0.28)))));
          float ly = (i == 0 ?  0.04 : (i == 1 ?  0.20 : (i == 2 ? -0.02 : (i == 3 ? 0.14 : (i == 4 ? -0.18 : -0.26)))));
          float rx = (i == 0 ? 0.085 : (i == 1 ? 0.068 : (i == 2 ? 0.115 : (i == 3 ? 0.078 : (i == 4 ? 0.062 : 0.060)))));
          float ry = (i == 0 ? 0.115 : (i == 1 ? 0.092 : (i == 2 ? 0.150 : (i == 3 ? 0.105 : (i == 4 ? 0.086 : 0.082)))));
          vec3 cc = (i == 2 ? cMagenta : ((i == 0 || i == 4) ? cTeal : cGold));
          float ph = fi * 0.95 + 0.3;
          vec2 lo = vec2(lx + 0.025 * sin(t * 0.8 + ph), ly + 0.02 * cos(t * 1.1 + ph));
          float d = length(vec2((p.x - lo.x) / rx, (p.y - lo.y) / ry));
          col = mix(col, cc, clamp(exp(-d * 1.65) * (0.42 + 0.25 * audio_bass), 0.0, 1.0) * 0.62);
          float body = smoothstep(1.04, 0.94, d);
          col = mix(col, cc, body);
          col = mix(col, cCream, smoothstep(0.62, 0.08, d) * body * 0.72);
          float ct = smoothstep(0.014, 0.004, max(abs(p.x - lo.x) - rx * 0.42, abs(p.y - (lo.y + ry * 0.96)) - 0.010));
          float cb = smoothstep(0.014, 0.004, max(abs(p.x - lo.x) - rx * 0.42, abs(p.y - (lo.y - ry * 0.96)) - 0.010));
          col = mix(col, cInk, clamp(ct + cb, 0.0, 1.0));
          vec2 ta = vec2(lo.x, lo.y - ry);
          vec2 tb = vec2(lo.x + 0.014 * sin(t * 2.1 + ph) * audio_mid, lo.y - ry - 0.085);
          vec2 pa = p - ta; vec2 ba = tb - ta;
          float ht = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
          col = mix(col, cGold, smoothstep(0.007, 0.002, length(pa - ba * ht)) * 0.9);
        }
        for (int j = 0; j < 14; j++) {
          float fj = float(j);
          float sx = -0.68 + mod(fj * 0.27 + 0.13, 1.36);
          float sy = -0.45 + mod(fj * 0.19 + 0.08, 0.92);
          float tw = 0.5 + 0.5 * sin(t * 3.0 + fj * 1.9 + audio_high * 1.5);
          col = mix(col, cCream, smoothstep(0.011, 0.003, length(p - vec2(sx, sy))) * tw * 0.85);
        }""",
    },
    {
        "slug": "rust-canyon-bands",
        "name": "Rust Canyon Bands",
        "description": "Layered rust, stone, and rose canyon ridges under a soft pale evening sun and slow cloud ribbons.",
        "tags": ["canyon", "sunset", "landscape", "calm"],
        "palette": "naraka-bone-rust",
        "reference_loop": "taste-dandelion-seeds-turn-into-moths",
        "renderer": render_rust_canyon_bands,
        "field_code": """param float ridge_swell = 0.065 [0.02, 0.15];
param float sun_size = 0.175 [0.08, 0.28];

vec2 p = vec2((uv.x - 0.5) * aspect, uv.y - 0.5);
vec3 col = mix(vec3(0.855, 0.498, 0.518), vec3(0.863, 0.847, 0.745), smoothstep(-0.08, 0.45, p.y));
col = mix(col, vec3(0.863, 0.847, 0.745), smoothstep(sun_size + 0.01, sun_size - 0.01, length(p - vec2(0.18, 0.16))));
float r1 = -0.09 + ridge_swell * sin(p.x * 3.4 - 1.2 + t * 0.12) + 0.012 * audio_bass;
col = mix(col, vec3(0.420, 0.271, 0.231), smoothstep(r1 + 0.006, r1 - 0.006, p.y));
color = vec4(col, 1.0);""",
        "glsl_body": """        vec3 cInk = {c0};
        vec3 cRust = {c1};
        vec3 cStone = {c2};
        vec3 cRose = {c3};
        vec3 cBone = {c4};
        col = mix(cRose * 0.92, cBone, smoothstep(-0.08, 0.45, p.y));
        float sunR = 0.175 + 0.016 * audio_bass;
        float sd = length(p - vec2(0.18, 0.16));
        col = mix(col, cBone, smoothstep(sunR + 0.010, sunR - 0.010, sd) * 0.85);
        col = mix(col, cRose, exp(-sd * 3.8) * 0.26);
        float c1 = smoothstep(0.022, 0.0055, abs(p.y - 0.31 - 0.008 * sin(p.x * 6.0))) * smoothstep(0.37, 0.17, abs(p.x + 0.22));
        float c2 = smoothstep(0.016, 0.004, abs(p.y - 0.21 - 0.008 * sin(p.x * 6.0 + 2.2))) * smoothstep(0.31, 0.11, abs(p.x - 0.18));
        col = mix(col, cBone, clamp(c1 + c2, 0.0, 1.0) * 0.55);
        float r1 = 0.03 + 0.07 * sin(p.x * 2.8 + 0.8) + 0.025 * cos(p.x * 7.2) + 0.010 * audio_bass;
        float r2 = -0.09 + 0.065 * sin(p.x * 3.4 - 1.2 + t * 0.12) + 0.02 * sin(p.x * 8.5) + 0.012 * audio_mid;
        float r3 = -0.22 + 0.055 * cos(p.x * 4.1 + 0.4) + 0.018 * sin(p.x * 10.0);
        float r4 = -0.35 + 0.045 * sin(p.x * 5.2 + 2.1);
        col = mix(col, cStone, smoothstep(r1 + 0.006, r1 - 0.006, p.y));
        col = mix(col, cRose * 0.72, smoothstep(r2 + 0.006, r2 - 0.006, p.y));
        col = mix(col, cRust, smoothstep(r3 + 0.006, r3 - 0.006, p.y));
        col = mix(col, cInk, smoothstep(r4 + 0.006, r4 - 0.006, p.y));
        col = mix(col, cBone, smoothstep(0.006, 0.0015, abs(p.y - r1)) * 0.35);
        col = mix(col, cBone, smoothstep(0.006, 0.0015, abs(p.y - r3)) * 0.22);""",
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
