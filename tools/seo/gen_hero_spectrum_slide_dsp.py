#!/usr/bin/env python3
"""Generate the technical hero diagram for the Optimal Transport Spectral Morphing blog post.
Outputs a crisp 1200x675 brand-compliant image to
website/assets/blog_optimal-transport-spectral-morphing-phase-vocoder-dsp.png.
"""
import math
import os
from PIL import Image, ImageDraw, ImageFont

W, H = 1200, 675
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT_PATH = os.path.join(
    REPO_ROOT,
    "website",
    "assets",
    "blog_optimal-transport-spectral-morphing-phase-vocoder-dsp.png",
)
FONT_DIR = os.path.join(REPO_ROOT, "art", "brand", "fonts")

# Brand Midnight tokens (docs/brand/BRAND.md)
DEEP = (13, 16, 32, 255)       # #0D1020
GROUND = (21, 25, 48, 255)     # #151930
SURFACE1 = (32, 38, 63, 255)   # #20263F
SURFACE2 = (42, 48, 82, 255)   # #2A3052
LINE = (52, 59, 94, 255)       # #343B5E
INK = (238, 241, 250, 255)     # #EEF1FA
INK2 = (163, 170, 203, 255)    # #A3AACB
INK3 = (136, 144, 177, 255)    # #8890B1
SIGNAL = (167, 177, 255, 255)  # #A7B1FF
EMBER = (255, 107, 53, 255)    # #FF6B35
TEAL = (94, 224, 192, 255)     # #5EE0C0

img = Image.new("RGBA", (W, H), DEEP)
draw = ImageDraw.Draw(img)

try:
    f_title = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-SemiBold.ttf"), 26)
    f_sub = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-Medium.ttf"), 13)
    f_badge = ImageFont.truetype(os.path.join(FONT_DIR, "GeistMono-Medium.ttf"), 11)
    f_hdr = ImageFont.truetype(os.path.join(FONT_DIR, "Geist-SemiBold.ttf"), 12)
    f_mono = ImageFont.truetype(os.path.join(FONT_DIR, "GeistMono-Medium.ttf"), 11)
    f_mono_sm = ImageFont.truetype(os.path.join(FONT_DIR, "GeistMono-Medium.ttf"), 10)
except Exception:
    f_title = f_sub = f_badge = f_hdr = f_mono = f_mono_sm = ImageFont.load_default()

# Subtle dot grid
for gx in range(24, W - 24, 28):
    for gy in range(24, H - 24, 28):
        draw.ellipse([gx - 1, gy - 1, gx + 1, gy + 1], fill=(35, 42, 74, 180))

# Outer frame
draw.rounded_rectangle([20, 20, W - 20, H - 20], radius=16, outline=SURFACE2, width=1)

# Header badges
draw.rounded_rectangle([45, 38, 365, 64], radius=6, fill=SURFACE1, outline=LINE, width=1)
draw.text((58, 44), "INFINITE  //  SPECTRUM SLIDE DSP", font=f_badge, fill=SIGNAL)

draw.rounded_rectangle([W - 365, 38, W - 45, 64], radius=6, fill=SURFACE1, outline=LINE, width=1)
draw.text((W - 350, 44), "1-D WASSERSTEIN OPTIMAL TRANSPORT", font=f_badge, fill=INK)

# Title & subtitle
draw.text((45, 78), "Optimal Transport Spectral Morphing in a Phase Vocoder", font=f_title, fill=INK)
draw.text(
    (45, 114),
    "4096-quantile CDF transport (Q_s = (1-s) Q_A + s Q_B), identity phase locking, and stereo-linked mid-to-channel synthesis",
    font=f_sub,
    fill=INK2,
)
draw.line([(45, 140), (W - 45, 140)], fill=SURFACE2, width=1)

# ---------------------------------------------------------------------------
# Panel 1 (Left): Linear Cross-fade vs 1-D Wasserstein Transport
# ---------------------------------------------------------------------------
lx1, ly1, lx2, ly2 = 45, 156, 585, H - 36
draw.rounded_rectangle([lx1, ly1, lx2, ly2], radius=12, fill=GROUND, outline=SURFACE2, width=1)
draw.text((lx1 + 18, ly1 + 14), "1. QUANTILE TRANSPORT VS LINEAR CROSS-FADE", font=f_hdr, fill=EMBER)

# Top sub-box: Linear cross-fade (two half-height peaks)
b1x1, b1y1, b1x2, b1y2 = lx1 + 16, ly1 + 40, lx2 - 16, ly1 + 195
draw.rounded_rectangle([b1x1, b1y1, b1x2, b1y2], radius=8, fill=DEEP, outline=LINE, width=1)
draw.text((b1x1 + 12, b1y1 + 8), "LINEAR CROSS-FADE (s = 0.5): TWO HALF-LEVEL PEAKS", font=f_mono_sm, fill=INK3)

base_y1 = b1y2 - 28
draw.line([(b1x1 + 20, base_y1), (b1x2 - 20, base_y1)], fill=LINE, width=1)

def gauss(x, mu, sig):
    return math.exp(-0.5 * ((x - mu) / sig) ** 2)

pts_a, pts_b, pts_lin = [], [], []
span_x = b1x2 - b1x1 - 40
for i in range(180):
    t = i / 179.0
    x = b1x1 + 20 + t * span_x
    va = gauss(t, 0.28, 0.045)
    vb = gauss(t, 0.72, 0.045)
    vl = 0.5 * va + 0.5 * vb
    pts_a.append((x, base_y1 - va * 82))
    pts_b.append((x, base_y1 - vb * 82))
    pts_lin.append((x, base_y1 - vl * 82))

draw.line(pts_a, fill=(167, 177, 255, 110), width=2)
draw.line(pts_b, fill=(94, 224, 192, 110), width=2)
draw.line(pts_lin, fill=INK2, width=3)
draw.text((b1x1 + 20 + int(0.28 * span_x) - 22, base_y1 + 6), "440 Hz", font=f_mono_sm, fill=SIGNAL)
draw.text((b1x1 + 20 + int(0.72 * span_x) - 22, base_y1 + 6), "880 Hz", font=f_mono_sm, fill=TEAL)

# Bottom sub-box: Optimal transport (peak slides to 660 Hz)
b2x1, b2y1, b2x2, b2y2 = lx1 + 16, ly1 + 210, lx2 - 16, ly2 - 16
draw.rounded_rectangle([b2x1, b2y1, b2x2, b2y2], radius=8, fill=DEEP, outline=LINE, width=1)
draw.text((b2x1 + 12, b2y1 + 8), "1-D WASSERSTEIN BARYCENTER (s = 0.5): PEAK SLIDES TO 660 Hz", font=f_mono_sm, fill=EMBER)

base_y2 = b2y2 - 56
draw.line([(b2x1 + 20, base_y2), (b2x2 - 20, base_y2)], fill=LINE, width=1)

pts_a2, pts_b2, pts_ot = [], [], []
for i in range(180):
    t = i / 179.0
    x = b2x1 + 20 + t * span_x
    va = gauss(t, 0.28, 0.045)
    vb = gauss(t, 0.72, 0.045)
    vot = gauss(t, 0.50, 0.045)
    pts_a2.append((x, base_y2 - va * 110))
    pts_b2.append((x, base_y2 - vb * 110))
    pts_ot.append((x, base_y2 - vot * 110))

draw.line(pts_a2, fill=(167, 177, 255, 95), width=2)
draw.line(pts_b2, fill=(94, 224, 192, 95), width=2)
draw.line(pts_ot, fill=EMBER, width=3)

# Transport arrows
ax_a = b2x1 + 20 + int(0.28 * span_x)
ax_m = b2x1 + 20 + int(0.50 * span_x)
ax_b = b2x1 + 20 + int(0.72 * span_x)
ay_arr = base_y2 - 64
draw.line([(ax_a + 18, ay_arr), (ax_m - 18, ay_arr)], fill=SIGNAL, width=2)
draw.polygon([(ax_m - 18, ay_arr - 4), (ax_m - 10, ay_arr), (ax_m - 18, ay_arr + 4)], fill=SIGNAL)
draw.line([(ax_b - 18, ay_arr), (ax_m + 18, ay_arr)], fill=TEAL, width=2)
draw.polygon([(ax_m + 18, ay_arr - 4), (ax_m + 10, ay_arr), (ax_m + 18, ay_arr + 4)], fill=TEAL)

draw.text((ax_a - 22, base_y2 + 6), "440 Hz", font=f_mono_sm, fill=SIGNAL)
draw.text((ax_m - 24, base_y2 + 6), "660 Hz", font=f_mono_sm, fill=EMBER)
draw.text((ax_b - 22, base_y2 + 6), "880 Hz", font=f_mono_sm, fill=TEAL)

draw.text((b2x1 + 16, b2y2 - 26), "Q_s(u) = (1 - s) * Q_A(u) + s * Q_B(u)   |   kQuantiles = 4096", font=f_mono, fill=INK2)

# ---------------------------------------------------------------------------
# Panel 2 (Right): Stereo-Linked STFT Pipeline & Phase Locking
# ---------------------------------------------------------------------------
rx1, ry1, rx2, ry2 = 605, 156, W - 45, H - 36
draw.rounded_rectangle([rx1, ry1, rx2, ry2], radius=12, fill=GROUND, outline=SURFACE2, width=1)
draw.text((rx1 + 18, ry1 + 14), "2. STEREO-LINKED PHASE VOCODER PIPELINE", font=f_hdr, fill=SIGNAL)

stages = [
    ("STAGE 1 // DUAL STFT ANALYSIS (N=2048, HOP=512)",
     "Hann window, 75% overlap, latency = 2048 samples (42.7 ms @ 48 kHz)",
     "Compute mag[k], phase[k], inst[k], and normalised energy cdf[k]",
     SIGNAL),
    ("STAGE 2 // MID-SPECTRUM QUANTILE TRANSPORT",
     "Average L/R complex spectra into mid mA, mB (prevents L/R drift)",
     "Walk kQuantiles = 4096 energy levels -> deposit mHist[j], mInstNum[j]",
     EMBER),
    ("STAGE 3 // IDENTITY PHASE LOCKING (VALLEY-TO-VALLEY)",
     "Detect up to 256 spectral peaks above maxMag * 0.003f",
     "Advance peak phase via hopAdv * mOutInst[p]; lock skirt to phaseSrc",
     TEAL),
    ("STAGE 4 // STEREO IMAGE & OLA SYNTHESIS",
     "Scale each channel by L/R-to-mid ratio, offset by (chPhase - midPhase)",
     "Inverse FFT -> Hann OLA ring (kOlaSize = 4096, norm = 1 / (N * 1.5))",
     SIGNAL),
]

sy = ry1 + 42
box_h = 98
gap = 12
for idx, (st_title, line1, line2, accent) in enumerate(stages):
    bx1, by1, bx2, by2 = rx1 + 16, sy + idx * (box_h + gap), rx2 - 16, sy + idx * (box_h + gap) + box_h
    draw.rounded_rectangle([bx1, by1, bx2, by2], radius=8, fill=DEEP, outline=LINE, width=1)
    draw.rectangle([bx1, by1 + 10, bx1 + 4, by2 - 10], fill=accent)
    draw.text((bx1 + 14, by1 + 10), st_title, font=f_hdr, fill=accent)
    draw.text((bx1 + 14, by1 + 36), line1, font=f_mono_sm, fill=INK)
    draw.text((bx1 + 14, by1 + 58), line2, font=f_mono_sm, fill=INK2)
    if idx < len(stages) - 1:
        mx = (bx1 + bx2) // 2
        draw.line([(mx, by2), (mx, by2 + gap)], fill=LINE, width=2)
        draw.polygon([(mx - 4, by2 + gap - 5), (mx + 4, by2 + gap - 5), (mx, by2 + gap)], fill=SIGNAL)

os.makedirs(os.path.dirname(OUT_PATH), exist_ok=True)
img.save(OUT_PATH, "PNG")
print("Wrote", OUT_PATH)
