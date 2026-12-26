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


def spider_morph():
    wipe_svg = '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M7.5 6 3.5 10l4 4M12.5 6l4 4-4 4"/></svg>'
    return f'''<div class="eng-morph" role="slider" tabindex="0" aria-label="Compare render with patch or wireframe shapes" aria-valuemin="4" aria-valuemax="96" aria-valuenow="48">
                <div class="eng-morph-under">
                  <img class="active" data-layer="nodes" src="assets/v4/post-meet-nodes-1088.webp" alt="Node patch of the giant spider scene" width="1488" height="836" loading="lazy" decoding="async">
                  <img data-layer="shapes" src="assets/v4/post-meet-mesh-1088.webp" alt="Wireframe shapes of the giant spider scene" width="1488" height="836" loading="lazy" decoding="async">
                </div>
                <div class="eng-morph-over">
                  <img src="assets/v4/spider-1488.webp" alt="Giant spider and robot render under a full moon" width="1488" height="836" loading="lazy" decoding="async">
                </div>
                <div class="eng-morph-line"><span class="eng-morph-knob">{wipe_svg}</span></div>
                <div class="eng-morph-steps" role="group" aria-label="Layer">
                  <button type="button" class="is-on" data-step="nodes" aria-pressed="true">Patch</button>
                  <button type="button" data-step="shapes" aria-pressed="false">Shapes</button>
                </div>
              </div>'''


def renders():
    """The Rendering Engine showcase: Spider pipeline wipe only (Patch / Shapes)."""
    return f'''        <div class="app-window eng-win reveal" data-eng-carousel>
          <div class="app-bar">
            <div class="app-bar-left">
              <div class="dots" aria-hidden="true"><i></i><i></i><i></i></div>
              <span class="app-title" data-eng-title>Spider pipeline</span>
            </div>
          </div>
          <div class="eng-stage" tabindex="0" aria-label="Spider pipeline showcase">
            <div class="eng-slide active" data-title="Spider pipeline">
              {spider_morph()}
            </div>
          </div>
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
