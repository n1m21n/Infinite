#!/usr/bin/env python3
"""Generates the 1200x675 hero diagram for turn-chords-into-an-arpeggio-in-infinite.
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
draw.text((62, 43), "CHORD TO ARPEGGIO", font=f_badge, fill=SIGNAL)
draw.text((48, 76), "Turn chords into a moving arpeggio in Infinite", font=f_title, fill=INK)
draw.text((48, 112), "Chorder / MIDI Notes  ->  Arpeggiator  ->  Analog  ->  Delay & Reverb  ->  Audio Out", font=f_sub, fill=INK2)

# Chorder (top left)
ch_x, ch_y, ch_w, ch_h = 48, 195, 220, 142
draw_node(ch_x, ch_y, ch_w, ch_h, "Chorder", GREEN, [
    ("scale / root", "min / C"),
    ("rate", "1 bar"),
    ("notes", "4 (7th)"),
], badge="NOTES")

# MIDI Notes (bottom left)
mn_x, mn_y, mn_w, mn_h = 48, 375, 220, 118
draw_node(mn_x, mn_y, mn_w, mn_h, "MIDI Notes", GREEN, [
    ("channel", "all"),
    ("poly", "8 voices"),
], badge="NOTES")

# Arpeggiator (center-left, with step gate grid)
arp_x, arp_y, arp_w, arp_h = 330, 220, 250, 250
draw_node(arp_x, arp_y, arp_w, arp_h, "Arpeggiator", GREEN, [
    ("mode", "Up/Down"),
    ("octaves", "2"),
    ("rate", "1/16"),
    ("gate", "65%"),
], badge="NOTES")

# Gate step grid inside Arpeggiator bottom
gx0, gy0 = arp_x + 14, arp_y + 160
step_w, step_h, gap = 25, 26, 3
active_steps = [1, 1, 0, 1, 1, 1, 0, 1]
heights = [0.95, 0.70, 0.25, 0.85, 0.90, 0.65, 0.25, 0.80]
for i in range(8):
    sx = gx0 + i * (step_w + gap)
    rrect((sx, gy0, sx + step_w, gy0 + step_h), 4, SURF2, outline=SURF3)
    if active_steps[i]:
        bar_h = int((step_h - 6) * heights[i])
        rrect((sx + 3, gy0 + step_h - 3 - bar_h, sx + step_w - 3, gy0 + step_h - 3), 2, GREEN)
draw.text((arp_x + 14, gy0 + step_h + 6), "gate step grid (accents + rests)", font=f_mono_sm, fill=INK3)

# LFO above Analog
lfo_x, lfo_y, lfo_w, lfo_h = 640, 152, 200, 102
draw_node(lfo_x, lfo_y, lfo_w, lfo_h, "LFO", CYAN, [
    ("shape", "sine"),
    ("rate", "0.15 Hz"),
], badge="MOD")

# Analog (center-right)
an_x, an_y, an_w, an_h = 640, 286, 200, 142
draw_node(an_x, an_y, an_w, an_h, "Analog", SIGNAL, [
    ("wave", "saw + sub"),
    ("cutoff", "1.4 kHz"),
    ("res", "0.32"),
], badge="SYNTH")

# Delay & Reverb stacked on right-middle
dl_x, dl_y, dl_w, dl_h = 900, 185, 240, 118
draw_node(dl_x, dl_y, dl_w, dl_h, "Delay", EMBER, [
    ("time", "1/8 dot"),
    ("bounce", "on"),
], badge="FX")

rv_x, rv_y, rv_w, rv_h = 900, 330, 240, 118
draw_node(rv_x, rv_y, rv_w, rv_h, "Reverb", EMBER, [
    ("size / decay", "0.78"),
    ("mix", "0.35"),
], badge="FX")

# Audio Out (bottom right)
ao_x, ao_y, ao_w, ao_h = 900, 476, 240, 102
draw_node(ao_x, ao_y, ao_w, ao_h, "Audio Out", SIGNAL, [
    ("gain", "0.0 dB"),
    ("status", "active"),
], badge="OUT")

# Note cables
cable_h(ch_x + ch_w, ch_y + 72, arp_x, arp_y + 72, GREEN)
cable_h(mn_x + mn_w, mn_y + 60, arp_x, arp_y + 115, GREEN)
cable_h(arp_x + arp_w, arp_y + 92, an_x, an_y + 62, GREEN)

# Modulation cable
cable_v(lfo_x + lfo_w // 2, lfo_y + lfo_h, an_x + an_w // 2, an_y, CYAN)

# Audio cables
cable_h(an_x + an_w, an_y + 62, dl_x, dl_y + 58, SIGNAL)
cable_v(dl_x + dl_w // 2, dl_y + dl_h, rv_x + rv_w // 2, rv_y, EMBER)
cable_v(rv_x + rv_w // 2, rv_y + rv_h, ao_x + ao_w // 2, ao_y, SIGNAL)

# Footer caption pill
rrect((48, 608, 1140, 644), 10, GROUND, outline=SURF3)
draw.text((66, 619), "TIP: Turn Chorder 'notes' up to 4 or 5 so Arpeggiator has 7th and 9th tones to climb through", font=f_label, fill=INK2)

out_path = os.path.join(REPO_ROOT, "website", "assets", "blog_turn-chords-into-an-arpeggio-in-infinite.png")
img.save(out_path, "PNG")
print("Wrote", out_path)
