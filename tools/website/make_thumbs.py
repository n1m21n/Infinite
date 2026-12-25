#!/usr/bin/env python3
"""Fetch the YouTube thumbnail of each row in data/videos.json and keep a small webp in website/assets/yt."""
import io, json, os, urllib.request
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "website", "assets", "yt")
os.makedirs(OUT, exist_ok=True)
for v in json.load(open(os.path.join(HERE, "data", "videos.json")))["videos"]:
    p = os.path.join(OUT, v["id"] + ".webp")
    if os.path.exists(p):
        continue
    local = os.path.join(os.environ.get("THUMBS", ""), "a_" + v["id"] + ".jpg")
    raw = open(local, "rb").read() if os.path.exists(local) else urllib.request.urlopen(
        "https://i.ytimg.com/vi/%s/maxresdefault.jpg" % v["id"]).read()
    Image.open(io.BytesIO(raw)).convert("RGB").resize((640, 360), Image.LANCZOS).save(p, quality=76, method=6)
    print(v["id"], os.path.getsize(p) // 1000, "KB")
