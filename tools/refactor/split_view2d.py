#!/usr/bin/env python3
"""Split src/app/panels/View2DPanel.cpp into per-area translation units.

The 19k-line anonymous namespace becomes namespace app::v2d: types, variables (made inline), templates and inline
functions go to View2DInternal.h in their original order, every other function leaves a prototype there and its body
moves to the area file its section marker names. The rest of the file splits at fixed top-level boundaries.
"""
import re, sys, pathlib

ROOT = pathlib.Path(sys.argv[1])
SRC = ROOT / "src/app/panels/View2DPanel.cpp"
OUT = ROOT / "src/app/panels"
lines = SRC.read_text().split("\n")
L = lambda a, b: lines[a - 1:b]          # 1-based inclusive


def find_line(pred, start=1):
    for i in range(start, len(lines) + 1):
        if pred(lines[i - 1]):
            return i
    sys.exit("line not found")


ANON_OPEN = find_line(lambda s: s == "namespace", 84)            # 'namespace' then '{'
assert lines[ANON_OPEN] == "{"
ANON_CLOSE = find_line(lambda s: s.startswith("// ---- History across the patch's undo stack")) - 1
while lines[ANON_CLOSE - 1].strip() != "}":
    ANON_CLOSE -= 1
APP_OPEN = find_line(lambda s: s == "namespace app")
INCLUDES = [s for s in L(1, APP_OPEN - 1) if s.startswith("#include")]
PREAMBLE = L(APP_OPEN + 2, ANON_OPEN - 1)                         # forward decls, usings, globals


# ---- scanner over the anonymous namespace body -------------------------------------------------------------------
body = "\n".join(L(ANON_OPEN + 2, ANON_CLOSE - 1)) + "\n"
body_first_line = ANON_OPEN + 2


def mask(text):
    """Text with comments, strings and chars replaced by spaces (same length), for depth counting."""
    out = list(text)
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            for k in range(i, j): out[k] = " "
            i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2) + 2
            for k in range(i, j):
                if out[k] != "\n": out[k] = " "
            i = j
        elif c == '"' or c == "'":
            j = i + 1
            while text[j] != c:
                j += 2 if text[j] == "\\" else 1
            for k in range(i + 1, j): out[k] = " "
            i = j + 1
        else:
            i += 1
    return "".join(out)


m = mask(body)
items = []          # (kind, text, startline)
i, n = 0, len(body)
pending_comment_start = None


def line_of(pos):
    return body_first_line + body.count("\n", 0, pos)


while i < n:
    # skip whitespace
    while i < n and body[i] in " \t\n":
        i += 1
    if i >= n:
        break
    if body.startswith("//", i) or body.startswith("/*", i):
        j = body.find("\n", i) if body.startswith("//", i) else body.find("*/", i) + 2
        items.append(("comment", body[i:j], line_of(i)))
        i = j
        continue
    start = i
    depth_p = depth_b = 0
    first_brace = None
    eq_before_brace = False
    while True:
        c = m[i]
        if c == "(" or c == "[": depth_p += 1
        elif c == ")" or c == "]": depth_p -= 1
        elif c == "=" and depth_p == 0 and depth_b == 0 and first_brace is None and m[i + 1] != "=" and m[i - 1] not in "=!<>":
            eq_before_brace = True
        elif c == "{":
            if depth_b == 0 and depth_p == 0 and first_brace is None:
                first_brace = i
            depth_b += 1
        elif c == "}":
            depth_b -= 1
            if depth_b == 0 and depth_p == 0:
                head = m[start:first_brace]
                typey = re.match(r"\s*(template\s*<.*?>\s*)?(struct|class|enum|union)\b", head, re.S)
                if not typey and not eq_before_brace:
                    i += 1
                    break   # a function body ends the item
        elif c == ";" and depth_p == 0 and depth_b == 0:
            i += 1
            break
        i += 1
    # a trailing same-line comment belongs to the item
    j = i
    while j < n and body[j] in " \t":
        j += 1
    if body.startswith("//", j):
        i = body.find("\n", j)
    text = body[start:i]
    mt = m[start:i]
    if first_brace is not None and mt.rstrip().endswith("}") and not re.match(r"\s*(template\s*<.*?>\s*)?(struct|class|enum|union)\b", mt[: first_brace - start], re.S) and not eq_before_brace:
        kind = "func"
    else:
        kind = "decl"
    items.append((kind, text, line_of(start), first_brace - start if first_brace is not None else None, mt))


# ---- classify -----------------------------------------------------------------------------------------------------
SECTIONS = [  # marker text start -> file
    (None, "View2DCore.cpp"),
    ("// ---- widgets", "View2DWidgets.cpp"),
    ("// ---- paint tools", "View2DPaint.cpp"),
    ("// ---- canvas", "View2DCanvas.cpp"),
    ("// ---- vector and text tools", "View2DVector.cpp"),
    ("// ---- text ---", "View2DText.cpp"),
    ("// ---- the pixel tools' context bar", "View2DBars.cpp"),
    ("// ---- header and status", "View2DLayers.cpp"),
    ("// ---- effect stack", "View2DEffects.cpp"),
    ("// ---- deferred actions", "View2DMenus.cpp"),
]
files = {f: [] for _, f in SECTIONS}
cur = SECTIONS[0][1]
header = []
pending = []        # comments waiting for the next item
# ui-content regions (tools/design/kit.py) span several items; items scatter to files, so each file re-opens and
# closes the region around its own run of items from it.
region = None
open_region = {}


def put(dest, key, chunks):
    if open_region.get(key) != region:
        if open_region.get(key) is not None:
            dest.append("   // ui-content-end")
        if region is not None:
            dest.append(region)
        open_region[key] = region
    dest += chunks


def close(dest, key):
    if open_region.get(key) is not None:
        dest.append("   // ui-content-end")
        open_region[key] = None


def strip_defaults(params):
    out, depth, k, cut = [], 0, 0, None
    res = []
    seg_start = 0
    i = 0
    s = params
    while i < len(s):
        c = s[i]
        if c in "([{<": depth += 1
        elif c in ")]}>": depth -= 1
        elif c == "=" and depth == 0 and cut is None:
            cut = i
        elif c == "," and depth == 0:
            res.append(s[seg_start:cut if cut is not None else i].rstrip())
            seg_start, cut = i, None
        i += 1
    res.append(s[seg_start:cut if cut is not None else len(s)].rstrip())
    return "".join(res)


for it in items:
    kind, text = it[0], it[1]
    if kind == "comment" and "ui-content-begin" in text:
        region = "   " + text.strip()
        continue
    if kind == "comment" and "ui-content-end" in text:
        region = None
        continue
    if kind == "comment":
        for marker, f in SECTIONS[1:]:
            if text.startswith(marker):
                cur = f
        pending.append(text)
        continue
    fb, mt = it[3], it[4]
    if kind == "func":
        head = text[:fb]
        mhead = mt[:fb]
        inline_here = re.match(r"\s*(template\b|inline\b|constexpr\b|auto\b|static\s+inline\b|static\s+constexpr\b)", mhead) is not None
        # declarator: identifier before the first top-level '('
        p = mhead.find("(")
        name_m = re.search(r"([\w:~]+|operator\s*\S+)\s*$", mhead[:p])
        member = name_m is not None and "::" in name_m.group(1)
        if inline_here:
            put(header, "h", pending + [text])
            pending = []
            continue
        # matching ')' of the parameter list
        d, q = 0, p
        while True:
            if mhead[q] == "(": d += 1
            elif mhead[q] == ")":
                d -= 1
                if d == 0: break
            q += 1
        params_m = mhead[p + 1:q]
        params_t = head[p + 1:q]
        tail = head[q + 1:]
        tail_clean = re.sub(r"//.*", "", tail).rstrip()
        lead = head[:p + 1]
        lead_def = re.sub(r"^(\s*)static\s+", r"\1", lead)
        if not member:
            header.append(re.sub(r"^(\s*)static\s+", r"\1", lead) + params_t + ")" + tail_clean + ";")
        # defaults stripped in the definition (positions from the masked copy)
        stripped = strip_defaults(params_m)
        # rebuild using original text where kept: keep masked-length alignment by re-cutting original
        keep, depth, cutting, seg = [], 0, False, []
        for a, b in zip(params_m, params_t):
            if a in "([{<": depth += 1
            elif a in ")]}>": depth -= 1
            if a == "=" and depth == 0: cutting = True
            elif a == "," and depth == 0: cutting = False
            if not cutting: keep.append(b)
        params_def = re.sub(r"[ \t]+(,|$)", r"\1", "".join(keep))
        put(files[cur], cur, pending + [lead_def + params_def + ")" + tail + text[fb:]])
        pending = []
    else:
        mtext = mt
        is_type = re.match(r"\s*(template\s*<.*?>\s*)?(struct|class|enum|union)\b", mtext, re.S)
        is_using = re.match(r"\s*(using|typedef|namespace|static_assert)\b", mtext)
        is_const = re.match(r"\s*(\[\[[^\]]*\]\]\s*)?(static\s+)?(constexpr|const|inline|extern)\b", mtext)
        if is_const and re.match(r"\s*const\s+[\w:<>]+\s*\*(?!\s*const)", mtext):
            is_const = None   # a pointer to const is itself a variable
        p = mtext.find("(")
        eq = mtext.find("=")
        proto = (p >= 0 and (eq < 0 or eq > p) and "{" not in mtext[:p] and re.search(r"\)\s*(const)?\s*(noexcept)?\s*;", mtext)
                 and re.match(r"\s*[\w:<>,\s\*&\[\]]+\s[\*&]*\w+\s*\(", mtext))
        if is_type or is_using or is_const or proto:
            if proto:
                text = re.sub(r"^(\s*)static\s+", r"\1", text)
            put(header, "h", pending + [text])
        else:
            t = re.sub(r"^(\s*)static\s+", r"\1", text)
            t = re.sub(r"^(\s*)(\[\[[^\]]*\]\]\s*)?", lambda mm: mm.group(1) + (mm.group(2) or "") + "inline ", t, count=1)
            put(header, "h", pending + [t])
        pending = []
header += pending
close(header, "h")
for _f in files:
    close(files[_f], _f)

# ---- the rest of the file -----------------------------------------------------------------------------------------
REST0 = ANON_CLOSE + 1
PARITY = find_line(lambda s: s.startswith("int View2DPanelParityTests("))
while lines[PARITY - 2].startswith("//"):
    PARITY -= 1
SELF = find_line(lambda s: s.startswith("int View2DPanelSelfCheck("))
SELF_END = find_line(lambda s: s == "}", SELF)
APP_END = find_line(lambda s: s == "} // namespace app", SELF_END)
rest_hist = L(REST0, PARITY - 1)
rest_parity = L(PARITY, SELF - 1)
self_body = L(SELF + 2, SELF_END - 1)          # inside the braces
rest_tail = L(SELF_END + 1, len(lines))


def unstatic(block):
    return [re.sub(r"^static (bool (Is3DNode|ImportSvgInto)\()", r"\1", s) for s in block]


rest_hist = [s for s in unstatic(rest_hist) if s != "static bool Is3DNode(INode* n);"]
# V2DepthTick sits in a later anonymous namespace but View2DText calls it: give the definition v2d linkage.
# (V2PathStyle too: the self-check calls it.)
for _sig in ("   bool V2DepthTick(Scene2DNode* doc)", "   void V2PathStyle(const json& c, std::vector<Scene2DNode::Shape>& shapes)"):
    _d = rest_hist.index(_sig)
    _e = next(k for k in range(_d, len(rest_hist)) if rest_hist[k] == "   }")
    rest_hist = rest_hist[:_d] + ["}", "namespace v2d", "{"] + rest_hist[_d:_e + 1] + ["}", "namespace", "{"] + rest_hist[_e + 1:]
rest_parity = unstatic(rest_parity)
rest_tail = unstatic(rest_tail)

# self-check: cut at top-level statements nearest to every ~2600 lines where a '{' block starts
assert self_body[0].startswith("   int fails = 0;")
expect_end = next(k for k, s in enumerate(self_body) if s == "   };")
prologue = self_body[:expect_end + 1]
guard_end = next(k for k, s in enumerate(self_body) if k > expect_end and s == "   }")
stmts = self_body[guard_end + 1:]
CHUNK = int(sys.argv[2]) if len(sys.argv) > 2 else 2600


def cut_at(seq, ind, first=0):
    cuts = [0]
    for k, s in enumerate(seq):
        if k >= first and k - cuts[-1] >= CHUNK and (s.startswith(ind + "// ") or s == ind + "{") and seq[k - 1] == ind + "}":
            cuts.append(k)
    cuts.append(len(seq))
    return [seq[a:b] for a, b in zip(cuts, cuts[1:])]


# Helpers the whole self-check shares (picture, W/H, stroke): part 1 has them in place, later parts repeat them.
_h0 = next(k for k, s in enumerate(stmts) if s.startswith("   auto picture = [&](Scene2DNode* d) {"))
_h1 = next(k for k in range(_h0, len(stmts)) if stmts[k].startswith("   auto stroke = [&]("))
_h1 = next(k for k in range(_h1, len(stmts)) if stmts[k] == "   };") + 1
common = stmts[_h0:_h1] + ["   (void)picture;", "   (void)W;", "   (void)H;", "   (void)stroke;"]
UNUSED = {"      float lo[2], hi[2];": ["      (void)lo;", "      (void)hi;", "      (void)pixel;", "      (void)undoBack;", "      (void)about;", "      (void)red;", "      (void)green;", "      (void)W;", "      (void)H;"]}
# The parity block is one ~5900-line '{ }' with a shared prologue (helpers + W/H): split inside it and repeat the prologue.
p_open = next(k for k, s in enumerate(stmts) if s.startswith("   // Parity fixes against PhotoCraft")) + 1
assert stmts[p_open] == "   {"
p_close = next(k for k in range(p_open, len(stmts)) if stmts[k] == "   }")
inside = stmts[p_open + 1:p_close]
pro_end = next(k for k, s in enumerate(inside) if s == "      float lo[2], hi[2];") + 1
par_pro, par_body = inside[:pro_end], inside[pro_end:]
par_chunks = cut_at(par_body, "      ")
parts = []
for k, ch in enumerate(par_chunks):
    pro = [s.replace("static int sParFrame = 1 << 21;", f"static int sParFrame = (1 << 21) + {k} * (1 << 16);") for s in par_pro]
    pro += UNUSED["      float lo[2], hi[2];"]
    blk = ["   {"] + pro + ch + ["   }"]
    parts.append((stmts[:p_open] if k == 0 else []) + blk)
post = cut_at(stmts[p_close + 1:], "   ")
parts[-1] += post[0]
parts += post[1:]

HDR = "View2DInternal.h"
banner = "// Split out of View2DPanel.cpp (tools/refactor/split_view2d.py). Shared state lives in View2DInternal.h.\n"


def write(name, text):
    (OUT / name).write_text(text)
    print(f"{name}: {text.count(chr(10))} lines")


hdr = ["#pragma once", "// The 2D View's shared state and helpers: what was View2DPanel.cpp's anonymous namespace.",
       "// Types, variables and templates live here; function bodies live in the View2D*.cpp area files.", ""]
hdr += INCLUDES + ["", "namespace app", "{"]
hdr += [s for s in PREAMBLE if not re.match(r"^(bool|float|int|std::string|ImVec2) gView2D", s) and not s.startswith("using I18n")]
hdr += ["using I18n::L;", "using I18n::T;", "extern bool gView2DOpen;", "extern float gView2DHeight;", "extern int gView2DDock;",
        "extern float gView2DWidth;", "extern int gView2DDockBack;", "extern bool gView2DClaimedKeys;", "extern int gView2DMenuEdit;",
        "extern std::string gView2DTools;", "extern std::string gView2DSwatches;", "extern ImVec2 gView2DRectMin, gView2DRectMax;", ""]
hdr = [re.sub(r"^static (bool (Is3DNode|ImportSvgInto)\()", r"\1", s) for s in hdr]
hdr += ["namespace v2d", "{"] + ["\n".join(header)] + ["void V2PathStyle(const nlohmann::json& c, std::vector<Scene2DNode::Shape>& shapes);", "}", "using namespace v2d;", "} // namespace app", ""]
# Variables the declaration scan misses: 'struct X {...} sVar;' (one line or a block) and 'ImVec2 sVar(0, 0);'.
_h = "\n".join(hdr).split("\n")
for _i, _s in enumerate(_h):
    if re.match(r"^struct \w+ \{.*\} *s[A-Z]\w*.*;", _s) or re.match(r"^ImVec2 s[A-Z]\w*\(", _s):
        _h[_i] = "inline " + _s
    elif re.match(r"^\s*\} *s[A-Z]\w*.*;", _s):
        _j = next(j for j in range(_i, -1, -1) if re.match(r"^struct \w+", _h[j]))
        _h[_j] = "inline " + _h[_j]
write(HDR, "\n".join(_h))

for f, chunks in files.items():
    write(f, banner + f'#include "app/panels/{HDR}"\n\nnamespace app::v2d\n{{\n' + "\n\n".join(chunks) + "\n} // namespace app::v2d\n")

pre = [s for s in PREAMBLE if re.match(r"^(bool|float|int|std::string|ImVec2) gView2D", s)]
write("View2DHistory.cpp", banner + f'#include "app/panels/{HDR}"\n\nnamespace app\n{{\n' + "\n".join(rest_hist) + "\n} // namespace app\n")
selfcheck_files = []
for k, part in enumerate(parts):
    name = f"View2DSelfCheck{k + 1}.cpp"
    selfcheck_files.append(name)
    fn = [f"bool View2DPanelSelfCheckPart{k + 1}(Scene2DNode*& doc, int& fails)", "{"]
    fn += prologue[1:]
    if k > 0:
        fn += common
    fn += [s.replace("return fails;", "return false;") for s in part]
    fn += ["   return true;", "}"]
    extra = "\n".join(rest_parity) + "\n\n" if k == 0 else ""
    write(name, banner + f'#include "app/panels/{HDR}"\n\nnamespace app\n{{\nusing json = nlohmann::json;\n' + ('constexpr size_t kV2CallsMax = Scene2DNode::kAgentCalls;   // as in View2DHistory.cpp\n' if any('kV2CallsMax' in x for x in part) else '') + '\n' + extra + "\n".join(fn) + "\n} // namespace app\n")
decls = "\n".join(f"bool View2DPanelSelfCheckPart{k + 1}(Scene2DNode*& doc, int& fails);" for k in range(len(parts)))
calls = "\n".join(f"   if (!View2DPanelSelfCheckPart{k + 1}(doc, fails))\n      return fails;" for k in range(len(parts)))
main = [lines[0:4][0]] + L(2, APP_OPEN - 1)
main_txt = "\n".join(L(1, APP_OPEN - 1)).replace("\n#include", "\n#include", 1)
main_txt = "\n".join(s for s in L(1, APP_OPEN - 1) if not s.startswith("#include")).rstrip() + "\n\n"
main_txt += f'#include "app/panels/{HDR}"\n\nnamespace app\n{{\n' + "\n".join(pre) + "\n\n" + decls + "\n\n"
main_txt += "int View2DPanelSelfCheck(Scene2DNode* doc)\n{\n" + "\n".join(prologue) + "\n" + "\n".join(self_body[expect_end + 1:guard_end + 1]) + "\n" + calls + "\n   return fails;\n}\n"
main_txt += "\n".join(rest_tail) + "\n"
write("View2DPanel.cpp", main_txt)
print("FILES", " ".join(["View2DHistory.cpp"] + list(files) + selfcheck_files))
