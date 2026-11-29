#!/usr/bin/env python3
"""Menu lint: right-click menus and submenus hold verbs, never value fields.

A slider, drag, input or checkbox-with-value inside a context menu (or any MenuParts::SubMenu) is a second copy of an
inspector, drawn at menu size with its label on the wrong side (owner review 2026-11-17: the clip menu's Colour
Grade). Values live in the inspector; the menu offers the verb that opens it. Colour dots (ColourChip::Dots /
TintDots) are fine. A menu that calls a same-file helper drawing a field holds that field too.

No baseline: every menu holds zero fields (2026-11-28, the last 44 moved to inspectors, dialogs or choice lists).
Exit 1 on any field inside a menu.
"""
import json, pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
OPEN = re.compile(r'MenuParts::SubMenu\(|MenuParts::BeginContextItem\(|MenuParts::BeginPopup\("[^"]*(?:ctx|Ctx|Menu|menu)[^"]*"\)')
VALUE = re.compile(r'\b(?:ImGui::(?:Slider\w+|Drag\w+|Input\w+|ColorEdit\d|ColorPicker\d|ColorButton)|'
                   r'FieldWell::(?:Slider|Input\w*)|'
                   r'Arrange(?:SliderFloat|DragFloat|TickField)|tickField)\s*\(')
# A menu that calls a helper of the same file which draws a value field holds that field too (the piano roll's
# NoteField / ClipField rows, menu inventory 2026-11-28). Followed two calls deep.
CALL = re.compile(r'\b([A-Z][A-Za-z0-9_]*)\s*\(')
# Popups that are small forms on purpose (a dialog, not a menu): id -> why.
ALLOW = {"##arrangeRenderPopup": "render settings popover"}


def bodies(src):
    """name -> body of each function defined in this file (first definition wins)."""
    out = {}
    for m in re.finditer(r'\b(?:void|bool|float|int|auto|static\s+\w+)\s+([A-Z][A-Za-z0-9_]*)\s*\([^;{}]*\)\s*(?:const\s*)?\{', src):
        out.setdefault(m.group(1), block(src, m.end() - 1))
    return out


def helper_fields(body, defs, depth=2, seen=None):
    """(helper, widget) for value fields drawn by same-file helpers this body calls."""
    seen = set() if seen is None else seen
    hits = []
    for c in dict.fromkeys(CALL.findall(body)):
        if c in seen or c not in defs:
            continue
        seen.add(c)
        for v in VALUE.finditer(defs[c]):
            hits.append((c, v.group(0).rstrip('(').strip()))
            break
        if depth > 1:
            hits += helper_fields(defs[c], defs, depth - 1, seen)
    return hits


sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import context_menu_order as cmo  # its comment / string mask, so braces in literals don't end a block
_MASK = {}


def block(src, at):
    """The text of the { ... } block that follows position `at` (the if-body of the opener)."""
    # Keyed by the text, not id(src): ids are reused once a file's text is freed, which handed one file another's mask.
    m = _MASK.get(src) or _MASK.setdefault(src, cmo.mask(src))
    i = m.find("{", at)
    if i < 0:
        return ""
    semi = m.find(";", at)
    if 0 <= semi < i:
        # `if (!Begin...) continue;` / `return;`: no body block, the menu runs to the end of the enclosing block
        depth = 0
        for j in range(semi, len(m)):
            if m[j] == "{": depth += 1
            elif m[j] == "}":
                depth -= 1
                if depth < 0:
                    return src[semi:j]
        return ""
    depth = 0
    for j in range(i, len(m)):
        if m[j] == "{": depth += 1
        elif m[j] == "}":
            depth -= 1
            if depth == 0:
                return src[i:j]
    return ""


def opener(src, at):
    """A stable name for the menu: its opener call as written, e.g. MenuParts::SubMenu(L("Viewport"))."""
    end = src.find("\n", at)
    return re.sub(r"\s+", " ", re.sub(r"//.*", "", src[at:end])).strip().rstrip("{").strip()


hits = []   # (key, where, message)
n = 0
defs_of = {}
for f in sorted((ROOT / "src/app").rglob("*.cpp")):
    src = f.read_text(errors="ignore")
    rel = str(f.relative_to(ROOT))
    for m in OPEN.finditer(src):
        if any(k in src[m.start():m.start() + 80] for k in ALLOW):
            continue
        n += 1
        body = block(src, m.end())
        line = src.count("\n", 0, m.start()) + 1
        key = f"{rel}: {opener(src, m.start())}"
        for v in VALUE.finditer(body):
            hits.append((key, f"{rel}:{src.count(chr(10), 0, src.find(body) + v.start()) + 1}", f"{v.group(0).rstrip('(').strip()} inside a menu"))
        defs = defs_of.setdefault(f, bodies(src))
        for helper, w in helper_fields(body, defs):
            hits.append((key, f"{rel}:{line}", f"the menu calls {helper}(), which draws {w}"))
for fid, (ffile, fname, desc) in cmo.FRAGMENTS.items():
    src = (ROOT / ffile).read_text(errors="ignore")
    defs = bodies(src)
    if fname not in defs:
        continue
    n += 1
    body, key = defs[fname], f"{ffile}: {fname}()"
    for v in VALUE.finditer(body):
        hits.append((key, ffile, f"{fname}() is a menu and draws {v.group(0).rstrip('(').strip()}"))
    for helper, w in helper_fields(body, defs):
        hits.append((key, ffile, f"the menu {fname}() calls {helper}(), which draws {w}"))
hits = list(dict.fromkeys(hits))
count = {}
for key, _, _ in hits:
    count[key] = count.get(key, 0) + 1
print(f"menu lint: {n} menus checked, {len(hits)} value field(s) inside menus")
for key, where, msg in hits:
    print(f"  {where}: {msg}: move the value to the inspector, offer a verb here")
sys.exit(1 if hits else 0)
