#!/usr/bin/env python3
"""Writes the one top bar menu and the one footer into every page of the website.

What: the menu (three groups: Learn, Create, Build, plus Download on phones) and the footer are defined here
      once. Every page that has `<header class="site-header">` gets the same menu with paths made relative to
      its folder, the current page marked `aria-current="page"`, and the same footer.
Why:  the pages are hand-written and had drifted: Embeds appeared on one page, Blog on three, Benchmarks on none,
      and the footer listed Blog twice. One definition cannot drift.
Usage: python3 tools/website/sync_chrome.py            rewrite the pages
       python3 tools/website/sync_chrome.py --check    exit 1 if any page differs (for the gate)
       from sync_chrome import header_html, footer_html   (gen_embeds.py builds its own page with these)
Exit codes: 0 in sync (or written), 1 a page differs under --check.
"""
import json, os, re, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
W = os.path.join(ROOT, "website")
GH = "https://github.com/n1m21n/Infinite"
CSS_VERSION = __import__("hashlib").md5(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "website", "style.css"), "rb").read()).hexdigest()[:8]   # style.css cache key: a hash, so it changes with the file
_hash = lambda f: __import__("hashlib").md5(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "website", f), "rb").read()).hexdigest()[:8]
SYSTEM_VERSION, SCALE_VERSION, NEUMO_VERSION = _hash("system.css"), _hash("scale.css"), _hash("neumo.css")
FCW_CSS_VERSION, FCW_JS_VERSION = _hash("fc-widget.css"), _hash("fc-widget.js")
BIRD_VERSION = _hash("bird.js")
SEARCH_CSS_VERSION, SEARCH_JS_VERSION = _hash("search.css"), _hash("search.js")
SHARE_JS_VERSION = _hash("share.js")
JS_VERSION = "21"    # site.js cache key; bump when the menu script changes

# (group id, label, [(page path, label, hint, external)])
GROUPS = [
    ("for", "Who it's for", [
        ("artists.html", "Artists", "Images that move"),
        ("musicians.html", "Musicians", "Synths, effects and plugins"),
        ("vjs.html", "VJs", "Live visuals on stage"),
        ("creative-coders.html", "Creative coders", "Field, sketches and shaders"),
        ("developers.html", "Developers", "Headless CLI, Python SDK, MCP"),
        ("game-developers.html", "Game developers", "Procedural SFX, 3D, shaders &amp; CLI"),
    ]),
    ("explore", "Explore", [
        ("library.html", "Library", "Templates, patches and Field devices"),
        ("samples/", "Sample generator", "Sounds and clips to download"),
        ("artworks.html", "Art gallery", "Made with Infinite"),
        ("nodes/", "Nodes", "Every node, with a patch"),
        ("embeds/", "Embeds", "Audio-reactive widgets for any page"),
        ("plugin.html", "Plugin", "Infinite as a VST3 and AU plugin"),
    ]),
    ("learn", "Learn", [
        ("index.html#learn", "Get started", "Make a first sound and picture"),
        ("manual/", "Manual", "Node reference, headless CLI and Field"),
        ("philosophy.html", "Philosophy", "Why Infinite is built this way"),
        ("chat.html", "Agents &amp; terminal", "Talk to your patch with an agent"),
        ("field-coder-chat.html", "Field Coder chat", "Ask docs, shortcuts or write code"),
        ("research/", "Research", "Technical reports and open problems"),
        ("blog/", "Blog", "Guides and how things work"),
        ("releases.html", "Release notes", "Every version from v0.1 to v2.4.0"),
    ]),
]

FOOTER_COLS = [
    ("Who it's for", [
        ("artists.html", "Artists"), ("musicians.html", "Musicians"), ("vjs.html", "VJs"),
        ("creative-coders.html", "Creative coders"), ("developers.html", "Developers"), ("game-developers.html", "Game developers"),
    ]),
    ("Explore", [
        ("library.html", "Library"), ("samples/", "Sample generator"), ("artworks.html", "Art gallery"), ("nodes/", "Nodes"), ("embeds/", "Embeds"),
    ]),
    ("Learn", [
        ("index.html#learn", "Get started"), ("manual/", "Manual"), ("philosophy.html", "Philosophy"), ("chat.html", "Agents &amp; terminal"), ("field-coder-chat.html", "Field Coder chat"), ("research/", "Research"), ("blog/", "Blog"),
        ("buy.html", "Buy the plugin"),
    ]),
    ("Docs", [
        ("manual/", "Node reference"),
        ("manual/field/", "Field language"),
        ("manual/headless/", "Headless guide"),
        ("benchmarks.html", "Benchmarks"),
        ("assets/Infinite_Benchmark_Report.pdf", "Benchmark report"),
    ]),
    ("Open source", [
        (GH, "GitHub"), ("releases.html", "Release notes"), (GH + "/releases", "Releases"), (GH + "/tree/main/tools/mcp", "MCP server"),
        (GH + "/tree/main/tools/python_sdk", "Python SDK"),
        ("https://discord.gg/GMeQTyJqkH", "Discord"), ("https://paypal.me/namansoniii", "Donate"),
    ]),
]

SOCIAL = [
    ("Instagram", "https://www.instagram.com/infinite.devices/",
     '<rect x="3" y="3" width="18" height="18" rx="5"/><circle cx="12" cy="12" r="4.2"/><circle cx="17.2" cy="6.8" r="1" fill="currentColor" stroke="none"/>'),
    ("YouTube", "https://www.youtube.com/@infinite.devices",
     '<rect x="2.5" y="5.5" width="19" height="13" rx="4"/><path d="M10 9.5v5l4.5-2.5z" fill="currentColor" stroke="none"/>'),
]


ICONS = [  # name, url, svg inner markup, filled glyph (brand marks) or stroked (line icons)
    ("GitHub", GH, '<path d="M12 .5C5.73.5.5 5.73.5 12c0 5.02 3.26 9.28 7.78 10.78.57.1.78-.25.78-.55 0-.27-.01-1.160-.02-2.1-3.17.69-3.84-1.35-3.84-1.35-.52-1.32-1.27-1.67-1.27-1.67-1.04-.71.08-.7.08-.7 1.15.08 1.75 1.18 1.750 1.18 1.02 1.75 2.68 1.24 3.33.95.1-.74.4-1.24.72-1.53-2.53-.29-5.19-1.27-5.19-5.63 0-1.24.44-2.26 1.17-3.06-.12-.29-.51-1.45.11-3.02 0 0 .96-.31 3.14 1.17a10.9 10.9 0 0 1 2.86-.39c.97 0 1.95.13 2.86.39 2.18-1.48 3.14-1.17 3.14-1.17.62 1.57.23 2.73.11 3.02.73.8 1.17 1.82 1.17 3.06 0 4.370-2.67 5.34-5.21 5.62.41.36.77 1.06.77 2.14 0 1.55-.01 2.79-.01 3.17 0 .3.2.66.79.55C20.24 21.27 23.5 17.01 23.5 12 23.5 5.73 18.27.5 12 .5z"/>', True),
    ("Discord", "https://discord.gg/GMeQTyJqkH", '<path d="M20.317 4.492c-1.53-.69-3.17-1.2-4.885-1.49a.075.075 0 0 0-.079.036c-.211.375-.444.864-.608 1.25a18.27 18.27 0 0 0-5.487 0 12.64 12.64 0 0 0-.617-1.25.077.077 0 0 0-.079-.036A19.736 19.736 0 0 0 3.677 4.492a.07.07 0 0 0-.032.027C.533 9.093-.32 13.555.099 17.961a.082.082 0 0 0 .031.056 19.9 19.9 0 0 0 5.993 3.03.078.078 0 0 0 .084-.028c.462-.63.874-1.295 1.226-1.994a.076.076 0 0 0-.041-.106 13.107 13.107 0 0 1-1.872-.892.077.077 0 0 1-.008-.128 10.2 10.2 0 0 0 .372-.292.074.074 0 0 1 .077-.01c3.928 1.793 8.18 1.793 12.062 0a.074.074 0 0 1 .078.01c.12.098.246.198.373.292a.077.077 0 0 1-.006.127 12.299 12.299 0 0 1-1.873.892.076.076 0 0 0-.041.107c.36.698.772 1.362 1.225 1.993a.076.076 0 0 0 .084.028 19.839 19.839 0 0 0 6.002-3.030.077.077 0 0 0 .032-.055c.5-5.094-.838-9.52-3.549-13.442a.061.061 0 0 0-.031-.028zM8.02 15.278c-1.182 0-2.157-1.069-2.157-2.38 0-1.312.956-2.38 2.157-2.38 1.21 0 2.176 1.077 2.157 2.38 0 1.312-.956 2.38-2.157 2.38zm7.975 0c-1.183 0-2.157-1.069-2.157-2.38 0-1.312.955-2.38 2.157-2.38 1.21 0 2.176 1.077 2.157 2.38 0 1.312-.946 2.38-2.157 2.38z"/>', True),
] + [(n, u, d, False) for n, u, d in SOCIAL]


def icon_links(indent, label_fmt):
    """The round icon row used by the footer and the phone sheet: one definition."""
    out = []
    for n, u, d, filled in ICONS:
        attrs = 'fill="currentColor"' if filled else 'fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"'
        out.append(f'{indent}<a href="{u}" target="_blank" rel="noopener" aria-label="{label_fmt.format(n=n)}" title="{n}"><svg viewBox="0 0 24 24" {attrs} aria-hidden="true">{d}</svg></a>')
    return "\n".join(out)


def depth_prefix(rel):
    return "../" * rel.count("/")


def href(path, prefix):
    return path if path.startswith("http") else prefix + path


def link_attrs(path):
    a = ""
    if path.startswith("http"):
        a = ' target="_blank" rel="noopener"'
    elif path.endswith(".pdf"):
        a = ' target="_blank" rel="noopener" type="application/pdf"'
    return a


def is_current(path, rel):
    if path.endswith("/"):
        return rel == path + "index.html" or rel.startswith(path)
    return rel == path


NAV_ICON = {"artists.html": "family-compositing", "musicians.html": "family-notes", "vjs.html": "perform", "creative-coders.html": "edit",
            "developers.html": "cube", "game-developers.html": "cube", "library.html": "library", "artworks.html": "viewport", "embeds/": "grid-dots", "nodes/": "cube", "extensions.html": "pointer", "chat.html": "chat", "field-coder-chat.html": "chat",
            "benchmarks.html": "range", "samples/": "range", "index.html#learn": "play", "manual/": "library", "philosophy.html": "loop", "research/": "range", "blog/": "pencil", "releases.html": "history"}


def nav_icon(path):
    if path == "plugin.html":
        return PLUGIN_SVG
    f = os.path.join(ROOT, "art", "icons", "src", NAV_ICON[path] + "-20.svg")
    return open(f, encoding="utf-8").read().strip().replace("<svg ", '<svg class="ic" aria-hidden="true" ', 1).replace("\n", "")


def nav_html(rel):
    p = depth_prefix(rel)
    out = ['<nav class="nav-links" id="nav-links" aria-label="Main">']
    for gid, label, items in GROUPS:
        cur = any(is_current(i[0], rel) for i in items)
        out.append(f'      <div class="nav-group"{" data-current" if cur else ""}>')
        out.append(f'        <button type="button" class="nav-trigger" aria-expanded="false" aria-controls="nav-menu-{gid}">{label}</button>')
        out.append(f'        <div class="nav-menu" id="nav-menu-{gid}">')
        for path, text, hint in items:
            c = ' aria-current="page"' if is_current(path, rel) else ""
            out.append(f'          <a href="{href(path, p)}"{link_attrs(path)}{c}>{nav_icon(path)}<span>{text}</span></a>')
        out.append("        </div>")
        out.append("      </div>")
    pc = ' aria-current="page"' if is_current("plugin.html", rel) else ""
    out.append(f'      <a href="{p}plugin.html"{pc}>Plugin</a>')
    out.append(f'      <a class="btn btn-primary nav-sheet-cta" href="{p}index.html#setup">Download Infinite</a>')
    out.append('      <div class="nav-sheet-social">')
    out.append(icon_links("        ", "{n}"))
    out.append("      </div>")
    out.append("    </nav>")
    return "\n".join(out)


# The paid plugin is its own stop, not a group: one tap to its page.
PLUGIN_SVG = '<svg class="ic" aria-hidden="true" xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><path d="M7 3v4M13 3v4M5 7h10v3a5 5 0 0 1-10 0ZM10 15v2.5"/></svg>'
DOCK_STOPS = [("for", "For you", "family-compositing"), ("explore", "Explore", "grid-dots"), ("learn", "Learn", "play")]


def _svg(name):
    f = os.path.join(ROOT, "art", "icons", "src", name + "-20.svg")
    return open(f, encoding="utf-8").read().strip().replace("<svg ", '<svg class="ic" aria-hidden="true" ', 1).replace("\n", "")


def dock_html(rel):
    """Navigation as a dock: a bottom bar on phones, an icon rail on desktop. Each group opens a small sheet of its pages."""
    p = depth_prefix(rel)
    home = " aria-current=\"page\"" if rel == "index.html" else ""
    out = ['<nav class="dock" id="dock" aria-label="Main">', '  <div class="dock-bar">', '    <span class="dock-thumb" aria-hidden="true"></span>',
           f'    <a class="dock-stop" href="{p}index.html"{home}>{_svg("viewport")}<span>Home</span></a>']
    for gid, label, ic in DOCK_STOPS:
        cur = " data-current" if any(is_current(i[0], rel) for g in GROUPS if g[0] == gid for i in g[2]) else ""
        out.append(f'    <button type="button" class="dock-stop" data-group="{gid}"{cur} aria-expanded="false" aria-controls="dock-sheet-{gid}">{_svg(ic)}<span>{label}</span></button>')
    out.append('    <button type="button" class="dock-stop dock-search" data-search aria-label="Search the site" aria-haspopup="dialog">' + _svg("search") + '<span>Search</span></button>')
    out.append("  </div>")
    for gid, label, ic in DOCK_STOPS:
        g = next(g for g in GROUPS if g[0] == gid)
        out.append(f'  <div class="dock-sheet" id="dock-sheet-{gid}" data-group="{gid}" hidden>')
        for path, text, hint in g[2]:
            c = ' aria-current="page"' if is_current(path, rel) else ""
            out.append(f'    <a href="{href(path, p)}"{link_attrs(path)}{c}>{nav_icon(path)}<span>{text}</span></a>')
        out.append("  </div>")
    out.append("</nav>")
    return "\n".join(out)


AUDIENCE_PAGES = {"artists.html": "artists", "musicians.html": "musicians", "vjs.html": "vjs",
                  "creative-coders.html": "creative-coders", "developers.html": "developers", "game-developers.html": "game-developers"}


def signup_html(rel):
    """The email sign-up box. Only drawn when website/signup.json exists ({"endpoint": ..., "turnstile_site_key": ...}),
    so the site never ships a form that does nothing. The Worker is worker/signup/."""
    path = os.path.join(W, "signup.json")
    if not os.path.exists(path):
        return ""
    cfg = json.load(open(path, encoding="utf-8"))
    p = depth_prefix(rel)
    aud = AUDIENCE_PAGES.get(rel, "general")
    ts = f' data-turnstile="{cfg["turnstile_site_key"]}"' if cfg.get("turnstile_site_key") else ""
    return f'''
          <form class="signup" data-signup data-endpoint="{cfg["endpoint"]}" data-audience="{aud}"{ts} novalidate>
            <div class="signup-row">
              <input id="signup-email" name="email" aria-label="Email address" type="email" inputmode="email" autocomplete="email" placeholder="you@example.com" required>
              <input name="company" class="signup-hp" tabindex="-1" autocomplete="off" aria-hidden="true">
              <button type="submit" class="btn btn-primary btn-sm">Sign up</button>
            </div>
            <p class="signup-note" role="status" aria-live="polite">We email only to confirm and when something ships. Unsubscribe in one click.</p>
          </form>
          <script src="{p}signup.js?v=1" defer></script>'''


def footer_html(rel):
    # one quiet line to the music site, home page only
    music = ', who also <a href="https://naman.infinitedevices.org/music/">makes music</a>' if rel == "index.html" else ""
    p = depth_prefix(rel)
    cols = []
    for title, items in FOOTER_COLS:
        links = "\n".join(
            f'          <a href="{href(path, p)}"{link_attrs(path)}>{text}</a>' for path, text in items)
        cols.append(f'        <div class="footer-col">\n          <p class="footer-h">{title}</p>\n{links}\n        </div>')
    social = icon_links("            ", "Infinite on {n}")
    return f'''<footer class="site-footer">
    <div class="container">
      <p class="footer-line perch">A DAW for <em class="hand">you</em><span class="dot-accent">.</span></p>

      <div class="footer-grid">
        <div class="footer-brand">
          <div class="brand">
            <img src="{p}assets/icon-96.png" alt="" class="brand-icon" width="30" height="30" loading="lazy" decoding="async">
            <span class="brand-name">Infinite</span>
          </div>
          <p>Visuals, music and code on one infinite canvas.</p>{signup_html(rel)}
          <div class="footer-social">
{social}
          </div>
        </div>
{chr(10).join(cols)}
      </div>
      <p class="footer-bottom">© 2026 Infinite, made by <a href="https://github.com/n1m21n" target="_blank" rel="noopener">Naman Soni (n1m21n)</a>{music}. MIT source, GPLv3 binary by default (bundled VST3 hosting). <a href="{p}terms.html">Terms</a> · <a href="{p}refund.html">Refunds</a> · <a href="{p}privacy.html">Privacy</a></p>
    </div>
  </footer>'''


def header_html(rel, brand_href=None):
    """The whole <header>, for pages generated from scratch. Existing pages keep their own actions block."""
    p = depth_prefix(rel)
    idx = open(os.path.join(W, "index.html"), encoding="utf-8").read()
    h = re.search(r'<header class="site-header".*?</header>', idx, re.S).group(0)
    h = re.sub(r'(href|src)="(?!https?:|#|mailto:)([^"]*)"', lambda m: f'{m.group(1)}="{p}{m.group(2)}"', h)
    h = h.replace('href="#top"', f'href="{brand_href or p + "index.html"}"')
    h = h.replace('href="#download"', f'href="{p}index.html#download"')
    return re.sub(r'<nav class="nav-links".*?</nav>', lambda m: nav_html(rel), h, count=1, flags=re.S)


SHARE_ICON = '<svg viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M10 12.5V3.5M6.8 6.5L10 3.3l3.2 3.2M5.5 9H5a1.5 1.5 0 00-1.5 1.5v5A1.5 1.5 0 005 17h10a1.5 1.5 0 001.5-1.5v-5A1.5 1.5 0 0015 9h-.5"/></svg>'
SHARE_BTN = '<button type="button" class="icon-btn share-btn" aria-label="Share this page" title="Share">' + SHARE_ICON + '</button>'
SEARCH_BTN = ('<button type="button" class="search-btn" id="search-btn" aria-label="Search the site" aria-haspopup="dialog" aria-expanded="false">'
              '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="11" cy="11" r="6.5"/><path d="m16 16 4.5 4.5"/></svg>'
              '<span class="search-label">Search</span></button>')


def pages():
    for dp, dn, fn in os.walk(W):
        dn[:] = [d for d in dn if d not in ("vendor", "assets")]
        for f in fn:
            if f.endswith(".html"):
                yield os.path.relpath(os.path.join(dp, f), W).replace(os.sep, "/")


def sync(rel, text):
    s = text
    if '<header class="site-header"' not in s:
        return s
    s = re.sub(r'<nav class="nav-links" id="nav-links".*?</nav>', lambda m: nav_html(rel), s, count=1, flags=re.S)
    if '<footer class="site-footer">' in s:
        s = re.sub(r'<footer class="site-footer">.*?</footer>', lambda m: footer_html(rel), s, count=1, flags=re.S)
    elif '</main>' in s:
        s = s.replace('</main>', '</main>\n\n  ' + footer_html(rel).lstrip(), 1)
    elif re.search(r'\n\s*<script[^>]*src=', s):
        s = re.sub(r'\n(\s*<script[^>]*src=)', lambda m: '\n  ' + footer_html(rel).lstrip() + '\n\n' + m.group(1), s, count=1)
    s = re.sub(r'\n?<nav class="dock".*?</nav>\n?', "\n", s, flags=re.S)
    s = s.replace('</body>', dock_html(rel) + '\n</body>', 1)
    # system.css (design system primitives) then scale.css (device scale) then neumo.css close the head, so they win over page sheets
    s = re.sub(r'\n?[ \t]*<link rel="stylesheet" href="(?:\.\./)*(?:system|scale|neumo)\.css[^"]*">', '', s)
    s = s.replace('</head>', '  <link rel="stylesheet" href="' + depth_prefix(rel) + 'system.css?v=' + SYSTEM_VERSION + '">\n'
                  '  <link rel="stylesheet" href="' + depth_prefix(rel) + 'scale.css?v=' + SCALE_VERSION + '">\n'
                  '  <link rel="stylesheet" href="' + depth_prefix(rel) + 'neumo.css?v=' + NEUMO_VERSION + '">\n</head>', 1)
    # the search button sits right after the brand: left on desktop, centred on phones (search.css)
    s = re.sub(r'\n?[ \t]*<button type="button" class="search-btn".*?</button>', '', s, flags=re.S)
    s = re.sub(r'\n?[ \t]*<button type="button" class="(?:search-btn|icon-btn) share-btn".*?</button>', '', s, flags=re.S)
    s = re.sub(r'(<a href="[^"]*" class="brand"[^>]*>.*?</a>)', lambda m: m.group(1) + '\n      ' + SEARCH_BTN, s, count=1, flags=re.S)
    # the share button sits in the top actions, right before the theme switch, and stays on phones
    s = re.sub(r'([ \t]*)(<button type="button" class="icon-btn" data-mode-toggle)', lambda m: m.group(1) + SHARE_BTN + '\n' + m.group(1) + m.group(2), s, count=1)
    s = re.sub(r'\n?[ \t]*<link rel="stylesheet" href="(?:\.\./)*search\.css[^"]*">', '', s)
    s = s.replace('</head>', '  <link rel="stylesheet" href="' + depth_prefix(rel) + 'search.css?v=' + SEARCH_CSS_VERSION + '">\n</head>', 1)
    s = re.sub(r'\n?[ \t]*<script src="(?:\.\./)*search\.js[^"]*" defer></script>', '', s)
    s = s.replace('</body>', '  <script src="' + depth_prefix(rel) + 'search.js?v=' + SEARCH_JS_VERSION + '" defer></script>\n</body>', 1)
    s = re.sub(r'\n?[ \t]*<script src="(?:\.\./)*share\.js[^"]*" defer></script>', '', s)
    s = s.replace('</body>', '  <script src="' + depth_prefix(rel) + 'share.js?v=' + SHARE_JS_VERSION + '" defer></script>\n</body>', 1)
    s = re.sub(r'(style\.css\?v=)[A-Za-z0-9]+', r"\g<1>" + CSS_VERSION, s)
    s = re.sub(r'(site\.js\?v=)\d+', r"\g<1>" + JS_VERSION, s)
    # the digit bird is on every page
    s = re.sub(r'\n?[ \t]*<script src="(?:\.\./)*bird\.js[^"]*" defer></script>', '', s)
    s = s.replace('</body>', '  <script src="' + depth_prefix(rel) + 'bird.js?v=' + BIRD_VERSION + '" defer></script>\n</body>', 1)
    # floating Field Coder orb + mini-chat widget on every page
    s = re.sub(r'\n?[ \t]*<link rel="stylesheet" href="(?:\.\./)*fc-widget\.css[^"]*">', '', s)
    s = s.replace('</head>', '  <link rel="stylesheet" href="' + depth_prefix(rel) + 'fc-widget.css?v=' + FCW_CSS_VERSION + '">\n</head>', 1)
    s = re.sub(r'\n?[ \t]*<script src="(?:\.\./)*fc-widget\.js[^"]*" defer></script>', '', s)
    s = s.replace('</body>', '  <script src="' + depth_prefix(rel) + 'fc-widget.js?v=' + FCW_JS_VERSION + '" defer></script>\n</body>', 1)
    # the brand link goes home from any page
    if rel != "index.html":
        s = re.sub(r'(<a href=")(?:\.\./)*#top(" class="brand")', lambda m: m.group(1) + depth_prefix(rel) + "index.html" + m.group(2), s)
    return s


def main():
    check = "--check" in sys.argv
    bad = []
    for rel in sorted(pages()):
        path = os.path.join(W, rel)
        old = open(path, encoding="utf-8").read()
        new = sync(rel, old)
        if new != old:
            bad.append(rel)
            if not check:
                open(path, "w", encoding="utf-8").write(new)
    print(("differ: " if check else "written: ") + (", ".join(bad) or "none"))
    return 1 if (check and bad) else 0


if __name__ == "__main__":
    sys.exit(main())
