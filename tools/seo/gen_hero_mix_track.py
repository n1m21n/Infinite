#!/usr/bin/env python3
"""Generates the 1200x675 hero diagram for mix-a-track-with-eq-dynamics-and-reverb-in-infinite.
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
f_title = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-SemiBold.ttf"), 25)
f_sub = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-Medium.ttf"), 14)
f_badge = ImageFont.truetype(os.path.join(FONT_DIR, "GeistMono-Medium.ttf"), 11)
f_node = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-SemiBold.ttf"), 14)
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
    rrect((x, y, x + w, y + 32), 12, SURF1, outline=SURF3, width=1)
    draw.rectangle((x + 1, y + 20, x + w - 1, y + 32), fill=SURF1)
    draw.ellipse((x + 12, y + 11, x + 20, y + 19), fill=accent)
    draw.text((x + 28, y + 8), title, font=f_node, fill=INK)
    if badge:
        bw = draw.textlength(badge, font=f_mono_sm) + 12
        rrect((x + w - bw - 10, y + 7, x + w - 10, y + 24), 5, SURF2, outline=SURF3)
        draw.text((x + w - bw - 4, y + 9), badge, font=f_mono_sm, fill=INK2)
    ry = y + 42
    for k, v in rows:
        draw.text((x + 12, ry), k, font=f_label, fill=INK3)
        vw = draw.textlength(v, font=f_mono_sm)
        draw.text((x + w - vw - 12, ry + 1), v, font=f_mono_sm, fill=INK2)
        ry += 20


# Subtle dot grid
for gx in range(32, W, 24):
    for gy in range(92, H - 32, 24):
        draw.ellipse((gx - 1, gy - 1, gx + 1, gy + 1), fill=DOT)

# Header
badge_txt = "MIXING GUIDE"
badge_w = int(draw.textlength(badge_txt, font=f_badge)) + 20
rrect((36, 28, 36 + badge_w, 52), 6, SURF1, outline=SURF3)
draw.text((46, 33), badge_txt, font=f_badge, fill=EMBER)
title_x = 36 + badge_w + 16
draw.text((title_x, 27), "Mix a track with EQ, Dynamics, and Reverb", font=f_title, fill=INK)
draw.text((title_x, 57), "Balance drums, bass, and synths in one modular signal chain", font=f_sub, fill=INK2)

# Column 1: Sources
draw_node(46, 118, 195, 108, "Drum Sequencer", EMBER, [
    ("tempo", "120 BPM"),
    ("swing", "12 %"),
    ("output", "stereo"),
], badge="SRC")

draw_node(46, 278, 195, 108, "Analog", EMBER, [
    ("role", "sub bass"),
    ("filter", "240 Hz"),
    ("drive", "0.25"),
], badge="SYNTH")

draw_node(46, 438, 195, 108, "Analog", EMBER, [
    ("role", "chord pad"),
    ("detune", "0.18"),
    ("cutoff", "2.4 kHz"),
], badge="SYNTH")

# Column 2: Track Shaping (Dynamics on Drums, EQ on Bass & Pad)
draw_node(300, 118, 200, 108, "Dynamics", SIGNAL, [
    ("ratio", "3.5:1"),
    ("attack", "18 ms"),
    ("GR", "-3.2 dB"),
], badge="TRACK")

draw_node(300, 278, 200, 108, "EQ", SIGNAL, [
    ("band 1", "HPF 30 Hz"),
    ("band 2", "+2 dB @ 90 Hz"),
    ("active", "2 / 5"),
], badge="SHAPE")

# EQ node on Pad with mini curve preview
draw_node(300, 438, 200, 148, "EQ", SIGNAL, [
    ("band 1", "HPF 180 Hz"),
    ("band 2", "-2.5 dB @ 650 Hz"),
], badge="SHAPE")
# Mini EQ curve box inside Pad EQ
rrect((312, 522, 488, 574), 8, DEEP, outline=SURF2)
draw.line((318, 548, 482, 548), fill=SURF2, width=1)
eq_pts = []
for i in range(40):
    t = i / 39.0
    px = 318 + t * 164
    hpf = -20.0 * math.exp(-t * 9.0)
    dip = -5.5 * math.exp(-((t - 0.52) / 0.14) ** 2)
    py = 546 - (hpf + dip)
    py = max(526, min(570, py))
    eq_pts.append((px, py))
draw.line(eq_pts, fill=SIGNAL, width=2)

# Column 3: Mixer + Reverb
draw_node(568, 128, 250, 290, "Mixer", CYAN, [
    ("channels", "4"),
    ("pan 3 / 4", "-0.20 / +0.20"),
], badge="BALANCE")

# Draw 4 faders + strip meters inside Mixer
fader_x0 = 592
fader_levels = [0.78, 0.72, 0.60, 0.45]
fader_names = ["1", "2", "3", "4"]
for idx in range(4):
    fx = fader_x0 + idx * 54
    # Strip meter
    rrect((fx, 224, fx + 8, 372), 3, DEEP, outline=SURF2)
    mh = int(140 * fader_levels[idx] * 0.85)
    rrect((fx + 1, 371 - mh, fx + 7, 371), 2, GREEN if idx < 3 else SIGNAL)
    # Fader track
    rrect((fx + 18, 224, fx + 24, 372), 3, SURF1)
    knob_y = int(366 - fader_levels[idx] * 130)
    rrect((fx + 13, knob_y - 6, fx + 29, knob_y + 6), 3, INK, outline=SURF3)
    draw.text((fx + 17, 382), fader_names[idx], font=f_mono_sm, fill=INK2)

# Reverb node below Mixer (Pad -> Reverb -> Mixer ch 4)
draw_node(568, 448, 250, 138, "Reverb", SIGNAL, [
    ("size", "0.50"),
    ("decay", "1.50 s"),
    ("predelay", "24 ms"),
    ("mix", "1.00 (send)"),
], badge="SPACE")

# Column 4: Master Bus (Dynamics Bus -> Limiter -> Audio Meter -> Audio Out)
draw_node(888, 118, 260, 120, "Dynamics (Bus)", SIGNAL, [
    ("style", "Bus  2.0:1"),
    ("sc hpf", "on (90 Hz)"),
    ("warm", "on"),
    ("GR", "-1.8 dB"),
], badge="GLUE")

draw_node(888, 262, 260, 120, "Limiter", EMBER, [
    ("threshold", "-1.0 dB"),
    ("release", "80 ms"),
    ("in / out", "+1.5 / 0.0 dB"),
    ("GR", "-0.6 dB"),
], badge="MASTER")

draw_node(888, 406, 260, 90, "Audio Meter", CYAN, [
    ("peak L / R", "-1.0 / -1.1 dB"),
], badge="CHECK")

draw_node(888, 520, 260, 68, "Audio Out", GREEN, [
    ("device", "stereo output"),
], badge="OUT")

# Cables
cable_h(241, 172, 300, 172, EMBER)
cable_h(241, 332, 300, 332, EMBER)
cable_h(241, 492, 300, 492, EMBER)

# Into Mixer channels
cable_h(500, 172, 568, 210, SIGNAL)
cable_h(500, 332, 568, 265, SIGNAL)
cable_h(500, 492, 568, 320, SIGNAL)

# Pad EQ also feeds Reverb -> Mixer ch 4 (routed cleanly through the gap)
cable_h(500, 512, 568, 512, CYAN)
ret_pts = [
    (818, 512), (846, 512), (846, 433), (540, 433), (540, 375), (568, 375)
]
draw.line(ret_pts, fill=CYAN, width=2, joint="curve")
draw.ellipse((814, 508, 822, 516), fill=CYAN)
draw.ellipse((564, 371, 572, 379), fill=CYAN)

# Mixer -> Master chain
cable_h(818, 240, 888, 178, CYAN)
cable_h(1018, 238, 1018, 262, SIGNAL)
cable_h(1018, 382, 1018, 406, EMBER)
cable_h(1018, 496, 1018, 520, GREEN)

# Footer caption
draw.text((46, 628), "infinitedevices.org  ·  modular audio, video & 3D on macOS, Windows & Linux", font=f_mono_sm, fill=INK3)

out_path = os.path.join(REPO_ROOT, "website", "assets", "blog_mix-a-track-with-eq-dynamics-and-reverb-in-infinite.png")
img.convert("RGB").save(out_path, "PNG", optimize=True)
print("Saved:", out_path)
