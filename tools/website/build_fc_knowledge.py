#!/usr/bin/env python3
"""Build a compact, authoritative Infinite knowledge base for the Field Coder Worker.

Extracts:
  1. All real keyboard shortcuts from src/app/panels/HelpWindows.cpp (kShortcuts)
  2. Core website pages, descriptions, headings, and URLs from website/search-index.json
  3. Key manual chapters (panels, Field language, headless CLI, MCP, Python SDK)
  4. Compact directory of all 408 nodes grouped by family with /nodes/<slug>.html URLs

Output: worker/field-coder/src/knowledge.json
"""
import collections
import html as htmllib
import json
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
WEB = os.path.join(ROOT, "website")
REPO = "/Users/namansoni/Infinite/repo"
OUT = os.path.join(ROOT, "worker", "field-coder", "src", "knowledge.json")


def clean(s):
    s = re.sub(r"<[^>]+>", " ", s)
    s = htmllib.unescape(s)
    s = re.sub(r"\s+", " ", s).strip()
    return s


def extract_shortcuts():
    src_path = os.path.join(REPO, "src", "app", "panels", "HelpWindows.cpp")
    if not os.path.exists(src_path):
        return []
    txt = open(src_path, encoding="utf-8").read()
    m = re.search(r"static const ShortcutEntry kShortcuts\[\]\s*=\s*\{(.*?)\n\s*\};", txt, re.S)
    if not m:
        return []
    block = m.group(1)
    row_re = re.compile(
        r'\{\s*I18N_KEY\("([^"]*)"\)\s*,\s*I18N_KEY\("([^"]*)"\)\s*,\s*(.*?)\s*,\s*I18N_KEY\("([^"]*)"\)\s*\}'
    )
    by_cat = collections.OrderedDict()
    for cm in row_re.finditer(block):
        cat, action, key_expr, desc = cm.groups()
        key = key_expr.replace('MODKEY "', 'Cmd/Ctrl').replace('" MODKEY "', 'Cmd/Ctrl').replace('MODKEY', 'Cmd/Ctrl')
        key = re.sub(r'"\s+"', '', key).replace('"', '').strip()
        key = key.replace("{mod}", "Cmd/Ctrl")
        if not key:
            key = "Menu"
        by_cat.setdefault(cat, []).append(f"- {action}: `{key}` ({desc})")
    chunks = []
    for cat, rows in by_cat.items():
        # Split very long categories so retrieval stays sharp
        step = 18
        for idx in range(0, len(rows), step):
            part = rows[idx : idx + step]
            suf = f" ({idx // step + 1})" if len(rows) > step else ""
            chunks.append({
                "id": f"shortcut-{re.sub(r'[^a-z0-9]+', '-', cat.lower()).strip('-')}-{idx // step}",
                "kind": "shortcut",
                "title": f"Keyboard shortcuts: {cat}{suf}",
                "url": "https://infinitedevices.org/manual/",
                "text": "\n".join(part),
            })
    return chunks


def extract_site_pages():
    si_path = os.path.join(WEB, "search-index.json")
    if not os.path.exists(si_path):
        return [], []
    data = json.load(open(si_path, encoding="utf-8"))
    items = data.get("i", [])
    chunks = []
    nodes_by_fam = collections.OrderedDict()
    core_pages = {
        "index.html", "artists.html", "musicians.html", "vjs.html",
        "creative-coders.html", "developers.html", "game-developers.html",
        "library.html", "artworks.html", "plugin.html", "buy.html",
        "releases.html", "philosophy.html", "benchmarks.html", "chat.html",
        "field-coder.html", "field-coder-chat.html", "system.html",
        "privacy.html", "refund.html", "terms.html",
        "nodes/index.html", "samples/index.html", "embeds/index.html",
        "manual/index.html", "manual/field/index.html", "manual/headless/index.html",
        "blog/index.html", "research/index.html", "3d/index.html",
        "visualizer/index.html", "sfx/index.html", "piano/index.html",
    }
    seen_urls = set()
    for row in items:
        if len(row) < 5:
            continue
        title, url, kind, desc, body = row[0], row[1], row[2], row[3], row[4]
        if kind == "Code":
            continue
        if url.startswith("nodes/") and url != "nodes/index.html":
            fam = "Nodes"
            m = re.search(r"([A-Za-z0-9 &/]+?)\s+node", desc)
            if m:
                fam = m.group(1).strip()
            name = title.split(":")[0].replace(" node in Infinite", "").strip()
            nodes_by_fam.setdefault(fam, []).append((name, url))
            continue
        if url in seen_urls:
            continue
        full_url = "https://infinitedevices.org/" + url.lstrip("/")
        if url in core_pages or url.startswith("research/") or url.startswith("blog/"):
            seen_urls.add(url)
            snippet = (desc + " " + body[:500]).strip() if desc else body[:600].strip()
            # Keep blog entries tighter so index stays lean
            if url.startswith("blog/") and url != "blog/index.html":
                snippet = (desc or body[:220]).strip()
            chunks.append({
                "id": "page-" + re.sub(r"[^a-z0-9]+", "-", url.lower()).strip("-"),
                "kind": "blog" if url.startswith("blog/") else "page",
                "title": title[:110],
                "url": full_url,
                "text": snippet[:750],
            })
    node_chunks = []
    for fam, pairs in sorted(nodes_by_fam.items()):
        # Pack node names cleanly
        entries = [f"{n} (/{u})" for n, u in pairs[:50]]
        node_chunks.append({
            "id": "nodes-" + re.sub(r"[^a-z0-9]+", "-", fam.lower()).strip("-"),
            "kind": "nodes",
            "title": f"Nodes: {fam} ({len(pairs)} nodes)",
            "url": "https://infinitedevices.org/nodes/",
            "text": ", ".join(entries),
        })
    return chunks, node_chunks


def extract_manual_sections():
    out = []
    targets = [
        ("manual/index.html", "manual/", "Manual", ["library-panel", "viewport-panel", "modulation-matrix",
         "performance-panel", "arrangement-panel", "history-panel", "sound-panels-session-sample-studio-piano-roll",
         "3d-view", "2d-view", "mixer-panel", "drums-panel", "field-patcher", "canvas-link"]),
        ("manual/field/index.html", "manual/field/", "Field Manual", None),
        ("manual/headless/index.html", "manual/headless/", "Headless Manual", None),
    ]
    for rel, url_rel, label, only_ids in targets:
        p = os.path.join(WEB, rel)
        if not os.path.exists(p):
            continue
        html = open(p, encoding="utf-8").read()
        parts = re.split(r'(<h[23][^>]*id="[^"]+"[^>]*>.*?</h[23]>)', html, flags=re.S)
        for i in range(1, len(parts), 2):
            hdr, content = parts[i], parts[i + 1] if i + 1 < len(parts) else ""
            im = re.search(r'id="([^"]+)"', hdr)
            hid = im.group(1) if im else ""
            if only_ids is not None and hid not in only_ids:
                continue
            ht = clean(hdr).rstrip("#").strip()
            body = clean(content)[:900]
            if len(body) < 40:
                continue
            out.append({
                "id": f"man-{re.sub(r'[^a-z0-9]+', '-', (label + '-' + hid).lower()).strip('-')}",
                "kind": "manual",
                "title": f"{label}: {ht}",
                "url": f"https://infinitedevices.org/{url_rel}#{hid}",
                "text": body,
            })
    return out


def core_facts():
    return [
        {
            "id": "fact-overview",
            "kind": "fact",
            "title": "What is Infinite? (Overview, version, price, platforms)",
            "url": "https://infinitedevices.org/",
            "text": (
                "Infinite (v2.4.0) is a free, open-source audiovisual workstation / DAW for visuals, music, 3D, and code on one infinite canvas. "
                "It has 408 spawnable nodes spanning Source, Compositing, Shader, Effects, 3D, Synths, Audio Effects, Notes, Modulators, Prediction, Macros, and Utility. "
                "Runs on macOS (Apple Silicon & Intel Universal), Windows (x64), and Linux (x86_64). "
                "Source code is MIT licensed; default binary is GPLv3 due to bundled VST3 hosting. "
                "Infinite also offers a paid 64-bit VST3 & AU plugin (https://infinitedevices.org/plugin.html, https://infinitedevices.org/buy.html) to run inside Ableton, Logic, FL Studio, Reaper, etc."
            ),
        },
        {
            "id": "fact-field-coder",
            "kind": "fact",
            "title": "What is Field Coder v7?",
            "url": "https://infinitedevices.org/field-coder.html",
            "text": (
                "Field Coder v7 is Infinite's local 4B coding model fine-tuned from Qwen3-4B (Apache 2.0, Q4_K_M GGUF ~2.5 GB, on Hugging Face: https://huggingface.co/namansoniii/field-coder-v7). "
                "It scores 93/152 first-try on Infinite's benchmark and runs offline via Metal (Apple Silicon) or Vulkan (Windows/Linux) on 127.0.0.1:8099. "
                "The web chat at https://infinitedevices.org/field-coder-chat.html runs free via Cloudflare Workers AI or connects to your local v7 server, "
                "and can both generate/fix Field/Sketch/GLSL/.inf code AND answer questions about Infinite docs, shortcuts, nodes, and pages."
            ),
        },
        {
            "id": "fact-website-map",
            "kind": "fact",
            "title": "Website map: every main page on infinitedevices.org",
            "url": "https://infinitedevices.org/",
            "text": (
                "Main pages: Home (/), Artists (/artists.html), Musicians (/musicians.html), VJs (/vjs.html), Creative coders (/creative-coders.html), "
                "Developers (/developers.html), Game developers (/game-developers.html), Library (/library.html — downloadable templates, patches & Field devices), "
                "Sample generator (/samples/), Art gallery (/artworks.html), Nodes browser (/nodes/ — all 408 nodes), Embeds (/embeds/), "
                "VST3/AU Plugin (/plugin.html), Buy (/buy.html), Manual (/manual/), Field Language Manual (/manual/field/), Headless CLI Manual (/manual/headless/), "
                "Agents & terminal (/chat.html), Field Coder docs (/field-coder.html), Field Coder chat (/field-coder-chat.html), "
                "Benchmarks (/benchmarks.html), Research (/research/), Blog (/blog/), Release notes (/releases.html), Philosophy (/philosophy.html)."
            ),
        },
        {
            "id": "fact-how-to-start",
            "kind": "fact",
            "title": "How to get started in Infinite (first sound, first image, connecting modulators)",
            "url": "https://infinitedevices.org/manual/",
            "text": (
                "1) Download Infinite free at https://infinitedevices.org/#download (macOS, Windows, Linux). "
                "2) Press Shift+N to open the quick node picker, or File > New Synth (Cmd/Ctrl+Shift+N) / New 3D Scene / New Effect Chain. "
                "3) Connect nodes by dragging between pins (audio, image, notes, geometry, or modulation). "
                "4) To modulate any knob, drag from an LFO/Random/Envelope output pin onto a parameter dot, or open Modulation Matrix with Shift+M. "
                "5) Press Shift+V for Viewport, Shift+T for Timeline, Shift+L for Mixer, Shift+J for Drums, Shift+P for Performance Matrix, and Cmd/Ctrl+0 for Settings. "
                "6) For AI agent automation: run `npx -y infinite-engine init` or `pip install infinite-daw && infinite-init` (12 MCP tools + headless CLI)."
            ),
        },
    ]


def main():
    facts = core_facts()
    shortcuts = extract_shortcuts()
    pages, nodes = extract_site_pages()
    manual = extract_manual_sections()
    # Keep blog list compact (top 35 most recent/useful) so worker stays super lean
    blog_only = [c for c in pages if c["kind"] == "blog"]
    non_blog = [c for c in pages if c["kind"] != "blog"]
    chunks = facts + shortcuts + non_blog + manual[:40] + nodes + blog_only[:25]
    out = {"version": "2.4.0", "count": len(chunks), "chunks": chunks}
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8") as f:
        json.dump(out, f, ensure_ascii=False, separators=(",", ":"))
    sz = os.path.getsize(OUT)
    print(
        f"wrote {OUT}: {len(chunks)} chunks ({sz // 1024} KB) "
        f"[facts={len(facts)}, shortcuts={len(shortcuts)}, pages={len(non_blog)}, manual={min(len(manual), 40)}, nodes={len(nodes)}, blog={min(len(blog_only), 25)}]"
    )


if __name__ == "__main__":
    main()
