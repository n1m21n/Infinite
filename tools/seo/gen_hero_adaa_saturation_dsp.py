#!/usr/bin/env python3
"""Generate 1200x675 hero DSP diagram for ADAA waveshaping & multi-stage saturation post."""
import math
import os
from PIL import Image, ImageDraw, ImageFont

W, H = 1200, 675
OUT = os.path.join(
    os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
    "website",
    "assets",
    "blog_adaa-waveshaping-and-multi-stage-saturation-dsp.png",
)

# Brand midnight palette (docs/brand/brand.json)
GROUND = "#151930"
DEEP = "#0D1020"
SURF1 = "#20263F"
SURF2 = "#2A3052"
LINE = "#343B5E"
DOT = "#232A4A"
INK = "#EEF1FA"
INK2 = "#A3AACB"
SIGNAL_HI = "#A7B1FF"
SIGNAL_LO = "#4A54D6"
EMBER = "#FF6B35"


def load_font(size, bold=False, mono=False):
    if mono:
        candidates = [
            "/System/Library/Fonts/SFNSMono.ttf",
            "/System/Library/Fonts/Menlo.ttc",
            "/Library/Fonts/JetBrainsMono-Regular.ttf",
        ]
    elif bold:
        candidates = [
            "/System/Library/Fonts/Supplemental/Inter-Bold.ttf",
            "/System/Library/Fonts/SFNS.ttf",
            "/System/Library/Fonts/HelveticaNeue.ttc",
        ]
    else:
        candidates = [
            "/System/Library/Fonts/Supplemental/Inter-Regular.ttf",
            "/System/Library/Fonts/SFNS.ttf",
            "/System/Library/Fonts/HelveticaNeue.ttc",
        ]
    for path in candidates:
        if os.path.exists(path):
            try:
                return ImageFont.truetype(path, size)
            except Exception:
                pass
    return ImageFont.load_default()


def draw_dot_grid(draw):
    for y in range(24, H, 28):
        for x in range(24, W, 28):
            draw.ellipse((x - 1, y - 1, x + 1, y + 1), fill=DOT)


def rrect(draw, box, r=10, fill=SURF1, outline=LINE, width=2):
    draw.rounded_rectangle(box, radius=r, fill=fill, outline=outline, width=width)


def arrow(draw, x1, y1, x2, y2, color=SIGNAL_HI, width=2):
    draw.line((x1, y1, x2, y2), fill=color, width=width)
    ang = math.atan2(y2 - y1, x2 - x1)
    ah = 7
    p1 = (x2 - ah * math.cos(ang - 0.45), y2 - ah * math.sin(ang - 0.45))
    p2 = (x2 - ah * math.cos(ang + 0.45), y2 - ah * math.sin(ang + 0.45))
    draw.polygon([(x2, y2), p1, p2], fill=color)


def tube_curve(u):
    b = 0.2
    tb = math.tanh(b)
    sb = 1.0 - tb * tb
    return (math.tanh(u + b) - tb) / sb


def main():
    img = Image.new("RGB", (W, H), GROUND)
    draw = ImageDraw.Draw(img)
    draw_dot_grid(draw)

    f_title = load_font(32, bold=True)
    f_sub = load_font(16)
    f_pill = load_font(12, bold=True, mono=True)
    f_box_t = load_font(15, bold=True)
    f_box_s = load_font(12, mono=True)
    f_small = load_font(12)
    f_mono = load_font(11, mono=True)

    # Header pill + title
    rrect(draw, (48, 36, 212, 64), r=14, fill=SURF2, outline=SIGNAL_LO, width=1)
    draw.text((62, 43), "PRODUCT  AUDIO DSP", font=f_pill, fill=SIGNAL_HI)
    draw.text((48, 78), "ADAA waveshaping & multi-stage saturation", font=f_title, fill=INK)
    draw.text(
        (48, 120),
        "8x minimum-phase oversampling, closed-form antiderivatives, and 5 routing topologies",
        font=f_sub,
        fill=INK2,
    )

    py0, py1 = 168, 594

    # ----------------------------------------------------------------- Panel 1
    p1 = (48, py0, 404, py1)
    rrect(draw, p1, r=12, fill=SURF1, outline=LINE, width=2)
    draw.text((68, py0 + 18), "1. First-Order ADAA Core", font=f_box_t, fill=INK)
    draw.text((68, py0 + 40), "double-precision (F(x) - F(prevX)) / dx", font=f_box_s, fill=INK2)

    # Curve plot box
    gx0, gy0, gx1, gy1 = 68, py0 + 70, 384, py0 + 258
    rrect(draw, (gx0, gy0, gx1, gy1), r=8, fill=DEEP, outline=LINE, width=1)
    cx = (gx0 + gx1) // 2
    cy = (gy0 + gy1) // 2
    draw.line((gx0 + 12, cy, gx1 - 12, cy), fill=LINE, width=1)
    draw.line((cx, gy0 + 12, cx, gy1 - 12), fill=LINE, width=1)

    pts = []
    for i in range(121):
        t = -1.0 + 2.0 * (i / 120.0)
        u = t * 2.6
        val = tube_curve(u)
        val_norm = max(-1.05, min(1.05, val / 1.4))
        px = gx0 + 18 + (gx1 - gx0 - 36) * (i / 120.0)
        py = cy - val_norm * ((gy1 - gy0 - 36) * 0.45)
        pts.append((px, py))
    draw.line(pts, fill=SIGNAL_HI, width=3)

    # Highlight two sample points (prevX, x) and secant
    idx_a, idx_b = 76, 98
    ax, ay = pts[idx_a]
    bx, by = pts[idx_b]
    draw.line((ax, ay, bx, by), fill=EMBER, width=2)
    draw.ellipse((ax - 4, ay - 4, ax + 4, ay + 4), fill=EMBER)
    draw.ellipse((bx - 4, by - 4, bx + 4, by + 4), fill=EMBER)
    draw.text((gx0 + 14, gy0 + 12), "f(x) unit slope: f'(0) = 1", font=f_mono, fill=INK2)
    draw.text((gx0 + 14, gy1 - 24), "|dx| < 1e-5 -> midpoint fallback", font=f_mono, fill=EMBER)

    # Six curves chips
    draw.text((68, py0 + 274), "6 closed-form antiderivatives (0..36 dB):", font=f_small, fill=INK2)
    curves = ["tube", "tape", "diode", "fold", "rectify", "crush"]
    for i, name in enumerate(curves):
        col = i % 3
        row = i // 3
        bx0 = 68 + col * 106
        by0 = py0 + 300 + row * 38
        rrect(draw, (bx0, by0, bx0 + 96, by0 + 28), r=6, fill=SURF2, outline=SIGNAL_LO, width=1)
        draw.text((bx0 + 14, by0 + 7), name, font=f_mono, fill=INK)

    rrect(draw, (68, py0 + 382, 384, py1 - 16), r=8, fill=DEEP, outline=LINE, width=1)
    draw.text((80, py0 + 391), "c != prevCurve -> recompute prevF", font=f_mono, fill=SIGNAL_HI)

    # ----------------------------------------------------------------- Panel 2
    p2 = (424, py0, 816, py1)
    rrect(draw, p2, r=12, fill=SURF1, outline=LINE, width=2)
    draw.text((444, py0 + 18), "2. 8x Oversampled Routing", font=f_box_t, fill=INK)
    draw.text((444, py0 + 40), "MinPhaseOversampler (120 dB stopband)", font=f_box_s, fill=INK2)

    # Up block
    rrect(draw, (444, py0 + 70, 796, py0 + 114), r=8, fill=DEEP, outline=SIGNAL_LO, width=1)
    draw.text((460, py0 + 84), "Up(8x)  polyphase elliptic allpass", font=f_box_s, fill=SIGNAL_HI)

    arrow(draw, 620, py0 + 114, 620, py0 + 132, SIGNAL_HI)

    # LR4 Crossover / Routing block
    rrect(draw, (444, py0 + 134, 796, py0 + 216), r=8, fill=SURF2, outline=LINE, width=1)
    draw.text((458, py0 + 144), "LR4 3-Band Split (250 Hz / 2.5 kHz)", font=f_box_s, fill=INK)
    draw.text((458, py0 + 166), "low + AP(2.5 kHz) | mid | high", font=f_mono, fill=INK2)
    draw.text((458, py0 + 186), "5 ms fade + ClearRoutingState() on switch", font=f_mono, fill=EMBER)

    arrow(draw, 504, py0 + 216, 504, py0 + 236, SIGNAL_HI)
    arrow(draw, 620, py0 + 216, 620, py0 + 236, SIGNAL_HI)
    arrow(draw, 736, py0 + 216, 736, py0 + 236, SIGNAL_HI)

    # 3 ADAA Stages
    for idx, sx in enumerate([444, 566, 688]):
        rrect(draw, (sx, py0 + 238, sx + 108, py0 + 294), r=8, fill=DEEP, outline=SIGNAL_HI, width=1)
        draw.text((sx + 16, py0 + 248), f"Stage {idx + 1}", font=f_box_s, fill=INK)
        draw.text((sx + 16, py0 + 268), "ADAA x8", font=f_mono, fill=SIGNAL_HI)

    arrow(draw, 620, py0 + 294, 620, py0 + 314, SIGNAL_HI)

    # Down + DC blocker
    rrect(draw, (444, py0 + 312, 796, py0 + 354), r=8, fill=DEEP, outline=SIGNAL_LO, width=1)
    draw.text((460, py0 + 325), "Down(8x)  ->  DcBlocker  ->  Output Gain", font=f_box_s, fill=SIGNAL_HI)

    # Feedback loop box
    rrect(draw, (444, py0 + 366, 796, py1 - 12), r=8, fill=DEEP, outline=EMBER, width=1)
    draw.text((458, py0 + 375), "Feedback loop: 1 ms delay + 3 kHz LP", font=f_mono, fill=EMBER)
    draw.text((458, py0 + 394), "gain = clamp(fb, 0..0.95) / prod(stageDrive)", font=f_mono, fill=INK2)

    # ----------------------------------------------------------------- Panel 3
    p3 = (836, py0, 1152, py1)
    rrect(draw, p3, r=12, fill=SURF1, outline=LINE, width=2)
    draw.text((856, py0 + 18), "3. Phase-Matched Dry", font=f_box_t, fill=INK)
    draw.text((856, py0 + 40), "ProcessDry() prevents comb filtering", font=f_box_s, fill=INK2)

    rrect(draw, (856, py0 + 74, 1132, py0 + 124), r=8, fill=DEEP, outline=LINE, width=1)
    draw.text((872, py0 + 84), "Dry Input (no DcBlocker)", font=f_box_s, fill=INK)
    draw.text((872, py0 + 102), "DC preserved at mix = 0", font=f_mono, fill=INK2)

    arrow(draw, 994, py0 + 124, 994, py0 + 148, SIGNAL_HI)

    rrect(draw, (856, py0 + 150, 1132, py0 + 214), r=8, fill=DEEP, outline=SIGNAL_LO, width=1)
    draw.text((872, py0 + 162), "mDryOversampler", font=f_box_s, fill=SIGNAL_HI)
    draw.text((872, py0 + 184), "Up(8x) -> Down(8x)  (5-6 smp)", font=f_mono, fill=INK2)

    arrow(draw, 994, py0 + 214, 994, py0 + 238, SIGNAL_HI)

    rrect(draw, (856, py0 + 240, 1132, py0 + 306), r=8, fill=SURF2, outline=LINE, width=1)
    draw.text((872, py0 + 252), "3-Band Allpass Match", font=f_box_s, fill=INK)
    draw.text((872, py0 + 274), "AP(250 Hz) -> AP(2.5 kHz)", font=f_mono, fill=INK2)

    arrow(draw, 994, py0 + 306, 994, py0 + 332, EMBER)

    rrect(draw, (856, py0 + 334, 1132, py1 - 16), r=8, fill=DEEP, outline=EMBER, width=1)
    draw.text((872, py0 + 348), "Wet / Dry Sum (mix)", font=f_box_t, fill=EMBER)
    draw.text((872, py0 + 372), "Phase-aligned across 20 Hz-20 kHz", font=f_mono, fill=INK)
    draw.text((872, py0 + 392), "Zero comb filtering at any blend", font=f_mono, fill=INK2)

    # Footer
    draw.text(
        (48, 622),
        "src/audio/dsp/SaturatorKernel.h   |   src/audio/DspMath.h   |   src/audio/dsp/MinPhaseOversampler.h",
        font=f_mono,
        fill=INK2,
    )
    draw.text((1026, 622), "infinitedevices.org", font=f_mono, fill=SIGNAL_HI)

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    img.save(OUT, "PNG", optimize=True)
    print(f"Wrote {OUT} ({W}x{H})")


if __name__ == "__main__":
    main()
