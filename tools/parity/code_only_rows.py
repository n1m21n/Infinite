#!/usr/bin/env python3
"""Group the parity ledger's `ok` rows that only cite code (no VIEW2DTEST check) and rank the groups.

A row is test-backed when its proof starts with "VIEW2DTEST:" and names a check that passed in a VIEW2DTEST run log
(--log; many labels are built at run time, so the source cannot be read for them). Every other `ok` row is code-only. Code-only rows are grouped by their proof text (rows that
share one cited reason were matched together), and each group is ranked by

    impact = rows x area weight

where the weight comes from AREA below (an allowlist: an area not listed weighs 1 and is printed as "unranked", so
it gets looked at instead of guessed). A row is flagged "suspect" when its rule name shares no word with its proof
(e.g. a bucket-fill rule citing the gradient code): those need a new proof, not just a test.

Also reports test-backed rows whose check label no longer exists in the selftests (renamed or deleted checks).

Usage: tools/parity/code_only_rows.py --log RUN.log [--map TSV] [--out MD] [--top N]
"""
import argparse, collections, pathlib, re

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
DEFAULT_MAP = pathlib.Path.home() / 'Infinite/repo/internal/plans/2d-view/parity/photocraft-map.tsv'

# Area -> (weight, keywords matched against the rule name and proof). Weight 3: used in most sessions (paint, select,
# fill, layers); 2: used often (retouch, gradient, type, vector, effects); 1: rare. First match wins, in this order.
AREA = [
    ('brush and paint', 3, ('brush', 'tip', 'dab', 'stroke', 'pencil', 'paint', 'eraser', 'smoothing', 'flow', 'mixer', 'wet')),
    ('selection', 3, ('select', 'marquee', 'lasso', 'wand', 'feather', 'quick_mask', 'quickmask', 'contiguous', 'tolerance')),
    ('fill', 3, ('fill', 'bucket')),
    ('layers', 3, ('layer', 'group', 'restack', 'opacity', 'blend', 'clip', 'mask', 'lock')),
    ('history', 3, ('history', 'undo', 'redo', 'snapshot')),
    ('retouch', 2, ('clone', 'heal', 'retouch', 'patch', 'dodge', 'burn', 'sponge', 'smudge', 'blur', 'sharpen')),
    ('gradient', 2, ('gradient', 'dither')),
    ('type', 2, ('text', 'type', 'caret', 'glyph', 'font', 'kerning', 'tracking', 'paragraph')),
    ('vector', 2, ('vector', 'path', 'shape', 'anchor', 'bezier')),
    ('effects', 2, ('effect', 'fx', 'shadow', 'glow', 'bevel', 'emboss', 'filter')),
    ('colour', 2, ('colour', 'color', 'lut', 'curve', 'level', 'hue', 'adjust', 'pick', 'swatch')),
    ('presets', 1, ('preset',)),
    ('canvas and view', 1, ('canvas', 'zoom', 'guide', 'ruler', 'view', 'crop', 'rotate')),
]
STOP = {'a', 'an', 'the', 'of', 'to', 'in', 'on', 'is', 'and', 'or', 'with', 'its', 'it', 'as', 'by', 'at', 'for', 'from',
        'src', 'cpp', 'h', 'app', 'panels', 'nodes', 'core', 'not', 'run', 'no', 'one', 'be', 'are', 'that', 'when'}


def words(text):
    return {w for w in re.split(r'[^a-z0-9]+', text.lower()) if len(w) > 2 and w not in STOP}


def area_of(rules):
    # The rule names only: proofs cite file names (Scene2DPaint.cpp) that would match every area.
    text = ' '.join(rules).lower()
    for name, weight, keys in AREA:
        if any(k in text for k in keys):
            return name, weight
    return 'unranked', 1


def check_labels(log):
    labels = set()
    for line in pathlib.Path(log).read_bytes().decode('utf-8', 'replace').splitlines():
        m = re.match(r'\s*\[(?:pass|FAIL)\] (.*?)\s*$', line)
        if m:
            labels.add(m.group(1))
    # Checks of other suites (MiscTests etc.) are not in a VIEW2DTEST log: take their literal labels from the source.
    for p in (ROOT / 'src/app/selftest').glob('*.cpp'):
        labels.update(re.findall(r'Check\(\s*"((?:[^"\\]|\\.)*)"', p.read_text(errors='replace')))
    return labels


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--map', default=str(DEFAULT_MAP))
    ap.add_argument('--out', default=None, help='write the report here (default: print)')
    ap.add_argument('--top', type=int, default=15)
    ap.add_argument('--log', required=True, help='a full INFINITE_VIEW2DTEST=1 run log')
    a = ap.parse_args()
    labels = check_labels(a.log)
    rows = []
    for line in pathlib.Path(a.map).read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        f = line.split('\t')
        if len(f) >= 3 and f[1] == 'ok':
            rows.append((f[0], f[2]))
    backed, stale, code = [], [], []
    for rule, proof in rows:
        if proof.startswith('VIEW2DTEST:'):
            label = re.sub(r'^(?:VIEW2DTEST:?\s*)+', '', proof).strip()
            m = re.search(r'"([^"]+)"', label)  # 'View2DTests.cpp "Brush: ..."' form
            if m:
                label = m.group(1)
            # One proof may cite several checks ("a; b"); the panel suite logs its labels with a "panel: " prefix.
            parts = [x.strip() for x in label.split(';') if x.strip()]
            known = lambda x: x in labels or 'panel: ' + x in labels or x.removeprefix('panel: ') in labels
            ok = known(label) or all(known(x) for x in parts)
            (backed if ok else stale).append((rule, proof))
        else:
            code.append((rule, proof))
    groups = collections.defaultdict(list)
    for rule, proof in code:
        groups[(area_of([rule]), re.sub(r'\s*\[[^\]]*\]\s*$', '', proof))].append(rule)
    ranked = []
    for ((area, weight), proof), rules in groups.items():
        suspect = [r for r in rules if not (words(r.replace('_', ' ')) & words(proof))]
        ranked.append((len(rules) * weight, area, proof, rules, suspect))
    ranked.sort(key=lambda g: (-g[0], g[1], g[2]))
    by_area = collections.Counter()
    for imp, area, proof, rules, suspect in ranked:
        by_area[area] += len(rules)
    out = []
    out.append(f'# Code-only ok rows ({len(code)} of {len(rows)} ok; {len(backed)} test-backed, {len(stale)} cite a missing check)\n')
    out.append('| area | rows |\n|---|---|')
    for area, n in by_area.most_common():
        out.append(f'| {area} | {n} |')
    out.append(f'\n## Top {a.top} groups by impact (rows x area weight)\n')
    out.append('| # | impact | area | rows | suspect | proof cited |\n|---|---|---|---|---|---|')
    for i, (imp, area, proof, rules, suspect) in enumerate(ranked[:a.top], 1):
        out.append(f'| {i} | {imp} | {area} | {len(rules)} | {len(suspect)} | {proof[:90]} |')
    sus = [(r, p) for imp, area, p, rules, suspect in ranked for r in suspect]
    out.append(f'\n## Suspect rows: rule shares no word with its proof ({len(sus)})\n')
    for r, p in sus:
        out.append(f'- `{r}` cites "{p[:80]}"')
    if stale:
        out.append(f'\n## Test-backed rows whose check is gone ({len(stale)})\n')
        for r, p in stale:
            out.append(f'- `{r}`: {p[:120]}')
    out.append('\n## All groups\n')
    for imp, area, proof, rules, suspect in ranked:
        out.append(f'### {area}, {len(rules)} rows (impact {imp}): {proof}\n')
        out.extend(f'- {r}{"  (suspect)" if r in suspect else ""}' for r in rules)
        out.append('')
    text = '\n'.join(out) + '\n'
    if a.out:
        pathlib.Path(a.out).write_text(text)
        print(f'wrote {a.out}: {len(code)} code-only rows in {len(ranked)} groups, {len(sus)} suspect, {len(stale)} stale')
    else:
        print(text)


if __name__ == '__main__':
    main()
