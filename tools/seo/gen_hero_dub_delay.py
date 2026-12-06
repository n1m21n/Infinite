#!/usr/bin/env python3
"""Generates the 1200x675 hero diagram for dub-delay-and-tape-echo-effect-in-infinite.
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
        rrect((x + w - 86, ry - 2, x + w - 14, ry + 16), 5, SURF2, outline=SURF3)
        draw.text((x + w - 78, ry + 1), v, font=f_mono_sm, fill=INK)
        ry += 24


# Subtle dot grid background
for gx in range(24, W, 24):
    for gy in range(24, H, 24):
        draw.ellipse((gx - 1, gy - 1, gx + 1, gy + 1), fill=DOT)

# Header badge + title
rrect((48, 36, 250, 62), 13, SURF1, outline=SURF3)
draw.text((62, 43), "DUB DELAY & TAPE ECHO", font=f_badge, fill=SIGNAL)
draw.text((48, 76), "Build a dub delay and tape echo effect in Infinite", font=f_title, fill=INK)
draw.text((48, 112), "Analog  ->  Delay (Tape Mode)  ->  Audio Filter  ->  Reverb  ->  Audio Out", font=f_sub, fill=INK2)

# Row 1: Analog (synth chord stab)
an_x, an_y, an_w, an_h = 40, 195, 190, 146
draw_node(an_x, an_y, an_w, an_h, "Analog", GREEN, [
    ("osc", "Saw"),
    ("decay", "220 ms"),
    ("sustain", "0.00"),
    ("filter", "1.4 kHz"),
], "SYNTH")

# Delay (tape mode)
dl_x, dl_y, dl_w, dl_h = 266, 175, 224, 242
draw_node(dl_x, dl_y, dl_w, dl_h, "Delay", EMBER, [
    ("rate", "1/8 dot"),
    ("feedback", "64%"),
    ("tone", "-0.35"),
    ("bounce", "ON"),
    ("tape", "ON"),
    ("wow / flut", "0.3 / 0.15"),
    ("sat / diff", "0.4 / 0.35"),
    ("mix", "0.42"),
], "TAPE FX")

# Audio Filter
af_x, af_y, af_w, af_h = 526, 195, 196, 146
draw_node(af_x, af_y, af_w, af_h, "Audio Filter", SIGNAL, [
    ("type", "LP24"),
    ("freq", "1.8 kHz"),
    ("q", "1.10"),
    ("mix", "1.00"),
], "FILTER")

# Reverb
rv_x, rv_y, rv_w, rv_h = 758, 195, 190, 146
draw_node(rv_x, rv_y, rv_w, rv_h, "Reverb", SIGNAL, [
    ("size", "0.72"),
    ("decay", "3.2 s"),
    ("damping", "0.50"),
    ("mix", "0.32"),
], "SPACE")

# Audio Out
ao_x, ao_y, ao_w, ao_h = 984, 220, 176, 96
draw_node(ao_x, ao_y, ao_w, ao_h, "Audio Out", GREEN, [
    ("gain", "0.0 dB"),
    ("out", "1 + 2"),
], "OUT")

# LFO (bottom modulation)
lf_x, lf_y, lf_w, lf_h = 430, 470, 220, 124
draw_node(lf_x, lf_y, lf_w, lf_h, "LFO", CYAN, [
    ("shape", "Sine"),
    ("rate", "4 bars"),
    ("depth", "subtle"),
], "MOD")

# Audio cables
cable_h(an_x + an_w, an_y + 58, dl_x, dl_y + 58, GREEN)
cable_h(dl_x + dl_w, dl_y + 58, af_x, af_y + 58, EMBER)
cable_h(af_x + af_w, af_y + 58, rv_x, rv_y + 58, SIGNAL)
cable_h(rv_x + rv_w, rv_y + 58, ao_x, ao_y + 48, SIGNAL)

# Modulation cables from LFO to Delay feedback & Audio Filter freq
cable_v(lf_x + 55, lf_y, dl_x + 115, dl_y + dl_h, CYAN)
cable_v(lf_x + 165, lf_y, af_x + 100, af_y + af_h, CYAN)

# Footer caption
rrect((48, 616, 1152, 646), 8, SURF1, outline=SURF3)
draw.text((66, 624), "TIP: Tick 'bounce' for stereo ping-pong echoes and 'tape' for wow, flutter, saturation, and diffusion.", font=f_label, fill=INK2)

out_path = os.path.join(REPO_ROOT, "website", "assets", "blog_dub-delay-and-tape-echo-effect-in-infinite.png")
img.convert("RGB").save(out_path, "PNG")
print("Saved", out_path)
