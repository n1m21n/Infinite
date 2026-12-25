#!/usr/bin/env python3
"""Turn the renders and app screenshots the site uses into small webp files in website/assets/v4.

    python3 tools/website/make_pictures.py          # only files whose source is on this machine; the rest are kept

Every row is a real render or a real screenshot. Sources live outside the repo, so the outputs are committed.
name, source, widths, optional crop (x0,y0,x1,y1 as fractions)
"""
import os
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "website", "assets", "v4")
H = os.path.expanduser("~")
K = H + "/CreativeStudio/tools/scene3d/"
T = H + "/Infinite/media/films/tutorials-jan/shots/"
ROWS = [
    ("spider", K + "pictures/the_gift_wide/clean/meet.png", (640, 1088, 1488)),
    ("colossus", K + "pictures/the_gift_wide/clean/colossus.png", (640, 1328)),
    ("engine-nodes", K + "pictures/the_gift/pack/1_colossus_3_nodes.png", (540, 1080)),
    ("engine-mesh", K + "pictures/the_gift/pack/1_colossus_4_mesh.png", (540, 1080)),
    ("engine-picture", K + "pictures/the_gift/pack/1_colossus_1_before.png", (540, 1080)),
    ("cave", K + "finals/cave_skylight.png", (640, 1280, 1920)),
    ("cave-reef", K + "finals/cave_reef.png", (640, 1280)),
    ("shark", K + "finals/shark.png", (640, 1280)),
    ("train", K + "finals/train_v2.png", (540, 1080)),
    ("lighthouse", T + "jan7_lighthouse.png", (540, 1080)),
    ("globe", T + "jan6_globe.png", (540, 1080)),
    ("view2d", T + "jan2_view2d.png", (800, 1600, 2400)),
    ("poster", T + "jan2_final.png", (640, 1280)),
    ("view3d", T + "jan4_view3d.png", (800, 1600, 2400)),
    ("boombox", T + "jan4_final.png", (640, 1280)),
    ("collage", T + "view2d.png", (800, 1600, 2400)),
    ("creature", T + "canvas_creature.png", (800, 1600, 2400)),
    ("scene", T + "canvas_scene3d_out.png", (800, 1600)),
    ("terminal", T + "terminal_creature.png", (800, 1600)),
    ("check", T + "jan7_check.png", (800, 1600)),
]


def main():
    os.makedirs(OUT, exist_ok=True)
    for row in ROWS:
        name, src, widths = row[:3]
        if not os.path.exists(src):
            print("kept", name)
            continue
        im = Image.open(src).convert("RGB")
        if len(row) > 3:
            w, h = im.size
            im = im.crop(tuple(round(v * s) for v, s in zip(row[3], (w, h, w, h))))
        shot = "/shots/" in src and im.width > 1500
        for w in widths:
            a = im.resize((w, round(im.height * w / im.width)), Image.LANCZOS) if w < im.width else im
            p = os.path.join(OUT, f"{name}-{w}.webp")
            a.save(p, quality=80 if shot else 74, method=6)
            print(f"{name}-{w}.webp {a.size[0]}x{a.size[1]} {os.path.getsize(p)//1000}KB")


if __name__ == "__main__":
    main()
