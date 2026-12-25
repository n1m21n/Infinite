#!/usr/bin/env python3
"""Fill the two data-driven parts of website/index.html: the render section and the tutorial row.

    python3 tools/website/gen_home_parts.py

Only the text between <!-- gen:NAME --> and <!-- /gen:NAME --> is written; the rest of the page is edited by hand.
Tutorials come from tools/website/data/videos.json (add a row, run make_thumbs.py, then this).
"""
import html
import json
import os
import re
HERE = os.path.dirname(os.path.abspath(__file__))
PAGE = os.path.join(HERE, "..", "..", "website", "index.html")
VIDEOS = json.load(open(os.path.join(HERE, "data", "videos.json")))
FIRST = "vXRjrDhSq24"  # already the big player above the row


def img(name, widths, w, h, alt, sizes):
    src = ", ".join(f"assets/v4/{name}-{x}.webp {x}w" for x in widths)
    return (f'<img src="assets/v4/{name}-{widths[0]}.webp" srcset="{src}" sizes="{sizes}" width="{w}" height="{h}" '
            f'loading="lazy" decoding="async" alt="{html.escape(alt)}">')


def card(pic, title, text):
    return f'''          <article class="card">
            <div class="card-media">{pic}</div>
            <h3 class="card-title">{title}</h3>
            <p class="card-text">{text}</p>
          </article>'''


def renders():
    third = "(min-width: 1025px) 340px, (min-width: 641px) 44vw, 88vw"
    cards = "\n".join([
        card(img("post-meet-nodes", (640, 1088), 1488, 836, "The node patch of the scene on the Infinite canvas", third),
             "The patch", "485 nodes make the scene. Each one is a shape, a surface, a light or the camera."),
        card(img("post-meet-mesh", (640, 1088), 1488, 836, "The scene drawn as plain wireframe shapes", third),
             "The shapes", "8.5 million triangles: spider, flowers, ruins and ground."),
        card(img("spider", (640, 1088), 1488, 836, "The finished render: a giant spider and a robot under a full moon", third),
             "The picture", "Infinite follows the light through the scene and renders it."),
    ])
    big = img("post-meet", (640, 1088, 1488), 1488, 836,
              "A giant spider under a full moon, with the scene's nodes, cables and measurements laid over the render",
              "(min-width: 1200px) 1088px, 92vw")
    return f'''        <figure class="film-frame render-frame reveal">{big}</figure>
        <div class="card-grid reveal">
{cards}
        </div>'''


def tutorials(tags=None, skip=(FIRST,)):
    """The swipe row of films. tags: only films with one of these tags."""
    out = []
    for v in VIDEOS["videos"]:
        if v["id"] in skip or (tags and not set(tags) & set(v["tags"])):
            continue
        t = html.escape(v["title"])
        out.append(f'''          <li>
            <div class="yt-embed" data-id="{v["id"]}" data-title="{t}">
              <button class="yt-poster" aria-label="Play {t}">
                <img src="assets/yt/{v["id"]}.webp" alt="" width="480" height="270" loading="lazy" decoding="async">
                <span class="yt-play"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M8 5.5v13l11-6.5z" fill="currentColor"/></svg></span>
              </button>
            </div>
            <p class="film-name">{t}</p>
            <p class="film-length">{v["length"]}</p>
          </li>''')
    return '        <ul class="film-track reveal" tabindex="0" aria-label="Tutorials and films">\n' + "\n".join(out) + "\n        </ul>"


def main():
    s = open(PAGE).read()
    for name, body in (("renders", renders()), ("tutorials", tutorials())):
        s, n = re.subn(rf"(<!-- gen:{name} -->\n).*?([ \t]*<!-- /gen:{name} -->)", lambda m: m[1] + body + "\n" + m[2], s, flags=re.S)
        assert n == 1, name
    open(PAGE, "w").write(s)
    print("index.html:", len(VIDEOS["videos"]), "videos")


if __name__ == "__main__":
    main()
