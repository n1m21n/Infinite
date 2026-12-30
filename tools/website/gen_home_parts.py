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


def render_morph(mesh_src, nodes_src, pic_src, w, h, alt_mesh, alt_nodes, alt_pic, eager=False):
    wipe_svg = '<svg viewBox="0 0 20 20" aria-hidden="true"><path d="M7.5 6 3.5 10l4 4M12.5 6l4 4-4 4"/></svg>'
    attr_m = f'src="{mesh_src}"' if eager else f'data-src="{mesh_src}"'
    attr_n = f'src="{nodes_src}"' if eager else f'data-src="{nodes_src}"'
    attr_p = f'src="{pic_src}"' if eager else f'data-src="{pic_src}"'
    load_attr = ' decoding="async"' if eager else ' loading="lazy" decoding="async"'
    return f'''<div class="eng-morph" role="slider" tabindex="0" aria-label="Compare wireframe shapes or patch with final render" aria-valuemin="4" aria-valuemax="96" aria-valuenow="50">
                <div class="eng-morph-under">
                  <img class="active" data-layer="shapes" {attr_m} alt="{html.escape(alt_mesh)}" width="{w}" height="{h}"{load_attr}>
                  <img data-layer="nodes" {attr_n} alt="{html.escape(alt_nodes)}" width="{w}" height="{h}"{load_attr}>
                </div>
                <div class="eng-morph-over">
                  <img {attr_p} alt="{html.escape(alt_pic)}" width="{w}" height="{h}"{load_attr}>
                </div>
                <div class="eng-morph-line"><span class="eng-morph-knob">{wipe_svg}</span></div>
                <div class="eng-morph-steps" role="group" aria-label="Layer">
                  <button type="button" class="is-on" data-step="shapes" aria-pressed="true">Shapes</button>
                  <button type="button" data-step="nodes" aria-pressed="false">Patch</button>
                </div>
              </div>'''


# name, tab title, mesh alt, patch alt, render alt
SCENES = [
    ("shore", "Weeping Shore", "the weeping shore", "Weeping lips and an eye over a red dragon, a gate and a checkered shore"),
    ("eye", "Eye in the Valley", "the eye in the valley", "A striped giant with a television eye above figures walking down a staircase"),
    ("voice", "Second Voice", "the second voice", "A hooded one-eyed giant working a small silver figure on strings"),
    ("glass", "Glass Box", "the glass box", "A curled figure made of hands inside a glass case with a rose"),
    ("giant", "The Giant", "the giant", "A giant with a tree growing from its head under the night sky"),
    ("clearing", "Clearing", "the clearing", "Strange glowing figures gathered in a dark forest clearing"),
]


def scene_morph(name, scene, alt, eager=False):
    return render_morph(
        f"assets/v4/{name}-mesh-960.webp", f"assets/v4/{name}-nodes-960.webp", f"assets/v4/{name}-final-960.webp",
        960, 1200,
        f"Wireframe shapes of {scene}",
        f"Node patch of {scene}",
        alt,
        eager=eager,
    )


def watcher_morph():
    return render_morph(
        "assets/v4/watcher-top-mesh-960.webp", "assets/v4/watcher-top-nodes-960.webp", "assets/v4/watcher-top-final-960.webp",
        960, 1200,
        "Wireframe shapes of the watcher top-angle scene",
        "Node patch of the watcher top-angle scene",
        "Hooded figure and robot on a checkered path seen from above",
        eager=False,
    )


def train_morph():
    return render_morph(
        "assets/v4/train-garden-mesh-960.webp", "assets/v4/train-garden-nodes-960.webp", "assets/v4/train-garden-final-960.webp",
        960, 1190,
        "Wireframe shapes of the overgrown train garden scene",
        "Node patch of the overgrown train garden scene",
        "Rabbit sitting inside an overgrown Garden Line 21 train carriage",
        eager=False,
    )


def renders():
    """Shared Agentic Rendering Engine interactive carousel: the new scenes, then Watcher and Train garden (Shapes first on the left, Patch toggle)."""
    prev_svg = '<svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M15 18l-6-6 6-6"/></svg>'
    next_svg = '<svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M9 18l6-6-6-6"/></svg>'
    scenes = [(title, scene_morph(n, scene, alt, eager=i == 0)) for i, (n, title, scene, alt) in enumerate(SCENES)]
    scenes += [("Watcher", watcher_morph()), ("Train garden", train_morph())]
    slides = "\n".join(f'''            <div class="eng-slide{" active" if i == 0 else ""}" data-title="{title}">
              {morph}
            </div>''' for i, (title, morph) in enumerate(scenes))
    tabs = "\n".join(
        f'            <button type="button" class="showcase-tab{" is-active" if i == 0 else ""}" role="tab" '
        f'aria-selected="{"true" if i == 0 else "false"}">{title}</button>' for i, (title, _) in enumerate(scenes))
    return f'''        <div class="app-window eng-win reveal" data-eng-carousel>
          <div class="app-bar">
            <div class="app-bar-left">
              <div class="dots" aria-hidden="true"><i></i><i></i><i></i></div>
              <span class="app-title" data-eng-title>{scenes[0][0]}</span>
            </div>
          </div>
          <div class="eng-stage" tabindex="0" aria-roledescription="carousel" aria-label="Rendering engine showcase">
{slides}
            <button type="button" class="showcase-nav-btn showcase-prev" data-eng-prev aria-label="Previous scene">{prev_svg}</button>
            <button type="button" class="showcase-nav-btn showcase-next" data-eng-next aria-label="Next scene">{next_svg}</button>
          </div>
          <div class="showcase-tabs" role="tablist" aria-label="Rendering engine scenes">
{tabs}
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
