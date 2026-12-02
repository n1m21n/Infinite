#!/usr/bin/env python3
"""Context-menu order lint: every right-click menu lists the same actions in the same order.

Static source scan (no app build). The canonical order and the full inventory live in
docs/quality/context-menu-order.md. Within one menu, items run in this order:

  1. Rename / Edit                 (rank 10)
  2. Cut, Copy, Paste, Duplicate   (rank 20..23)
  3. State toggles                 (rank 30: Mute, Solo, Active, Hide, Bypass, Enable, Turn Group On/Off)
  4. everything else               (submenus, view, actions: unranked, free order)
  5. Delete*                       (rank 90)
  6. Settings                      (rank 95: the very last row, under Delete - the way on to more settings)

Rules checked per menu (branches that exclude each other, such as the group / note / node variants of the
node menu, are checked separately):
  order     two ranked items out of order, or any item after a Delete*
  wording   a synonym where the canonical word exists (bare "Remove" for Delete, "Clone" for Duplicate ...)
  hint      a shortcut hint that differs from the canonical one for that action (literal Cmd+/Ctrl+ instead of
            MODKEY, "Del" or "Delete" instead of "Backspace" ...)
  registry  a popup whose id says ctx/context that the registry below does not know (add it to the registry and to
            the doc), or a registry entry whose menu no longer exists

  context_menu_order.py            check every menu (exit 1 on any violation; no baseline, as menu_lint)
  context_menu_order.py --table    print the inventory as a markdown table (for the doc)
"""
import json, os, pathlib, re, sys

ROOT = pathlib.Path(os.environ.get("CMO_ROOT") or pathlib.Path(__file__).resolve().parents[2])
# Rows that keep no shortcut on purpose, each with the reason. Anything else that matches a canonical action shows
# its key; a new row here needs the same kind of reason (a key that would do harm), not "not wired yet".
NO_KEY = {
    "3D view Add (+ scene) items [src/app/panels/View3DPanel.cpp]: key: \"Delete Scene\" shows no shortcut "
    "(canonical Backspace (3D view: X))":
        "Backspace and X delete the selected objects in the 3D View; the same key wiping the whole scene is a trap",
}

# ---------------------------------------------------------------- registry
# popup id -> short name. Every menu here is checked. A popup whose id contains "ctx" or "context" must be here.
MENUS = {
    "##nodecontext": "Node (group / note / node variants)",
    "##arrangeclipctx": "Arrange clip (timeline + session slot)",
    "##arrangemarkerctx": "Arrange marker",
    "##arrangelanectx": "Arrange track header",
    "##arrangegroupctx": "Arrange track-group header",
    "##arrangeemptyspacectx": "Arrange empty track area",
    "##arrangeviewportctx": "Arrange viewport dock",
    "##sessiontrackctx": "Session track",
    "##sessionslotctx": "Session empty slot",
    "##sessionscenectx": "Session scene",
    "##sessiondockctx": "Session dock",
    "##studioWaveMenu": "Sample studio waveform / slice",
    "##curveMenu": "Curve editor",
    "##v3dcontext": "3D view (object / empty space)",
    "##v3dselmode": "3D view select tool",
    "##viewportpanelctx": "Viewport panel dock",
    "##modmatrixctx": "Mod matrix dock",
    "##curve_ctx": "Mod matrix curve",
    "##elemcontext": "Performance control",
    "##perfcanvascontext": "Performance canvas",
    "##entry_ctx": "Library sample / media entry",
    "##plugin_ctx": "Library plugin entry",
    "##field_ctx": "Library field preset",
    "##mod_ctx": "Side panel module (search)",
    "##mod_cat_ctx": "Side panel module (category)",
    "##terminalDockMenu": "Terminal dock",
    "##mixerpanelctx": "Mixer panel",
    "##stripctx": "Mixer strip",
    "##insctx": "Mixer insert",
    "##drumDockMenu": "Drum dock",
    "##fpDockMenu": "Field patcher dock",
    "##fpNodeMenu": "Field patcher node",
    "##fpLinkMenu": "Field patcher link",
    "##fpStripMenu": "Field patcher strip",
    "##fpFooterMenu": "Field patcher footer",
    "##fpEmptyMenu": "Field patcher empty space",
    "##v2dcanvasmenu": "2D view canvas",
    "##v2ddockmenu": "2D view dock",
    "##rowmenu": "2D view layer row",
    "##v3ddockmenu": "3D view dock",
    "##studioDockMenu": "Sample studio dock",
    "##pianoDockMenu": "Piano roll dock",
    "##curveDockMenu": "Curve editor dock",
    "##arrangeDockMenu": "Arrange dock",
    "##maskmenu": "2D view layer-mask thumbnail",
    "##vmaskmenu": "2D view vector-mask thumbnail",
    "##v2dfxmenu": "2D view effects list",
    "##v2dadjmenu": "2D view adjustments list",
    "##tsmenu": "2D view text-style row",
    "##csmenu": "2D view character-style row",
}
# Menus that are a function body, not a popup block: id -> (file, function name).
FRAGMENTS = {
    "pianoFx": ("src/app/panels/PianoRollPanel.cpp", "DrawContextMenu", "Piano roll note / clip / empty stretch"),
    "v3dAddItems": ("src/app/panels/View3DPanel.cpp", "DrawAddItems", "3D view Add (+ scene) items"),
    "##v2deffmenu": ("src/app/panels/View2DEffects.cpp", "EffectMenu", "2D view effect card header"),
    "##v2dlayermenu": ("src/app/panels/View2DLayers.cpp", "LayerMenu", "2D layer (canvas and Layers row)"),
    "##arrangetrackmenu": ("src/app/panels/ArrangePanel.cpp", "ArrangeTrackMenu", "a track (Session and Timeline headers)"),
}
BEGINS = ("MenuParts::BeginPopup", "BeginPickerMenu", "MenuParts::BeginContextItem", "MenuParts::BeginContextWindow")

# ---------------------------------------------------------------- canonical order
def L(*a): return re.compile("^(?:" + "|".join(a) + ")$")
RANKS = [
    (10, L(r"Rename", r"Rename (?:Track|Group|Page|Marker)", r"Edit Note")),
    (20, L(r"Cut")),
    (21, L(r"Copy", r"Copy scene")),
    (22, L(r"Paste", r"Paste at [Pp]layhead", r"Paste scene")),
    (23, L(r"Duplicate", r"Duplicate (?:Page|Group|Track|Scene|scene)")),
    (30, L(r"Mute", r"Solo", r"Active", r"Hide", r"Bypass(?: Node| selection)?", r"Enable Node", r"Toggle Enabled",
           r"Turn Group (?:On|Off)")),
    (95, L(r"Settings\.*", r"Clip Settings")),
    (90, re.compile(r"^(?:Delete\b(?!.*Mask)|Remove$)")),   # the 3D view keeps Blender's "Remove" (X)
]
# Cut / Copy / Paste are only edit actions inside a context menu; a tool picker's "Cut" (blade tool) is not one.
WORDING = [  # (label regex, what to use)
    (re.compile(r"^(?:Clone|Dupe|Copy Here)$"), 'use "Duplicate"'),
    (re.compile(r"^(?:Erase|Trash|Clear Selection)$"), 'use "Delete"'),
    (re.compile(r"^Preferences\.*$"), 'use "Settings"'),
    (re.compile(r"^Rename\.\.\.$"), 'use "Rename"'),
]
# Canonical hint per action (None = no hint is fine too). A set means any of them.
HINTS = [
    (re.compile(r"^(?:Delete\b(?!.*Mask)|Remove$)"), {"Backspace", "X", "Delete"}, "Backspace (3D view: X)"),
    (re.compile(r"^Duplicate(?: (?:Page|Group|Track|Scene|scene))?$"), {"MODKEY+D", "Shift+D"}, "MODKEY+D (3D view and Piano Roll: Shift+D)"),
    (re.compile(r"^Cut$"), {"MODKEY+X"}, "MODKEY+X"),
    (re.compile(r"^Copy(?: scene)?$"), {"MODKEY+C"}, "MODKEY+C"),
    (re.compile(r"^(?:Paste|Paste at [Pp]layhead|Paste scene)$"), {"MODKEY+V"}, "MODKEY+V"),
    (re.compile(r"^Rename(?: (?:Track|Group|Page|Marker))?$"), {"MODKEY+R", "F2"}, "MODKEY+R"),
    (re.compile(r"^Mute$"), {"0", "M"}, "0 (note / clip) or M (slice)"),
]

# Shape (owner review 2026-11-28: the 2D layer and canvas menus had grown apart, 48 rows each).
MAX_ROWS = 12   # rows one right click shows at once; past this, families go into submenus
# Menus for the same thing seen from two places: right-clicking it anywhere opens the same rows.
# (popup id or fragment id, popup id or fragment id, the thing)
SAME = [
    # The 2D layer's canvas and row menus both draw LayerMenu(), and the Session and Timeline track headers both
    # draw ArrangeTrackMenu() (2026-11-28), so neither pair can drift apart. Add a pair here only while two
    # bodies still exist; the fix is always one shared function.
]

# ---------------------------------------------------------------- source parsing
def mask(src):
    """Same length as src; comments and the inside of string / char literals blanked so braces and parens count."""
    out = list(src)
    i, n = 0, len(src)
    while i < n:
        c = src[i]
        if src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
            for k in range(i, j): out[k] = " "
            i = j
        elif src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            for k in range(i, j):
                if src[k] != "\n": out[k] = " "
            i = j
        elif c == '"' or c == "'":
            j = i + 1
            while j < n and src[j] != c:
                if src[j] == "\\": j += 1
                j += 1
            for k in range(i + 1, min(j, n)): out[k] = " "
            i = j + 1
        else:
            i += 1
    return "".join(out)

class Block:
    __slots__ = ("id", "parent", "start", "end", "chain", "last_child", "submenu", "header")
    def __init__(self, id, parent, start, chain, header=""):
        self.id, self.parent, self.start, self.end, self.chain = id, parent, start, None, chain
        self.last_child, self.submenu, self.header = None, False, header

def blocks_of(m):
    blocks, stack = [], []
    root = Block(0, None, 0, 0)
    root.end = len(m)
    blocks.append(root)
    for i, c in enumerate(m):
        if c == "{":
            parent = stack[-1] if stack else root
            k = max(m.rfind(";", 0, i), m.rfind("{", 0, i), m.rfind("}", 0, i))
            header = m[k + 1:i].strip()
            if header.startswith("else") and parent.last_child is not None:
                chain = parent.last_child.chain
            else:
                chain = len(blocks) + 100000
            b = Block(len(blocks), parent, i, chain, header)
            # A lambda body is a helper defined ahead of its call site, not menu order: skipped like a submenu.
            if re.search(r"\]\s*\([^()]*\)\s*(?:mutable\s*)?$", header):
                b.submenu = True
            blocks.append(b)
            parent.last_child = b
            stack.append(b)
        elif c == "}" and stack:
            stack.pop().end = i
    return blocks

def match_paren(m, i):
    """Index of the ')' matching the '(' at i."""
    d = 0
    for j in range(i, len(m)):
        if m[j] == "(": d += 1
        elif m[j] == ")":
            d -= 1
            if d == 0: return j
    return len(m) - 1

def split_args(src, m, open_i, close_i):
    args, d, cur = [], 0, open_i + 1
    for j in range(open_i + 1, close_i):
        if m[j] in "([{": d += 1
        elif m[j] in ")]}": d -= 1
        elif m[j] == "," and d == 0:
            args.append(src[cur:j].strip()); cur = j + 1
    args.append(src[cur:close_i].strip())
    return args

LIT = re.compile(r'^(?:[LT]\()?\s*"((?:[^"\\]|\\.)*)"\s*\)?$')
TERN = re.compile(r'^[^?"]*\?\s*(?:[LT]\()?\s*"((?:[^"\\]|\\.)*)"\s*\)?\s*:\s*(?:[LT]\()?\s*"(?:[^"\\]|\\.)*"\s*\)?$')
def label_of(arg):
    mm = LIT.match(arg) or TERN.match(arg)   # `cond ? L("On") : L("Off")` is ranked by its first label
    return mm.group(1) if mm else None

_KEYMAP = None
_KEYNAMES = {}   # Act -> the action as the keymap names it, lower case
def keymap_rows():
    """Act name -> menu text in this lint's words ("MODKEY+Shift+E"), read from Keymap.h's table."""
    global _KEYMAP
    if _KEYMAP is None:
        src = (ROOT / "src/app/ui/design/Keymap.h").read_text(errors="ignore")
        names = {"LeftBracket": "[", "RightBracket": "]", "Period": ".", "Comma": ",", "Semicolon": ";",
                 "Apostrophe": "'", "Backslash": "\\", "Slash": "/", "Minus": "-", "Equal": "=", "GraveAccent": "`"}
        cmd = {"Cmd", "CmdShift", "CmdAny", "Term", "CmdPlain", "ChordCmd", "CmdShiftPlain", "CmdAlt", "CmdShiftAlt"}
        shift = {"Shift", "CmdShift", "ShiftPlain", "CmdShiftPlain", "CmdShiftAlt"}
        alt = {"AltNoCmd", "CmdAlt", "CmdShiftAlt"}
        _KEYMAP = {}
        global _KEYNAMES
        for m in re.finditer(r"\{\s*Act::(\w+)\s*,\s*ImGuiKey_(\w+)\s*,\s*Mod::(\w+)\s*,\s*\"[^\"]*\"\s*,\s*\"([^\"]*)\"", src):
            act, key, mod, nm = m.groups()
            _KEYNAMES[act] = nm.lower()
            parts = (["MODKEY"] if mod in cmd else []) + (["Alt"] if mod in alt else []) + \
                    (["Shift"] if mod in shift else []) + [names.get(key, key)]
            _KEYMAP[act] = "+".join(parts)
    return _KEYMAP

def hint_of(arg):
    if arg is None or arg == "nullptr": return None
    arg = arg.strip()
    km = re.match(r"^Keymap::Text\(\s*(?:Keymap::)?Act::(\w+)\s*\)$", arg)
    if km:
        return keymap_rows().get(km.group(1))   # the hint the keymap row draws, checked like a typed one
    if arg.startswith("MODKEY"):
        lit = re.findall(r'"([^"]*)"', arg)
        return "MODKEY" + "".join(lit)
    mm = re.match(r'^"([^"]*)"$', arg)
    return mm.group(1) if mm else None   # computed hint: not checked

ITEM_RX = re.compile(r"MenuParts::(Item|Check|SubMenu)\(")
class Item:
    def __init__(self, kind, label, hint, block, line, has_hint=False, hidden=False):
        self.kind, self.label, self.hint, self.block, self.line = kind, label, hint, block, line
        self.has_hint, self.hidden = has_hint, hidden
        self.typed = False   # the hint is a typed string, not Keymap::Text(Act)   # any hint argument (even computed); drawn only on a lone `if`

def rank_of(label):
    if label is None: return None
    for r, rx in RANKS:
        if rx.match(label): return r
    return None

def path_of(b):
    p = []
    while b is not None:
        p.append(b)
        b = b.parent
    return p[::-1]

def exclusive(a, b):
    pa, pb = path_of(a), path_of(b)
    for x, y in zip(pa, pb):
        if x is not y:
            return x.chain == y.chain
    return False

PLUGIN_GUARD = re.compile(r"!\s*Platform::PluginModeActive\(\)\s*&&")
OWN_IF = re.compile(r"(?:else\s+)?if\s*\(\s*!?\s*$")
def hidden_item(m, b, stop, chains, at):
    """True when the row is left out on some condition instead of greyed: it sits under a lone `if` (no else, so
    not one of the menu's variants for what was clicked), or its own `if` tests something besides the row."""
    p = b
    while p is not None and p is not stop:
        # a lone `if` whose block ends in `return;` is a variant too: the rest of the menu is its else (the piano
        # roll's empty-stretch menu returns before the note / clip rows)
        early = p.end is not None and re.search(r"\breturn\b[^;{}]*;\s*$", m[p.start + 1:p.end])
        if re.match(r"(?:else\s+)?if\b", p.header) and chains.get(p.chain, 0) == 1 and not p.header.startswith("else") \
                and not early:
            return True
        p = p.parent
    k = max(m.rfind(";", 0, at), m.rfind("{", 0, at), m.rfind("}", 0, at))
    lead = OWN_IF.sub("", m[k + 1:at].strip()).strip()
    # Left out inside a DAW is allowed: the whole app is in plugin mode, not this click, and
    # tools/plugin/plugin_mode_audit.py requires deferred items to be hidden there.
    lead = PLUGIN_GUARD.sub("", lead).strip()
    lead = OWN_IF.sub("", lead).strip()
    return bool(re.search(r"\bif\b|&&|\|\||\?", lead))

def collect(src, m, blocks, region_start, region_end, region_block):
    starts = [b.start for b in blocks]
    chains = {}
    for b in blocks: chains[b.chain] = chains.get(b.chain, 0) + 1
    stop = region_block if region_block is not None else blocks[0]
    def innermost(pos):
        best = blocks[0]
        for b in blocks[1:]:
            if b.start < pos < (b.end or 0) and b.start >= best.start:
                best = b
        return best
    # submenu bodies: items inside them belong to the submenu, not this menu
    for mm in re.finditer(r"MenuParts::SubMenu\(|ImGui::BeginMenu\(", m):
        close = match_paren(m, mm.end() - 1)
        k = close + 1
        while k < len(m) and m[k] in " \t\r\n)": k += 1
        if k < len(m) and m[k] == "{":
            for b in blocks:
                if b.start == k: b.submenu = True
    items = []
    for mm in ITEM_RX.finditer(m, region_start, region_end):
        kind = mm.group(1)
        op = mm.end() - 1
        cl = match_paren(m, op)
        b = innermost(mm.start())
        skip, p = False, b
        while p is not None:
            if p.submenu: skip = True
            p = p.parent
        if skip: continue
        if region_block is not None and region_block not in path_of(b): continue
        args = split_args(src, m, op, cl)
        label = label_of(args[0]) if args else None
        hint = hint_of(args[1]) if kind == "Item" and len(args) > 1 else None
        typed = hint is not None and not args[1].strip().startswith("Keymap::Text")
        has_hint = kind == "Item" and len(args) > 1 and args[1].strip() not in ("nullptr", "NULL", '""')
        items.append(Item(kind, label, hint, b, src.count("\n", 0, mm.start()) + 1, has_hint,
                          hidden_item(m, b, stop, chains, mm.start())))
        items[-1].typed = typed
    return items

def enclosing(blocks, pos):
    best = blocks[0]
    for b in blocks[1:]:
        if b.start < pos < (b.end or 0) and b.start >= best.start:
            best = b
    return best

def popup_regions(src, m, blocks):
    """(id, items) for each registered popup call found in this file."""
    found = []
    for fn in BEGINS:
        # `Begin("##a")`, or `Begin(cond ? "##a" : "##b")`: two menus, one body (each is checked)
        for mm in re.finditer(re.escape(fn) + r'\(\s*(?:[\w.\->!]+\s*\?\s*)?"([^"]+)"(?:\s*:\s*"([^"]+)")?', src):
          for pid in [g for g in mm.groups() if g]:
              if pid not in MENUS and not re.search(r"ctx|context", pid, re.I):
                  continue
              if mm.start() >= len(m) or m[mm.start()] == " ": continue  # inside a comment
              op = src.index("(", mm.start() + len(fn) - 1)
              cl = match_paren(m, op)
              k = cl + 1
              while k < len(m) and m[k] in " \t\r\n": k += 1
              scope = enclosing(blocks, mm.start())
              # `if (Begin...)` then `{`: the body is that block. `if (!Begin...) return;`: rest of the enclosing scope.
              if k < len(m) and m[k] == ")":
                  k += 1
                  while k < len(m) and m[k] in " \t\r\n": k += 1
              if k < len(m) and m[k] == "{":
                  body = next((b for b in blocks if b.start == k), None)
                  items = collect(src, m, blocks, body.start, body.end, body)
              else:
                  items = collect(src, m, blocks, cl, scope.end, scope if scope.id else None)
              found.append((pid, mm.start(), items))
    return found

def function_items(src, m, blocks, fname):
    mm = re.search(r"\b" + re.escape(fname) + r"\s*\([^;{]*\)\s*(?:const\s*)?\{", m)
    if not mm: return None
    k = mm.end() - 1
    body = next(b for b in blocks if b.start == k)
    return collect(src, m, blocks, body.start, body.end, body)

# ---------------------------------------------------------------- rules
def check_menu(name, items):
    out = []
    n = len(items)
    for i, a in enumerate(items):
        ra = rank_of(a.label)
        if a.label is not None:
            for rx, advice in WORDING:
                if rx.match(a.label):
                    out.append(f"{name}: wording: \"{a.label}\" ({advice})")
            for rx, ok, canon in HINTS:
                if a.kind == "Item" and rx.match(a.label) and a.hint is not None and a.hint not in ok:
                    out.append(f"{name}: hint: \"{a.label}\" shows {a.hint}, canonical is {canon}")
        # A typed hint the keymap already has: the menu must read the row, so the two can't drift apart.
        # Only a row for the same action counts (same chord and the keymap's name inside the label), so the advice
        # names the one row to read.
        if a.kind == "Item" and a.typed and a.label:
            acts = sorted(k for k, v in keymap_rows().items()
                          if v == a.hint and _KEYNAMES.get(k) and _KEYNAMES[k] in a.label.lower())
            if acts:
                out.append(f"{name}: typed: \"{a.label}\" types {a.hint}: use Keymap::Text(Act::{acts[0]})")
        if a.kind == "Item" and a.hint and re.match(r"^(Cmd|Ctrl)\+", a.hint):
            out.append(f"{name}: hint: \"{a.label}\" has literal {a.hint}: write MODKEY \"+...\"")
        for b in range(i + 1, n):
            c = items[b]
            if exclusive(a.block, c.block): continue
            rc = rank_of(c.label)
            if ra == 95 and a.label is not None:
                out.append(f"order: {name}: \"{c.label or '?'}\" comes after \"{a.label}\" (Settings is last)")
            elif ra == 90 and a.label is not None and rc != 95:
                out.append(f"order: {name}: \"{c.label or '?'}\" comes after \"{a.label}\" (Delete is last, only Settings may follow)")
            elif ra is not None and rc is not None and ra > rc and ra not in (90, 95):
                out.append(f"order: {name}: \"{c.label}\" should come before \"{a.label}\"")
        if a.kind == "Item" and a.label is not None and not a.has_hint:
            for rx, ok, canon in HINTS:
                if rx.match(a.label):
                    out.append(f"{name}: key: \"{a.label}\" shows no shortcut (canonical {canon})")
        if a.hidden:
            out.append(f"{name}: hidden: \"{a.label or '?'}\" is left out when it can't be used: grey it (enabled = false)")
    # size: the most rows one variant shows (rows in exclusive branches are different menus for different clicks)
    most = max((sum(1 for c in items if c is a or not exclusive(a.block, c.block)) for a in items), default=0)
    if most > MAX_ROWS:
        out.append(f"size: {name}: {most} rows at once (at most {MAX_ROWS}; put families in submenus)")
    # dedupe, keep order
    seen, res = set(), []
    for o in out:
        if o not in seen:
            seen.add(o); res.append(o)
    return res

def scan():
    """-> (menus: {key: (file, line, name, [labels])}, violations: [str], registry problems: [str])"""
    menus, viol, prob = {}, [], []
    seen_ids = set()
    for f in sorted((ROOT / "src").rglob("*")):
        if f.suffix not in (".cpp", ".h", ".mm"): continue
        rel = str(f.relative_to(ROOT))
        src = f.read_text(errors="ignore")
        if "MenuParts::" not in src and "BeginPickerMenu" not in src: continue
        m = mask(src)
        blocks = blocks_of(m)
        for pid, pos, items in popup_regions(src, m, blocks):
            line = src.count("\n", 0, pos) + 1
            if pid not in MENUS:
                prob.append(f"registry: {rel}:{line}: popup \"{pid}\" looks like a context menu but is not in MENUS (context_menu_order.py)")
                continue
            seen_ids.add(pid)
            key = f"{rel}::{pid}"
            # the same id opened twice in one file (two call sites) is one menu: keep the larger
            if key in menus and len(menus[key][3]) >= len(items): continue
            menus[key] = (rel, line, MENUS[pid], items)
        for fid, (ffile, fname, desc) in FRAGMENTS.items():
            if rel != ffile: continue
            items = function_items(src, m, blocks, fname)
            if items is None:
                prob.append(f"registry: {rel}: function {fname} is gone (update FRAGMENTS)")
                continue
            seen_ids.add(fid)
            ln = re.search(r"\b" + fname + r"\s*\(", src).start()
            menus[f"{rel}::{fname}"] = (rel, src.count("\n", 0, ln) + 1, desc, items)
    for pid in MENUS:
        if pid not in seen_ids:
            prob.append(f"registry: popup \"{pid}\" is in MENUS but no longer found in src (remove it)")
    # Every right-click root the menu-alive scan finds (it follows the right mouse click, not the id's spelling)
    # must be ordered here too, or be exempt there as not a verb menu.
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    try:
        import menu_alive_coverage as mac
        for pid, where in sorted(mac.roots().items()):
            if pid not in MENUS and pid not in FRAGMENTS and pid not in mac.EXEMPT:
                prob.append(f"registry: right-click menu \"{pid}\" ({where}) is not in MENUS (context_menu_order.py)")
    except Exception as e:  # the sibling scan failing must not hide the order lint
        prob.append(f"registry: menu_alive_coverage roots() failed: {e}")
    for fid in FRAGMENTS:
        if fid not in seen_ids:
            prob.append(f"registry: fragment {fid} not found")
    for key, (rel, line, name, items) in sorted(menus.items()):
        for v in check_menu(f"{name} [{rel}]", items):
            viol.append(v)
    global SAME_DIFF
    SAME_DIFF = []
    by_id = {}
    for key, (rel, line, name, items) in menus.items():
        pid = key.split("::", 1)[1]
        fid = next((f for f, (ff, fn, _) in FRAGMENTS.items() if ff == rel and fn == pid), pid)
        by_id[fid] = (name, items)
    for a, b, what in SAME:
        if a not in by_id or b not in by_id:
            prob.append(f"registry: SAME pair {a} / {b} not found"); continue
        la = {i.label for i in by_id[a][1] if i.label}; lb = {i.label for i in by_id[b][1] if i.label}
        if la != lb:
            viol.append(f"same: {by_id[a][0]} and {by_id[b][0]} are the menu for {what} but list different rows")
            SAME_DIFF.append(f"{by_id[a][0]} only: {', '.join(sorted(la - lb)) or '-'} | {by_id[b][0]} only: {', '.join(sorted(lb - la)) or '-'}")
    return menus, viol, prob

SAME_DIFF = []
def table(menus):
    rows = ["| Menu | Where | Items, top to bottom |", "|---|---|---|"]
    for key, (rel, line, name, items) in sorted(menus.items(), key=lambda kv: (kv[1][0], kv[1][1])):
        parts = []
        for it in items:
            lab = it.label if it.label is not None else "(computed)"
            if it.kind == "SubMenu": lab += " >"
            elif it.kind == "Check": lab += " [x]"
            if it.hint: lab += f" `{it.hint}`"
            parts.append(lab)
        rows.append(f"| {name} | `{rel}:{line}` | {' / '.join(parts) if parts else '(items drawn by helper)'} |")
    return "\n".join(rows)

def main():
    menus, viol, prob = scan()
    if "--table" in sys.argv:
        print(table(menus)); return 0
    new = [v for v in viol if v not in NO_KEY]
    stale = sorted(set(NO_KEY) - set(viol))
    for p in prob: print("CONTEXT-MENU " + p)
    for v in new: print("CONTEXT-MENU " + v)
    for s in stale: print("CONTEXT-MENU NO_KEY entry matches no row any more (delete it): " + s)
    if "-v" in sys.argv:
        for d in SAME_DIFF: print("context-menu same: " + d)
    print(f"context-menu order: {len(menus)} menus, {len(new)} violations ({len(viol) - len(new)} allowed without a key)")
    return 1 if new or prob or stale else 0

if __name__ == "__main__":
    sys.exit(main())
