#!/usr/bin/env python3
"""Generates the 1200x675 hero diagram for send-visuals-to-a-projector-or-obs-in-infinite.
Adheres strictly to docs/brand/BRAND.md and brand.json (Midnight deep #0D1020 mode).
"""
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


def draw_node(x, y, w, h, title, accent, rows, badge=None):
    rrect((x, y, x + w, y + h), 12, GROUND, outline=SURF3, width=2)
    rrect((x, y, x + w, y + 34), 12, SURF1, outline=SURF3, width=1)
    draw.rectangle((x + 1, y + 22, x + w - 1, y + 34), fill=SURF1)
    draw.ellipse((x + 12, y + 12, x + 20, y + 20), fill=accent)
    draw.text((x + 28, y + 8), title, font=f_node, fill=INK)
    if badge:
        draw.text((x + w - 12 - len(badge) * 6.5, y + 10), badge, font=f_mono_sm, fill=accent)
    ry = y + 46
    for k, v in rows:
        draw.text((x + 14, ry), k, font=f_label, fill=INK3)
        val_w = max(84, len(v) * 7 + 16)
        rrect((x + w - val_w - 14, ry - 2, x + w - 14, ry + 16), 5, SURF2, outline=SURF3)
        draw.text((x + w - val_w - 6, ry + 1), v, font=f_mono_sm, fill=INK)
        ry += 24


# Subtle dot grid background
for gx in range(24, W, 24):
    for gy in range(24, H, 24):
        draw.ellipse((gx - 1, gy - 1, gx + 1, gy + 1), fill=DOT)

# Header badge + title
rrect((48, 36, 265, 62), 13, SURF1, outline=SURF3)
draw.text((62, 43), "VJ & LIVE OUTPUT ROUTING", font=f_badge, fill=SIGNAL)
draw.text((48, 76), "Send visuals to a projector, OBS, or VJ app in Infinite", font=f_title, fill=INK)
draw.text((48, 112), "Shape / Visuals  ->  Projection (Corner Pin)  ->  Output / Syphon Out / NDI Out", font=f_sub, fill=INK2)

# Node 1: Visual Source (Shape + Feedback)
sh_x, sh_y, sh_w, sh_h = 48, 250, 210, 150
draw_node(sh_x, sh_y, sh_w, sh_h, "Shape", CYAN, [
    ("shape", "Polygon"),
    ("sides", "6"),
    ("glow", "0.45"),
    ("res", "1920x1080"),
], "2D SOURCE")

# Node 2: Projection (Corner Pin / Mesh Grid)
pr_x, pr_y, pr_w, pr_h = 330, 210, 260, 230
draw_node(pr_x, pr_y, pr_w, pr_h, "Projection", EMBER, [
    ("mode", "Corner Pin"),
    ("pattern", "Grid"),
    ("match res", "OFF"),
    ("width", "1920"),
    ("height", "1080"),
], "WARP")

# Mini corner-pin diagram inside Projection bottom area
px0, py0, pw0, ph0 = pr_x + 20, pr_y + 168, pr_w - 40, 48
rrect((px0, py0, px0 + pw0, py0 + ph0), 6, SURF1, outline=SURF3)
quad = [(px0 + 18, py0 + 8), (px0 + pw0 - 12, py0 + 12), (px0 + pw0 - 24, py0 + ph0 - 8), (px0 + 10, py0 + ph0 - 10)]
draw.polygon(quad, outline=EMBER, width=2)
for qx, qy in quad:
    draw.ellipse((qx - 3, qy - 3, qx + 3, qy + 3), fill=INK)

# Right column: 3 destination nodes
# 1) Output (Projector window)
out_x, out_y, out_w, out_h = 680, 165, 250, 120
draw_node(out_x, out_y, out_w, out_h, "Output", GREEN, [
    ("window", "Fullscreen"),
    ("display", "2: Projector"),
    ("status", "60 fps"),
], "PROJECTOR")

# 2) Syphon Out (OBS / Resolume same machine)
sy_x, sy_y, sy_w, sy_h = 680, 310, 250, 120
draw_node(sy_x, sy_y, sy_w, sy_h, "Syphon Out", SIGNAL, [
    ("server", "Infinite Output"),
    ("format", "Syphon / Spout"),
    ("status", "Broadcasting"),
], "LOCAL GPU")

# 3) NDI Out (Network)
nd_x, nd_y, nd_w, nd_h = 680, 455, 250, 120
draw_node(nd_x, nd_y, nd_w, nd_h, "NDI Out", CYAN, [
    ("source", "Infinite"),
    ("transport", "Gigabit LAN"),
    ("status", "Broadcasting"),
], "NETWORK")

# Destination badges on far right
dests = [
    (out_y + 22, "Stage / Wall", "HDMI / USB-C", GREEN),
    (sy_y + 22, "OBS / Resolume", "Zero-copy GPU", SIGNAL),
    (nd_y + 22, "2nd Laptop", "Video over IP", CYAN),
]
for dy, dtitle, dsub, dcol in dests:
    rrect((985, dy, 1152, dy + 76), 10, SURF1, outline=dcol, width=2)
    draw.text((1003, dy + 16), dtitle, font=f_node, fill=INK)
    draw.text((1003, dy + 42), dsub, font=f_label, fill=INK2)

# Cables
cable_h(sh_x + sh_w, sh_y + 75, pr_x, pr_y + 115, CYAN, width=3)
cable_h(pr_x + pr_w, pr_y + 85, out_x, out_y + 60, GREEN, width=3)
cable_h(pr_x + pr_w, pr_y + 115, sy_x, sy_y + 60, SIGNAL, width=3)
cable_h(pr_x + pr_w, pr_y + 145, nd_x, nd_y + 60, CYAN, width=3)

cable_h(out_x + out_w, out_y + 60, 985, out_y + 60, GREEN, width=2)
cable_h(sy_x + sy_w, sy_y + 60, 985, sy_y + 60, SIGNAL, width=2)
cable_h(nd_x + nd_w, nd_y + 60, 985, nd_y + 60, CYAN, width=2)

# Footer note
draw.text((48, 632), "infinitedevices.org  |  Output -> Projector, Syphon Out -> OBS / Resolume, NDI Out -> Network", font=f_badge, fill=INK3)

out_path = os.path.join(REPO_ROOT, "website", "assets", "blog_send-visuals-to-a-projector-or-obs-in-infinite.png")
img.convert("RGB").save(out_path, "PNG")
print("Saved:", out_path)
