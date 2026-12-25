#!/usr/bin/env python3
"""Turn the renders and app screenshots the site uses into small webp files in website/assets/v4.

    python3 tools/website/make_pictures.py          # only files whose source is on this machine; the rest are kept

Every row is a finished render or a screenshot of a finished project, looked at full size first.
No test scenes. Sources live outside the repo, so the outputs are committed.
name, source, widths, optional crop (x0,y0,x1,y1 as fractions)
"""
import os
import sys
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "website", "assets", "v4")
H = os.path.expanduser("~")
K = H + "/CreativeStudio/tools/scene3d/"
T = H + "/Infinite/media/films/tutorials-jan/shots/"
U = H + "/Infinite/media/website-2026-12/"  # v2.4.0, shot off-screen from Naman's own project
P = H + "/Infinite/media/Infinite Artworks/Screesnhots/Screenshot 2026-09-"
W = K + "pictures/the_watcher/./the_watcher__"
ROWS = [
    ("spider", K + "pictures/the_gift_wide/clean/meet.png", (640, 1088, 1488)),
    ("colossus", K + "pictures/the_gift_wide/clean/colossus.png", (640, 1328)),
    ("engine-nodes", K + "pictures/the_gift/pack/1_colossus_3_nodes.png", (540, 1080)),
    ("engine-mesh", K + "pictures/the_gift/pack/1_colossus_4_mesh.png", (540, 1080)),
    ("engine-picture", K + "pictures/the_gift/pack/1_colossus_1_before.png", (540, 1080)),
    # post-processed: the scene's own patch, node cards and measurements laid over the render (scene3d/overlay.py)
    ("post-meet", K + "pictures/the_gift_wide/pack/1_meet_2_after.png", (640, 1088, 1488)),
    ("post-meet-nodes", K + "pictures/the_gift_wide/pack/1_meet_3_nodes.png", (640, 1088)),
    ("post-meet-mesh", K + "pictures/the_gift_wide/pack/1_meet_4_mesh.png", (640, 1088)),
    ("post-colossus", K + "pictures/the_gift_wide/pack/1_colossus_2_after.png", (640, 1328)),
    ("post-front", K + "pictures/the_watcher/pack/1_eyes_front_2_after.png", (540, 1080)),
    ("post-starry", K + "pictures/the_watcher/pack/6_starry_2_after.png", (540, 1080)),
    ("post-rising", K + "pictures/the_watcher/pack/7_rising_2_after.png", (540, 1080)),
    ("post-shore", K + "pictures/the_watcher/pack/8_shore_2_after.png", (540, 1080)),
    ("cave", K + "finals/cave_skylight.png", (640, 1280, 1920)),
    ("cave-phone", K + "finals/cave_skylight.png", (700, 1000), (0.27, 0, 0.79, 1)),
    ("cave-reef", K + "finals/cave_reef.png", (640, 1280)),
    ("shark", K + "finals/shark.png", (640, 1280)),
    ("train", K + "finals/train_v2.png", (540, 1080)),
    ("watcher", W + "watched.png", (540, 1080)),
    ("watcher-shore", W + "shore.png", (540, 1080)),
    ("watcher-rising", W + "rising.png", (540, 1080)),
    ("watcher-starry", W + "starry.png", (540, 1080)),
    ("project-dragon", P + "15 at 8.58.33\u202fPM.png", (800, 1600, 2400)),
    ("project-brain", P + "26 at 8.34.40\u202fAM.png", (800, 1600, 2400)),
    ("project-red", P + "26 at 8.35.46\u202fAM.png", (800, 1600, 2400)),
    ("project-room", P + "25 at 11.56.21\u202fPM.png", (800, 1600, 2400)),
    ("view2d", T + "view2d.png", (800, 1600, 2400), (0, 0.462, 0.803, 0.985)),
    ("view3d", U + "b4_rend.png", (800, 1600, 2400), (0.002, 0.587, 0.975, 0.995)),
    ("mixer", U + "aud_46.png", (640, 1280), (0.075, 0.09, 0.90, 0.955)),
    ("sequencer", U + "aud_42.png", (640, 1280), (0.195, 0.085, 0.78, 0.975)),
]


def main(only=""):
    os.makedirs(OUT, exist_ok=True)
    for row in ROWS:
        name, src, widths = row[:3]
        if not name.startswith(only):
            continue
        if not os.path.exists(src):
            src = src.replace("\u202f", " ")
        if not os.path.exists(src):
            print("kept", name)
            continue
        im = Image.open(src).convert("RGB")
        if len(row) > 3:
            w, h = im.size
            im = im.crop(tuple(round(v * s) for v, s in zip(row[3], (w, h, w, h))))
        shot = im.width > 1500 and any(k in src for k in ("/shots/", "/ui/", "Screenshot"))
        for w in widths:
            a = im.resize((w, round(im.height * w / im.width)), Image.LANCZOS) if w < im.width else im
            p = os.path.join(OUT, f"{name}-{w}.webp")
            a.save(p, quality=80 if shot else 74, method=6)
            print(f"{name}-{w}.webp {a.size[0]}x{a.size[1]} {os.path.getsize(p)//1000}KB")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "")
