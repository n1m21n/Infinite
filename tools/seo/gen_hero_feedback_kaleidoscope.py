#!/usr/bin/env python3
"""Generates the 1200x675 hero diagram for video-feedback-kaleidoscope-loop-in-infinite.
Adheres strictly to docs/brand/BRAND.md and brand.json (Midnight deep #0D1020 mode).
"""
import math
import os
from PIL import Image, ImageDraw, ImageFont

W, H = 1200, 675
img = Image.new("RGBA", (W, H), (13, 16, 32, 255))
draw = ImageDraw.Draw(img)

# Brand tokens (Midnight mode)
DEEP = (13, 16, 32, 255)          # #0D1020
GROUND = (21, 25, 48, 255)        # #151930
SURF1 = (32, 38, 63, 255)         # #20263F
SURF2 = (42, 48, 82, 255)         # #2A3052
SURF3 = (52, 59, 94, 255)         # #343B5E
DOT = (35, 42, 74, 255)           # #232A4A
INK = (238, 241, 250, 255)        # #EEF1FA
INK2 = (163, 170, 203, 255)       # #A3AACB
INK3 = (136, 144, 177, 255)       # #8890B1
SIGNAL = (167, 177, 255, 255)     # #A7B1FF
EMBER = (255, 107, 53, 255)       # #FF6B35
GREEN = (74, 222, 128, 255)       # #4ADE80
CYAN = (56, 189, 248, 255)        # #38BDF8

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FONT_DIR = os.path.join(REPO_ROOT, "art", "brand", "fonts")
f_title = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-SemiBold.ttf"), 26)
f_sub = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-Medium.ttf"), 14)
f_badge = ImageFont.truetype(os.path.join(FONT_DIR, "GeistMono-Medium.ttf"), 11)
f_node = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-SemiBold.ttf"), 15)
f_label = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-Medium.ttf"), 12)
f_mono_sm = ImageFont.truetype(os.path.join(FONT_DIR, "GeistMono-Medium.ttf"), 10)


def rrect(box, r, fill, outline=None, width=1):
    draw.rounded_rectangle(box, radius=r, fill=fill, outline=outline, width=width)


def cable_h(x1, y1, x2, y2, color, width=3):
    mx = (x1 + x2) // 2
    pts = []
    steps = 28
    for i in range(steps + 1):
        t = i / steps
        mt = 1 - t
        bx = mt**3 * x1 + 3 * mt**2 * t * mx + 3 * mt * t**2 * mx + t**3 * x2
        by = mt**3 * y1 + 3 * mt**2 * t * y1 + 3 * mt * t**2 * y2 + t**3 * y2
        pts.append((bx, by))
    draw.line(pts, fill=color, width=width)
    draw.ellipse((x1 - 4, y1 - 4, x1 + 4, y1 + 4), fill=color)
    draw.ellipse((x2 - 4, y2 - 4, x2 + 4, y2 + 4), fill=color)


def cable_v(x1, y1, x2, y2, color, width=2):
    my = (y1 + y2) // 2
    pts = []
    steps = 24
    for i in range(steps + 1):
        t = i / steps
        mt = 1 - t
        bx = mt**3 * x1 + 3 * mt**2 * t * x1 + 3 * mt * t**2 * x2 + t**3 * x2
        by = mt**3 * y1 + 3 * mt**2 * t * my + 3 * mt * t**2 * my + t**3 * y2
        pts.append((bx, by))
    draw.line(pts, fill=color, width=width)
    draw.ellipse((x1 - 4, y1 - 4, x1 + 4, y1 + 4), fill=color)
    draw.ellipse((x2 - 4, y2 - 4, x2 + 4, y2 + 4), fill=color)


def cable_loop(x1, y1, x2, y2, drop_y, color, width=3):
    """Draws a clean underside return cable for the feedback loop."""
    pts = [
        (x1, y1),
        (x1, drop_y),
        (x2 - 26, drop_y),
        (x2 - 26, y2),
        (x2, y2),
    ]
    draw.line(pts, fill=color, width=width, joint="curve")
    draw.ellipse((x1 - 4, y1 - 4, x1 + 4, y1 + 4), fill=color)
    draw.ellipse((x2 - 4, y2 - 4, x2 + 4, y2 + 4), fill=color)


def draw_node(x, y, w, h, title, accent, rows, badge=None):
    rrect((x, y, x + w, y + h), 12, GROUND, outline=SURF3, width=2)
    rrect((x, y, x + w, y + 34), 12, SURF1, outline=SURF3, width=1)
    draw.rectangle((x + 1, y + 22, x + w - 1, y + 34), fill=SURF1)
    draw.ellipse((x + 12, y + 12, x + 20, y + 20), fill=accent)
    draw.text((x + 28, y + 8), title, font=f_node, fill=INK)
    if badge:
        bw = len(badge) * 7
        draw.text((x + w - 12 - bw, y + 10), badge, font=f_mono_sm, fill=accent)
    ry = y + 46
    for k, v in rows:
        draw.text((x + 14, ry), k, font=f_label, fill=INK3)
        rrect((x + w - 82, ry - 2, x + w - 14, ry + 16), 5, SURF2, outline=SURF3)
        draw.text((x + w - 74, ry + 1), v, font=f_mono_sm, fill=INK)
        ry += 24


# Subtle dot grid background
for gx in range(24, W, 24):
    for gy in range(24, H, 24):
        draw.ellipse((gx - 1, gy - 1, gx + 1, gy + 1), fill=DOT)

# Header badge + title
rrect((48, 36, 232, 62), 13, SURF1, outline=SURF3)
draw.text((62, 43), "VISUAL FEEDBACK LOOP", font=f_badge, fill=SIGNAL)
draw.text((48, 76), "Make a glowing kaleidoscope feedback loop", font=f_title, fill=INK)
draw.text((48, 112), "Shape + Feedback  ->  Blend  ->  Transform (loop)  ->  Kaleidoscope  ->  Bloom  ->  Output", font=f_sub, fill=INK2)

# LFO node above Kaleidoscope
lfo_x, lfo_y, lfo_w, lfo_h = 682, 162, 195, 108
draw_node(lfo_x, lfo_y, lfo_w, lfo_h, "LFO", CYAN, [
    ("shape", "sine"),
    ("rate", "0.12 Hz"),
], badge="MOD")

# Shape node (top-left of loop)
sh_x, sh_y, sh_w, sh_h = 48, 210, 190, 140
draw_node(sh_x, sh_y, sh_w, sh_h, "Shape", EMBER, [
    ("shape", "star"),
    ("fill", "#FF6B35"),
    ("size", "0.42"),
], badge="SRC")

# Feedback node (bottom-left of loop)
fb_x, fb_y, fb_w, fb_h = 48, 412, 190, 108
draw_node(fb_x, fb_y, fb_w, fb_h, "Feedback", SIGNAL, [
    ("delay", "1 frame"),
    ("loop", "active"),
], badge="MEM")

# Blend node
bl_x, bl_y, bl_w, bl_h = 286, 286, 185, 120
draw_node(bl_x, bl_y, bl_w, bl_h, "Blend", SIGNAL, [
    ("mode", "Screen"),
    ("opacity", "0.90"),
], badge="COMP")

# Transform node (loop branch)
tr_x, tr_y, tr_w, tr_h = 286, 444, 185, 120
draw_node(tr_x, tr_y, tr_w, tr_h, "Transform", GREEN, [
    ("Scale", "1.03"),
    ("Rotation", "2.5 deg"),
], badge="LOOP")

# Kaleidoscope node
kl_x, kl_y, kl_w, kl_h = 540, 310, 210, 146
draw_node(kl_x, kl_y, kl_w, kl_h, "Kaleidoscope", CYAN, [
    ("Segments", "8"),
    ("Rotation", "0.42 rad"),
    ("Zoom", "1.10"),
], badge="FX")

# Bloom node
bm_x, bm_y, bm_w, bm_h = 796, 310, 190, 146
draw_node(bm_x, bm_y, bm_w, bm_h, "Bloom", EMBER, [
    ("Threshold", "0.45"),
    ("Intensity", "1.60"),
    ("Radius", "5.0 px"),
], badge="FX")

# Output node with mini kaleidoscope preview
out_x, out_y, out_w, out_h = 1028, 282, 132, 188
draw_node(out_x, out_y, out_w, out_h, "Output", GREEN, [], badge="OUT")
px, py, pw, ph = out_x + 14, out_y + 46, out_w - 28, out_w - 28
rrect((px, py, px + pw, py + ph), 8, DEEP, outline=SURF3)
cx, cy = px + pw // 2, py + ph // 2
for ring, col in [(36, SURF3), (28, SIGNAL), (20, CYAN), (12, EMBER)]:
    pts = []
    for i in range(16):
        ang = i * (2 * math.pi / 16)
        rad = ring if i % 2 == 0 else ring * 0.55
        pts.append((cx + math.cos(ang) * rad, cy + math.sin(ang) * rad))
    draw.polygon(pts, outline=col)
draw.ellipse((cx - 4, cy - 4, cx + 4, cy + 4), fill=INK)
draw.text((out_x + 22, out_y + 158), "1920x1080", font=f_mono_sm, fill=INK3)

# Cables
cable_h(sh_x + sh_w, sh_y + 62, bl_x, bl_y + 48, EMBER, width=3)
cable_h(fb_x + fb_w, fb_y + 54, bl_x, bl_y + 84, SIGNAL, width=3)
cable_v(bl_x + bl_w // 2, bl_y + bl_h, tr_x + tr_w // 2, tr_y, GREEN, width=3)
cable_loop(tr_x + tr_w // 2, tr_y + tr_h, fb_x, fb_y + 54, 594, GREEN, width=3)
draw.text((140, 604), "1-frame feedback return", font=f_mono_sm, fill=GREEN)

cable_h(bl_x + bl_w, bl_y + 60, kl_x, kl_y + 72, SIGNAL, width=3)
cable_h(kl_x + kl_w, kl_y + 72, bm_x, bm_y + 72, CYAN, width=3)
cable_h(bm_x + bm_w, bm_y + 72, out_x, out_y + 92, EMBER, width=3)
cable_v(lfo_x + 60, lfo_y + lfo_h, kl_x + 120, kl_y, CYAN, width=2)

out_path = os.path.join(REPO_ROOT, "website", "assets", "blog_video-feedback-kaleidoscope-loop-in-infinite.png")
img.convert("RGB").save(out_path, "PNG", optimize=True)
print("Wrote", out_path, img.size)
