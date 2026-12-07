#!/usr/bin/env python3
"""Generate 1200x675 hero DSP diagram for band-limited wavetable synthesis post."""
import math
import os
from PIL import Image, ImageDraw, ImageFont

W, H = 1200, 675
OUT = os.path.join(
    os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))),
    "website",
    "assets",
    "blog_band-limited-wavetable-synthesis-mipmaps-phase-warping-dsp.png",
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
    ah = 8
    p1 = (x2 - ah * math.cos(ang - 0.45), y2 - ah * math.sin(ang - 0.45))
    p2 = (x2 - ah * math.cos(ang + 0.45), y2 - ah * math.sin(ang + 0.45))
    draw.polygon([(x2, y2), p1, p2], fill=color)


def bandlimited_saw(x01, max_h):
    val = 0.0
    for h in range(1, max_h + 1):
        val += (1.0 / h) * math.sin(2.0 * math.pi * h * x01)
    return val * 0.55


def main():
    img = Image.new("RGB", (W, H), GROUND)
    draw = ImageDraw.Draw(img)
    draw_dot_grid(draw)

    f_title = load_font(33, bold=True)
    f_sub = load_font(16)
    f_pill = load_font(12, bold=True, mono=True)
    f_box_t = load_font(15, bold=True)
    f_box_s = load_font(12, mono=True)
    f_small = load_font(13)
    f_mono = load_font(12, mono=True)

    # Header pill + title
    rrect(draw, (48, 36, 212, 64), r=14, fill=SURF2, outline=SIGNAL_LO, width=1)
    draw.text((62, 43), "PRODUCT  AUDIO DSP", font=f_pill, fill=SIGNAL_HI)
    draw.text((48, 78), "Band-limited wavetable synthesis", font=f_title, fill=INK)
    draw.text(
        (48, 122),
        "10-level spectral mipmaps, local phase-warp derivative probing, and breakpoint BLEP correction",
        font=f_sub,
        fill=INK2,
    )

    # Three main panels
    py0, py1 = 172, 578

    # Panel 1: Spectral Mipmap Pyramid
    p1 = (48, py0, 404, py1)
    rrect(draw, p1, r=12, fill=SURF1, outline=LINE, width=2)
    draw.text((68, py0 + 18), "1. Spectral Mipmap Pyramid", font=f_box_t, fill=INK)
    draw.text((68, py0 + 40), "64 tables x 8 frames x 10 mips (1024 smp)", font=f_box_s, fill=INK2)

    mips = [
        ("L0  H <= 512", 48, SIGNAL_HI),
        ("L3  H <= 64", 16, SIGNAL_HI),
        ("L6  H <= 8", 8, SIGNAL_LO),
        ("L9  H = 1", 1, EMBER),
    ]
    for idx, (label, harmonics, col) in enumerate(mips):
        by = py0 + 82 + idx * 78
        rrect(draw, (68, by, 384, by + 62), r=8, fill=DEEP, outline=LINE, width=1)
        draw.text((80, by + 8), label, font=f_mono, fill=col)
        pts = []
        wx0, wx1 = 186, 372
        wcy = by + 31
        for px in range(wx0, wx1 + 1, 2):
            t = (px - wx0) / float(wx1 - wx0)
            y = wcy - bandlimited_saw(t, harmonics) * 20.0
            pts.append((px, y))
        draw.line(pts, fill=col, width=2)

    # Arrow 1 -> 2
    arrow(draw, 406, 375, 434, 375, color=SIGNAL_HI, width=2)

    # Panel 2: Phase Warp & Breakpoints
    p2 = (436, py0, 792, py1)
    rrect(draw, p2, r=12, fill=SURF1, outline=LINE, width=2)
    draw.text((456, py0 + 18), "2. Phase Warp & Breakpoints", font=f_box_t, fill=INK)
    draw.text((456, py0 + 40), "WarpReadSpeed() + WarpBreakpoints()", font=f_box_s, fill=INK2)

    gx0, gy0, gx1, gy1 = 456, py0 + 82, 772, py0 + 278
    rrect(draw, (gx0, gy0, gx1, gy1), r=8, fill=DEEP, outline=LINE, width=1)
    # Axes
    draw.line((gx0 + 28, gy1 - 24, gx1 - 16, gy1 - 24), fill=LINE, width=1)
    draw.line((gx0 + 28, gy0 + 18, gx0 + 28, gy1 - 24), fill=LINE, width=1)
    draw.text((gx0 + 34, gy0 + 12), "read(p)  [formant / sync]", font=f_mono, fill=INK2)

    # Plot warped phase (e.g. formant ratio 2.2: ramps 0->1 by p=1/2.2, then holds)
    px_start, px_end = gx0 + 28, gx1 - 20
    py_bot, py_top = gy1 - 24, gy0 + 36
    split_p = 1.0 / 2.2
    split_x = px_start + split_p * (px_end - px_start)
    draw.line((px_start, py_bot, split_x, py_top), fill=SIGNAL_HI, width=3)
    draw.line((split_x, py_top, px_end, py_top), fill=SIGNAL_HI, width=3)
    # Breakpoint marker at 1/r
    draw.line((split_x, py_top - 6, split_x, py_bot), fill=EMBER, width=1)
    draw.ellipse((split_x - 5, py_top - 5, split_x + 5, py_top + 5), fill=EMBER, outline=INK)
    draw.text((split_x + 10, py_top + 8), "corner @ 1/r", font=f_mono, fill=EMBER)
    draw.text((split_x + 10, py_bot - 36), "|d(read)/dp| * inc", font=f_mono, fill=SIGNAL_HI)

    # Info box below plot
    rrect(draw, (456, py0 + 296, 772, py0 + 388), r=8, fill=DEEP, outline=LINE, width=1)
    draw.text((470, py0 + 308), "MipForPhaseInc(max_local_speed)", font=f_mono, fill=SIGNAL_HI)
    draw.text((470, py0 + 332), "1-sided delta = 1e-4 (jump-safe)", font=f_small, fill=INK2)
    draw.text((470, py0 + 354), "Separate BLEP at warp corners", font=f_small, fill=EMBER)

    # Arrow 2 -> 3
    arrow(draw, 794, 375, 822, 375, color=SIGNAL_HI, width=2)

    # Panel 3: 2D Lookup & Filter
    p3 = (824, py0, 1152, py1)
    rrect(draw, p3, r=12, fill=SURF1, outline=LINE, width=2)
    draw.text((844, py0 + 18), "3. 2D Lookup & TPT Filter", font=f_box_t, fill=INK)
    draw.text((844, py0 + 40), "Wavetable::Sample() + TptSvf", font=f_box_s, fill=INK2)

    blocks = [
        ("frameLo / frameHi", "same mip L (no bandwidth mix)", SIGNAL_HI),
        ("2D Bilinear Read", "phase01 x frameFrac", SIGNAL_HI),
        ("TptSvf Cascade", "shared tanf, up to 36 dB/oct", EMBER),
        ("Audio Out", "8 voices x 8 unison, lock-free", SIGNAL_LO),
    ]
    for idx, (b_title, b_sub, col) in enumerate(blocks):
        by = py0 + 82 + idx * 78
        rrect(draw, (844, by, 1132, by + 60), r=8, fill=DEEP, outline=col, width=1)
        draw.text((858, by + 10), b_title, font=f_box_t, fill=INK)
        draw.text((858, by + 34), b_sub, font=f_mono, fill=INK2)
        if idx < len(blocks) - 1:
            arrow(draw, 988, by + 61, 988, by + 76, color=SIGNAL_HI, width=2)

    # Footer bar
    rrect(draw, (48, 598, 1152, 640), r=8, fill=DEEP, outline=LINE, width=1)
    draw.text(
        (68, 611),
        "6.9 MB immutable bank  |  full-bandwidth peak norm (0.98 / peak)  |  zero audio-thread locks or allocations",
        font=f_mono,
        fill=INK2,
    )

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    img.save(OUT, "PNG")
    print("Wrote", OUT)


if __name__ == "__main__":
    main()
