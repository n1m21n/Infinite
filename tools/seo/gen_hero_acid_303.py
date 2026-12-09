#!/usr/bin/env python3
"""Generates the 1200x675 hero diagram for acid-303-bassline-patch-in-infinite.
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
    steps = 24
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


def draw_node(x, y, w, h, title, accent, rows, badge=None):
    rrect((x, y, x + w, y + h), 12, GROUND, outline=SURF3, width=2)
    rrect((x, y, x + w, y + 34), 12, SURF1, outline=SURF3, width=1)
    draw.rectangle((x + 1, y + 22, x + w - 1, y + 34), fill=SURF1)
    draw.ellipse((x + 12, y + 12, x + 20, y + 20), fill=accent)
    draw.text((x + 28, y + 8), title, font=f_node, fill=INK)
    if badge:
        draw.text((x + w - 12 - len(badge) * 7, y + 10), badge, font=f_mono_sm, fill=accent)
    ry = y + 46
    for k, v in rows:
        draw.text((x + 14, ry), k, font=f_label, fill=INK3)
        rrect((x + w - 88, ry - 2, x + w - 14, ry + 16), 5, SURF2, outline=SURF3)
        draw.text((x + w - 80, ry + 1), v, font=f_mono_sm, fill=INK)
        ry += 24


# Subtle dot grid background
for gx in range(24, W, 24):
    for gy in range(24, H, 24):
        draw.ellipse((gx - 1, gy - 1, gx + 1, gy + 1), fill=DOT)

# Header badge + title
rrect((48, 36, 260, 62), 13, SURF1, outline=SURF3)
draw.text((62, 43), "303 ACID BASSLINE", font=f_badge, fill=EMBER)
draw.text((48, 76), "Build a squelchy 303 acid bassline in Infinite", font=f_title, fill=INK)
draw.text((48, 112), "Note Sequencer  ->  Analog (diode lp)  ->  Saturator  ->  Delay  ->  Audio Out", font=f_sub, fill=INK2)

# Note Sequencer
ns_x, ns_y, ns_w, ns_h = 38, 188, 198, 152
draw_node(ns_x, ns_y, ns_w, ns_h, "Note Sequencer", SIGNAL, [
    ("steps", "16"),
    ("rate", "1/16"),
    ("gate", "55%"),
    ("octaves", "C2 / C3"),
], "NOTES")

# Analog (diode lp filter)
an_x, an_y, an_w, an_h = 272, 164, 224, 248
draw_node(an_x, an_y, an_w, an_h, "Analog", GREEN, [
    ("osc 1", "saw"),
    ("voices", "1 (mono)"),
    ("glide", "0.06 s"),
    ("filter", "diode lp"),
    ("cutoff", "240 Hz"),
    ("reso", "0.78"),
    ("drive", "0.35"),
    ("key track", "0.50"),
], "SYNTH")

# Saturator
st_x, st_y, st_w, st_h = 532, 188, 198, 152
draw_node(st_x, st_y, st_w, st_h, "Saturator", EMBER, [
    ("model1", "diode"),
    ("amount1", "0.45"),
    ("model2", "tape"),
    ("amount2", "0.20"),
], "DRIVE")

# Delay
dl_x, dl_y, dl_w, dl_h = 766, 188, 196, 152
draw_node(dl_x, dl_y, dl_w, dl_h, "Delay", SIGNAL, [
    ("rate", "1/16"),
    ("feedback", "25%"),
    ("bounce", "ON"),
    ("mix", "0.18"),
], "SPACE")

# Audio Out
ao_x, ao_y, ao_w, ao_h = 998, 214, 164, 96
draw_node(ao_x, ao_y, ao_w, ao_h, "Audio Out", GREEN, [
    ("gain", "0.0 dB"),
    ("out", "1 + 2"),
], "OUT")

# Envelope (bottom modulation)
ev_x, ev_y, ev_w, ev_h = 272, 456, 224, 146
draw_node(ev_x, ev_y, ev_w, ev_h, "Envelope", CYAN, [
    ("output", "ADSR"),
    ("per voice", "ON"),
    ("decay", "180 ms"),
    ("sustain", "0.00"),
], "MOD")

# Note + Audio cables
cable_h(ns_x + ns_w, ns_y + 58, an_x, an_y + 58, SIGNAL)
cable_h(an_x + an_w, an_y + 58, st_x, st_y + 58, GREEN)
cable_h(st_x + st_w, st_y + 58, dl_x, dl_y + 58, EMBER)
cable_h(dl_x + dl_w, dl_y + 58, ao_x, ao_y + 48, SIGNAL)

# Modulation cable from Envelope to Analog filter cutoff
cable_v(ev_x + 112, ev_y, an_x + 112, an_y + an_h, CYAN)

# Footer caption
rrect((48, 618, 1152, 648), 8, SURF1, outline=SURF3)
draw.text((66, 626), "TIP: Set Analog to 1 voice with short glide, choose 'diode lp', and cable Envelope (ADSR + per voice) to filter cutoff.", font=f_label, fill=INK2)

out_path = os.path.join(REPO_ROOT, "website", "assets", "blog_acid-303-bassline-patch-in-infinite.png")
img.convert("RGB").save(out_path, "PNG")
print("Saved", out_path)
