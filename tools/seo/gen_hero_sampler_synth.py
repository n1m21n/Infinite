#!/usr/bin/env python3
"""Generates the 1200x675 hero diagram for turn-any-sound-into-a-playable-synth-with-sampler.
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
        rrect((x + w - 82, ry - 2, x + w - 14, ry + 16), 5, SURF2, outline=SURF3)
        draw.text((x + w - 74, ry + 1), v, font=f_mono_sm, fill=INK)
        ry += 24


# Subtle dot grid background
for gx in range(24, W, 24):
    for gy in range(24, H, 24):
        draw.ellipse((gx - 1, gy - 1, gx + 1, gy + 1), fill=DOT)

# Header badge + title
rrect((48, 36, 232, 62), 13, SURF1, outline=SURF3)
draw.text((62, 43), "SAMPLER SOUND DESIGN", font=f_badge, fill=SIGNAL)
draw.text((48, 76), "Turn any sound into a playable synth in Infinite", font=f_title, fill=INK)
draw.text((48, 112), "MIDI Notes / Note Sequencer  ->  Sampler (loop + fade)  ->  Chorus  ->  Reverb  ->  Audio Out", font=f_sub, fill=INK2)

# MIDI Notes (top left)
mn_x, mn_y, mn_w, mn_h = 48, 200, 215, 118
draw_node(mn_x, mn_y, mn_w, mn_h, "MIDI Notes", GREEN, [
    ("channel", "all"),
    ("poly", "8 voices"),
], badge="NOTES")

# Note Sequencer (bottom left)
ns_x, ns_y, ns_w, ns_h = 48, 355, 215, 140
draw_node(ns_x, ns_y, ns_w, ns_h, "Note Sequencer", GREEN, [
    ("steps", "16"),
    ("gate", "0.65"),
    ("root", "C4"),
], badge="NOTES")

# LFO above Sampler
lfo_x, lfo_y, lfo_w, lfo_h = 338, 152, 195, 102
draw_node(lfo_x, lfo_y, lfo_w, lfo_h, "LFO", CYAN, [
    ("shape", "sine"),
    ("rate", "0.18 Hz"),
], badge="MOD")

# Sampler node (tall, with waveform + trim handles)
sm_x, sm_y, sm_w, sm_h = 305, 276, 260, 290
draw_node(sm_x, sm_y, sm_w, sm_h, "Sampler", EMBER, [], badge="SYNTH")

wf_x, wf_y, wf_w, wf_h = sm_x + 14, sm_y + 44, sm_w - 28, 74
rrect((wf_x, wf_y, wf_x + wf_w, wf_y + wf_h), 8, DEEP, outline=SURF3)
for i in range(44):
    bx = wf_x + 10 + i * 5
    env = math.exp(-max(0, i - 6) * 0.045)
    amp = int(5 + 24 * env * (0.45 + 0.55 * abs(math.sin(i * 0.42))))
    cy = wf_y + wf_h // 2
    draw.line((bx, cy - amp, bx, cy + amp), fill=EMBER if 6 <= i <= 34 else SURF3, width=2)
# Start / End trim markers
draw.line((wf_x + 38, wf_y + 6, wf_x + 38, wf_y + wf_h - 6), fill=GREEN, width=2)
draw.line((wf_x + 180, wf_y + 6, wf_x + 180, wf_y + wf_h - 6), fill=GREEN, width=2)

# Sampler parameters
ry = wf_y + wf_h + 14
for k, v in [
    ("loop", "on"),
    ("fade in / out", "20 / 30 ms"),
    ("pitch", "0.0 st"),
    ("finetune", "0 c"),
    ("decay", "0.80 s"),
    ("volume", "0.85"),
]:
    draw.text((sm_x + 14, ry), k, font=f_label, fill=INK3)
    rrect((sm_x + sm_w - 94, ry - 2, sm_x + sm_w - 14, ry + 16), 5, SURF2, outline=SURF3)
    draw.text((sm_x + sm_w - 86, ry + 1), v, font=f_mono_sm, fill=INK)
    ry += 25

# Chorus
ch_x, ch_y, ch_w, ch_h = 625, 316, 185, 160
draw_node(ch_x, ch_y, ch_w, ch_h, "Chorus", SIGNAL, [
    ("delay", "12.0 ms"),
    ("depth", "4.0 ms"),
    ("rate", "0.85 Hz"),
    ("mix", "0.32"),
], badge="FX")

# Reverb
rv_x, rv_y, rv_w, rv_h = 860, 316, 185, 160
draw_node(rv_x, rv_y, rv_w, rv_h, "Reverb", SIGNAL, [
    ("size", "0.78"),
    ("decay", "3.40 s"),
    ("damping", "0.42"),
    ("mix", "0.38"),
], badge="FX")

# Audio Out
ao_x, ao_y, ao_w, ao_h = 1090, 352, 84, 96
rrect((ao_x, ao_y, ao_x + ao_w, ao_y + ao_h), 12, GROUND, outline=GREEN, width=2)
draw.text((ao_x + 11, ao_y + 22), "Audio", font=f_node, fill=INK)
draw.text((ao_x + 22, ao_y + 42), "Out", font=f_node, fill=INK)
draw.text((ao_x + 16, ao_y + 66), "48 kHz", font=f_mono_sm, fill=GREEN)

# Cables
cable_h(mn_x + mn_w, mn_y + 56, sm_x, sm_y + 92, GREEN, width=3)
cable_h(ns_x + ns_w, ns_y + 66, sm_x, sm_y + 112, GREEN, width=3)
cable_v(lfo_x + lfo_w // 2, lfo_y + lfo_h, sm_x + sm_w // 2, sm_y, CYAN, width=2)
cable_h(sm_x + sm_w, sm_y + 116, ch_x, ch_y + 72, EMBER, width=3)
cable_h(ch_x + ch_w, ch_y + 72, rv_x, rv_y + 72, SIGNAL, width=3)
cable_h(rv_x + rv_w, rv_y + 72, ao_x, ao_y + 48, GREEN, width=3)

# Footer bar
draw.line((48, H - 56, W - 48, H - 56), fill=SURF2, width=1)
draw.text((48, H - 40), "infinitedevices.org", font=f_badge, fill=INK3)
draw.text((W - 360, H - 40), "ZERO CODE  |  POLYPHONIC  |  REAL-TIME", font=f_badge, fill=INK3)

out_path = os.path.join(REPO_ROOT, "website", "assets", "blog_turn-any-sound-into-a-playable-synth-with-sampler.png")
img.convert("RGB").save(out_path, "PNG", optimize=True)
print("Saved", out_path)
