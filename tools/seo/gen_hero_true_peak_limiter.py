#!/usr/bin/env python3
"""Generate 1200x675 hero DSP diagram for zero-overshoot true-peak limiter post."""
import math
import os
from PIL import Image, ImageDraw, ImageFont

W, H = 1200, 675
OUT = os.path.join(
    os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
    "website",
    "assets",
    "blog_zero-overshoot-true-peak-limiter-lookahead-dsp.png",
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
EMBER_DARK = "#D9430E"


def load_font(size, bold=False, mono=False):
    candidates = []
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
    ah = 8
    p1 = (x2 - ah * math.cos(ang - 0.45), y2 - ah * math.sin(ang - 0.45))
    p2 = (x2 - ah * math.cos(ang + 0.45), y2 - ah * math.sin(ang + 0.45))
    draw.polygon([(x2, y2), p1, p2], fill=color)


def main():
    img = Image.new("RGB", (W, H), GROUND)
    draw = ImageDraw.Draw(img)
    draw_dot_grid(draw)

    f_title = load_font(34, bold=True)
    f_sub = load_font(17)
    f_pill = load_font(13, bold=True, mono=True)
    f_box_t = load_font(15, bold=True)
    f_box_s = load_font(13, mono=True)
    f_small = load_font(13)
    f_mono = load_font(13, mono=True)

    # Header
    rrect(draw, (48, 36, 158, 64), r=6, fill=SURF2, outline=SIGNAL_LO, width=1)
    draw.text((64, 42), "AUDIO DSP", font=f_pill, fill=SIGNAL_HI)
    draw.text((48, 76), "Zero-overshoot true-peak limiting", font=f_title, fill=INK)
    draw.text(
        (48, 120),
        "4x Kaiser-sinc inter-sample detector  |  1.5 ms hold + box-averaged ramp  |  PDC-aligned delay",
        font=f_sub,
        fill=INK2,
    )

    # Top panel: Block diagram
    rrect(draw, (48, 162, W - 48, 366), r=14, fill=DEEP, outline=LINE, width=2)
    draw.text((68, 176), "GAIN & DELAY TOPOLOGY (PeakLimiter)", font=f_pill, fill=INK2)

    # Upper chain (detector + gain computer)
    boxes_top = [
        (68, 208, 176, 268, "Input x[n]", "8-ch linked"),
        (206, 208, 372, 268, "4x Kaiser Sinc", "16-tap, 3 phases"),
        (402, 208, 560, 268, "Target Gain", "t[k] = min(1, C/L)"),
        (590, 208, 738, 268, "Hold Min (W)", "73 smp @ 48k"),
        (768, 208, 922, 268, "1-Pole Release", "instant attack"),
        (952, 208, 1128, 268, "Box Mean (W)", "double sum -> g[n]"),
    ]
    for i, (x1, y1, x2, y2, title, sub) in enumerate(boxes_top):
        is_hi = i in (1, 5)
        rrect(
            draw,
            (x1, y1, x2, y2),
            r=8,
            fill=SURF1,
            outline=SIGNAL_HI if is_hi else LINE,
            width=2 if is_hi else 1,
        )
        draw.text((x1 + 12, y1 + 11), title, font=f_box_t, fill=INK)
        draw.text((x1 + 12, y1 + 35), sub, font=f_box_s, fill=SIGNAL_HI if is_hi else INK2)
        if i < len(boxes_top) - 1:
            nx1 = boxes_top[i + 1][0]
            arrow(draw, x2 + 2, 238, nx1 - 4, 238, SIGNAL_HI)

    # Lower audio delay branch
    rrect(draw, (206, 294, 626, 348), r=8, fill=SURF1, outline=LINE, width=1)
    draw.text((220, 303), "Audio Delay Line", font=f_box_t, fill=INK)
    draw.text((220, 325), "D = (W - 1) + 8 = 80 samples (1.67 ms @ 48 kHz)", font=f_box_s, fill=INK2)

    # Multiplier & Output
    rrect(draw, (952, 294, 1028, 348), r=8, fill=SURF2, outline=EMBER, width=2)
    draw.text((974, 309), "x g[n]", font=f_box_t, fill=EMBER)
    rrect(draw, (1054, 294, 1128, 348), r=8, fill=SURF1, outline=SIGNAL_HI, width=2)
    draw.text((1066, 304), "Out", font=f_box_t, fill=INK)
    draw.text((1066, 326), "<= C", font=f_box_s, fill=SIGNAL_HI)

    # Branch lines
    draw.line((122, 268, 122, 321), fill=INK2, width=2)
    arrow(draw, 122, 321, 202, 321, INK2)
    arrow(draw, 626, 321, 948, 321, INK2)
    draw.line((1040, 268, 1040, 282), fill=SIGNAL_HI, width=2)
    draw.line((1040, 282, 990, 282), fill=SIGNAL_HI, width=2)
    arrow(draw, 990, 282, 990, 291, SIGNAL_HI)
    arrow(draw, 1028, 321, 1050, 321, EMBER)

    # Bottom panels: Left = 4x True-Peak interpolation, Right = Box ramp vs 1-pole overshoot
    # Left panel
    rrect(draw, (48, 386, 588, 616), r=14, fill=DEEP, outline=LINE, width=2)
    draw.text((68, 400), "4X KAISER SINC INTER-SAMPLE DETECTION", font=f_pill, fill=INK2)

    # Plot area left
    lx0, ly0, lx1, ly1 = 76, 434, 560, 586
    cy = 532
    # Ceiling line
    ceil_y = 468
    draw.line((lx0, ceil_y, lx1, ceil_y), fill=EMBER, width=2)
    draw.text((lx1 - 115, ceil_y - 18), "ceiling (0 dB)", font=f_mono, fill=EMBER)
    draw.line((lx0, cy, lx1, cy), fill=LINE, width=1)

    # Continuous inter-sample curve peaking between samples
    pts = []
    for px in range(lx0, lx1 + 1, 2):
        t = (px - lx0) / (lx1 - lx0)
        # Sinc-like burst peaking between integer samples at t=0.52
        env = math.exp(-((t - 0.52) / 0.14) ** 2)
        val = env * math.cos(2 * math.pi * (t - 0.52) * 3.1)
        py = cy - val * 86
        pts.append((px, py))
    draw.line(pts, fill=SIGNAL_HI, width=3)

    # Sample dots at coarse grid (miss the peak) and 4x phase ticks near peak
    sample_xs = [lx0 + int(i * (lx1 - lx0) / 10) for i in range(11)]
    for sx in sample_xs:
        t = (sx - lx0) / (lx1 - lx0)
        env = math.exp(-((t - 0.52) / 0.14) ** 2)
        val = env * math.cos(2 * math.pi * (t - 0.52) * 3.1)
        sy = cy - val * 86
        draw.ellipse((sx - 5, sy - 5, sx + 5, sy + 5), fill=INK, outline=DEEP, width=1)

    # Highlight inter-sample peak
    pk_x = lx0 + int(0.52 * (lx1 - lx0))
    pk_y = cy - 86
    draw.ellipse((pk_x - 7, pk_y - 7, pk_x + 7, pk_y + 7), fill=EMBER, outline=INK, width=2)
    draw.text((pk_x + 12, pk_y - 8), "inter-sample peak", font=f_mono, fill=EMBER)
    draw.text((76, 590), "White dots: 1x samples  |  Ember: 1/4, 1/2, 3/4 phase peak", font=f_small, fill=INK2)

    # Right panel: Box ramp vs 1-pole
    rrect(draw, (612, 386, W - 48, 616), r=14, fill=DEEP, outline=LINE, width=2)
    draw.text((632, 400), "LOOKAHEAD ATTACK: BOX RAMP VS 1-POLE", font=f_pill, fill=INK2)

    rx0, ry0, rx1, ry1 = 640, 434, W - 76, 586
    # Axes
    draw.line((rx0, ry0 + 18, rx1, ry0 + 18), fill=LINE, width=1)  # 0 dB gain
    draw.line((rx0, ry1 - 14, rx1, ry1 - 14), fill=LINE, width=1)  # target gain
    draw.text((rx0, ry0), "0 dB gain", font=f_mono, fill=INK2)
    draw.text((rx0, ry1 - 32), "-6 dB target", font=f_mono, fill=INK2)

    # Peak arrival vertical marker
    arr_x = rx0 + int(0.48 * (rx1 - rx0))
    start_x = rx0 + int(0.16 * (rx1 - rx0))
    draw.line((arr_x, ry0 + 12, arr_x, ry1 - 8), fill=EMBER, width=2)
    draw.text((arr_x + 8, ry0 + 16), "peak arrives", font=f_mono, fill=EMBER)

    y_top = ry0 + 18
    y_bot = ry1 - 14

    # Naive 1-pole curve (reaches only 63.2% at arr_x -> +2.7 dB overshoot)
    pole_pts = []
    for px in range(rx0, rx1 + 1, 3):
        if px < start_x:
            py = y_top
        else:
            u = (px - start_x) / max(1, arr_x - start_x)
            frac = 1.0 - math.exp(-u)
            py = y_top + frac * (y_bot - y_top)
        pole_pts.append((px, py))
    # Draw dashed-ish / dim ember for naive 1-pole
    for i in range(0, len(pole_pts) - 1, 2):
        draw.line((pole_pts[i], pole_pts[i + 1]), fill=EMBER_DARK, width=3)

    # Box-averaged straight ramp (reaches 100% exactly at arr_x)
    ramp_pts = [
        (rx0, y_top),
        (start_x, y_top),
        (arr_x, y_bot),
        (rx1, y_bot),
    ]
    draw.line(ramp_pts, fill=SIGNAL_HI, width=4)

    # Annotate 63% miss vs 100% hit
    miss_y = y_top + 0.632 * (y_bot - y_top)
    draw.ellipse((arr_x - 5, miss_y - 5, arr_x + 5, miss_y + 5), fill=EMBER)
    draw.text((arr_x + 8, miss_y - 8), "1-pole: 63% (+2.7 dB leak)", font=f_mono, fill=EMBER)
    draw.ellipse((arr_x - 6, y_bot - 6, arr_x + 6, y_bot + 6), fill=SIGNAL_HI)
    draw.text((arr_x + 10, y_bot - 18), "Box ramp: 100% (0 dB overshoot)", font=f_mono, fill=SIGNAL_HI)
    draw.text((640, 590), "Linear attack across W = 1.5 ms window", font=f_small, fill=INK2)

    # Footer
    draw.text(
        (48, H - 38),
        "Infinite  |  infinitedevices.org  |  LimiterKernel + PeakLimiter (zero allocations on audio thread)",
        font=f_mono,
        fill=INK2,
    )

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    img.save(OUT, "PNG", optimize=True)
    print(f"Wrote {OUT} ({W}x{H})")


if __name__ == "__main__":
    main()
