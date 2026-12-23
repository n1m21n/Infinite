#!/usr/bin/env python3
"""Every action a person can take in Infinite, read from the source: keys, menu rows, panel buttons, mouse tools
and the fields a patch saves. Used by coverage.py. Each action is (id, department, source, label, where)."""
import pathlib, re

ROOT = pathlib.Path(__file__).resolve().parents[2]
APP = ROOT / "src/app"

DEPARTMENTS = [
    "nodes", "modulation", "field", "view2d", "scene3d", "mesh", "materials", "animation", "simulation",
    "pianoroll", "timeline", "session", "mixer", "drums", "instruments", "analysis", "curves", "performance",
    "render", "live", "files", "window"]

# Which department a source file's controls belong to. First match wins.
FILES = [
    (r"View2D", "view2d"), (r"View3D|Viewport|EditMesh|Gizmo", "scene3d"), (r"FieldPatcher|FieldCode|Field", "field"),
    (r"PianoRoll", "pianoroll"), (r"ArrangeSession", "session"), (r"ArrangeRender|MixerRender", "render"),
    (r"Arrange", "timeline"), (r"Mixer", "mixer"), (r"Drum|SampleStudio|Sampler", "drums"),
    (r"CurveEditor", "curves"), (r"Perf|Present|Show", "performance"), (r"ModMatrix|ModWidgets|Modul", "modulation"),
    (r"Library|Templates|Browser|FilePicker|Settings|CliSetup|DawPlugin|Extension|HostSlots", "files"),
    (r"Plugin|Vst|Synth|Audio", "instruments"), (r"Material|Texture", "materials"), (r"Bone|Rig|Pose|Anim", "animation"),
    (r"StageMenuBar|StageLibrary|Theme|Notice|Help|History|Find|Chat|Terminal|Minimap|Diagnos|CookOverlay", "window"),
]
AREAS = {"Canvas": "nodes", "Transport": "timeline", "Performance": "performance", "Panels": "window", "App": "window",
         "File": "files", "Timeline": "timeline", "Sample Studio": "drums", "Curve Editor": "curves", "2D View": "view2d",
         "3D View": "scene3d", "Musical Typing": "instruments", "Chat": "window"}
RECORDS = {"NodeRecord": "nodes", "CableRecord": "nodes", "ModRecord": "modulation", "PaletteRecord": "modulation",
           "ExprRecord": "modulation", "GlobalRecord": "modulation", "PerfRecord": "performance", "PerfTarget": "performance",
           "HostParamRecord": "live", "PerfLayoutRecord": "performance", "TransportRecord": "timeline",
           "GestureRecord": "modulation", "ClipRecord": "timeline", "SceneRecord": "session", "StreamRecord": "timeline",
           "TrackGroupRecord": "timeline", "MarkerRecord": "timeline", "ArrangeSettingsRecord": "timeline",
           "ViewportRecord": "window"}
PLUMBING = re.compile(r"line$|Line$|Lines$|^has[A-Z]|legacy|nextId|nextNoteId|^uid$|Ref$|^dstKey$|^id$|revision")
CONTROL = re.compile(r'\b(?:MenuParts::(?:Item|DangerItem|QuietItem|Check|Choice)|ActionButton|TextButton|Toggle|Chip\w*|'
                     r'IconButton|GlyphButton|Pill\w*|Segmented)\(')
STR = re.compile(r'\b(?:L|T|TR|_)\(\s*"((?:[^"\\]|\\.)+)"')


def department(name, default="nodes"):
    for pattern, dept in FILES:
        if re.search(pattern, name):
            return dept
    return default


def call_text(text, start):
    """The argument text of the call opening at `start` (just past the bracket)."""
    depth, i = 1, start
    while i < len(text) and depth and i - start < 700:
        depth += {"(": 1, ")": -1}.get(text[i], 0)
        i += 1
    return text[start:i]


def keys():
    text = (APP / "ui/design/Keymap.h").read_text()
    for act, area, label in re.findall(r'\{\s*Act::(\w+)\s*,[^"\n]*"([^"]*)"\s*,\s*"([^"]*)"', text):
        dept = AREAS.get(area, "window")
        if act.endswith("Alt") or act.endswith("Pad"):
            continue  # a second chord for the same action
        yield (f"key.{act}", dept, "key", label, "Keymap.h")


def controls():
    for path in sorted(APP.rglob("*.cpp")):
        if "selftest" in str(path) or re.search(r"Test|SelfCheck|Census", path.name):
            continue
        text = path.read_text(errors="ignore")
        for m in CONTROL.finditer(text):
            args = call_text(text, m.end())
            first = re.split(r",(?![^(]*\))", args, maxsplit=1)[0]
            kind = "menu" if "MenuParts" in m[0] else "button"
            for label in STR.findall(first):
                yield (f"{kind}.{path.stem}.{label}", department(path.stem), kind, label, path.name)
    # Menus built from name tables in the 2D View.
    menus = (APP / "panels/View2DMenus.cpp").read_text(errors="ignore")
    for table in re.finditer(r'const char\*\s*k(\w+)\[\]\s*=\s*\{([^}]*)\}', menus):
        for label in re.findall(r'"([^"]+)"', table[2]):
            yield (f"menu.View2DMenus.{table[1]}.{label}", "view2d", "menu", label, "View2DMenus.cpp")


def enums():
    """Mouse tools and modes that live in an enum: (header, enum, department)."""
    for path, enum, dept in MOUSE:
        text = (ROOT / path).read_text(errors="ignore")
        m = re.search(r"enum(?: class)? " + enum + r"\b[^{]*\{([^}]*)\}", text)
        if not m:
            continue
        body = re.sub(r"//[^\n]*", "", m[1])
        for word in re.findall(r"\b([A-Za-z]\w+)\b\s*(?:=\s*[-\w]+)?\s*(?:,|$)", body.strip()):
            if not re.search(r"Count$|None$|^kNum", word):
                yield (f"tool.{enum}.{word}", dept, "tool", word, path.split("/")[-1])


def saved():
    text = re.sub(r"//[^\n]*", "", (ROOT / "src/core/Patch.h").read_text())
    for name, dept in RECORDS.items():
        m = re.search(r"struct " + name + r"\s*\{(.*?)\n   \};", text, re.S)
        for decl in re.findall(r"^\s*(?!static|struct|enum)[\w:<>,\s]+?\s+(\w+\s*(?:=[^,;]+)?(?:,\s*\w+\s*(?:=[^,;]+)?)*);", m[1] if m else "", re.M):
            for field in re.findall(r"(\w+)\s*(?:=[^,;]+)?(?:,|$)", decl):
                if not PLUMBING.search(field):
                    yield (f"saved.{name[:-6] if name.endswith('Record') else name}.{field}", dept, "saved", field, "Patch.h")


MOUSE = []


def load_mouse():
    MOUSE[:] = [tuple(row.split()) for row in (ROOT / "tools/api/tools.txt").read_text().splitlines()
                if row.strip() and not row.startswith("#")]


def every():
    load_mouse()
    seen = {}
    for source in (keys(), controls(), enums(), saved()):
        for action in source:
            seen.setdefault(action[0], action)
    return list(seen.values())


if __name__ == "__main__":
    for a in every():
        print("\t".join(a))
