#!/usr/bin/env python3
"""Build a compact offline SQLite FTS5 knowledge index for Infinite Field Coder.

Indexes:
  - Field language manual (`docs/field/MANUAL.md`)
  - All parity / contract docs (`docs/parity/*.md`, `docs/field/*.md`)
  - All CLI commands & flags parsed from `src/core/InfiniteCli.cpp`
  - Every registered Infinite node card from `build/describe.json` (pins, params, ranges, defaults)
  - High-level headers/descriptions across `src/nodes/*.h`

Designed to ship inside the `field-coder` extension pack (~1–3 MB), enabling
**zero-hallucination local Q&A** with NO Claude/Gemini/API key required!

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import re
import sqlite3
from pathlib import Path
from typing import Iterable, List, Tuple

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_OUT = REPO_ROOT / "build" / "field-coder" / "infinite_knowledge.sqlite"


def chunk_markdown(path: Path, rel: str, source_type: str, max_chars: int = 1200) -> List[Tuple[str, str, str, str]]:
    """Split markdown by heading boundaries into concise, citation-friendly chunks."""
    text = path.read_text(encoding="utf-8", errors="ignore")
    chunks: List[Tuple[str, str, str, str]] = []
    heading = path.stem
    buf: List[str] = []
    buf_len = 0

    def flush() -> None:
        nonlocal buf, buf_len
        body = "\n".join(buf).strip()
        if len(body) >= 40:
            chunks.append((source_type, rel, heading, body[:2400]))
        buf = []
        buf_len = 0

    for line in text.splitlines():
        if line.startswith("#"):
            flush()
            heading = line.lstrip("#").strip()[:120] or path.stem
            buf.append(line)
            buf_len = len(line)
        else:
            if buf_len + len(line) > max_chars and buf:
                flush()
            buf.append(line)
            buf_len += len(line) + 1
    flush()
    return chunks


def extract_cli_chunks(cli_cpp: Path, rel: str) -> List[Tuple[str, str, str, str]]:
    """Extract CLI flags, verbs, and adjacent comments/help strings from InfiniteCli.cpp."""
    if not cli_cpp.exists():
        return []
    text = cli_cpp.read_text(encoding="utf-8", errors="ignore")
    lines = text.splitlines()
    hits: List[str] = []
    seen = set()
    flag_re = re.compile(r'"(--[a-z][a-z0-9-]+)"')
    verb_re = re.compile(r'verb\s*==\s*"([a-z][a-z0-9_-]+)"|cmd\s*==\s*"([a-z][a-z0-9_-]+)"')
    for i, ln in enumerate(lines):
        m_flag = flag_re.findall(ln)
        m_verb = verb_re.findall(ln)
        if m_flag or m_verb:
            ctx = lines[max(0, i - 1) : min(len(lines), i + 2)]
            snippet = " | ".join(s.strip() for s in ctx if s.strip())
            if snippet not in seen and len(snippet) > 8:
                seen.add(snippet)
                hits.append(snippet[:260])

    chunks: List[Tuple[str, str, str, str]] = []
    # Also index raw help/usage text blocks verbatim
    for m in re.finditer(r'("Usage:[^"]{20,2000}")|("infinite\s+[^"]{20,600}")', text):
        raw = m.group(0).strip('"').replace("\\n", "\n").replace('\\"', '"')
        chunks.append(("cli_help", rel, "Infinite CLI Usage", raw[:1800]))

    for b0 in range(0, len(hits), 16):
        batch = "\n".join(hits[b0 : b0 + 16])
        chunks.append(("cli_ref", rel, f"Infinite CLI commands & flags #{b0 // 16 + 1}", batch))
    return chunks


def extract_node_cards(describe_json: Path) -> List[Tuple[str, str, str, str]]:
    """Index every registered Infinite node card from build/describe.json."""
    if not describe_json.exists():
        return []
    data = json.loads(describe_json.read_text(encoding="utf-8", errors="ignore"))
    chunks: List[Tuple[str, str, str, str]] = []
    for t in data.get("types", []):
        cat = str(t.get("category", ""))
        ntype = str(t.get("type", ""))
        title = str(t.get("title") or ntype)
        desc = str(t.get("description") or "")
        params = t.get("params") or t.get("parameters") or []
        p_lines = []
        for p in params[:40]:
            if isinstance(p, dict):
                k = p.get("key") or p.get("name") or ""
                pk = p.get("kind") or p.get("type") or ""
                lo, hi = p.get("min"), p.get("max")
                rng = f" [{lo}, {hi}]" if lo is not None and hi is not None else ""
                p_lines.append(f"  - {k} ({pk}{rng})")
        inputs = ", ".join(str(x.get("name", x) if isinstance(x, dict) else x) for x in (t.get("inputs") or [])[:12])
        outputs = ", ".join(str(x.get("name", x) if isinstance(x, dict) else x) for x in (t.get("outputs") or [])[:12])
        body = f"Node: {cat} {ntype} ({title})\n"
        if desc:
            body += f"Description: {desc}\n"
        if inputs:
            body += f"Inputs: {inputs}\n"
        if outputs:
            body += f"Outputs: {outputs}\n"
        if p_lines:
            body += "Parameters:\n" + "\n".join(p_lines)
        chunks.append(("node_card", "describe.json", f"{cat} {ntype}", body[:2400]))
    return chunks


def extract_node_headers(nodes_dir: Path) -> List[Tuple[str, str, str, str]]:
    """Index concise header declarations & comments for every C++ node file."""
    if not nodes_dir.exists():
        return []
    chunks: List[Tuple[str, str, str, str]] = []
    for h in sorted(nodes_dir.glob("*.h")):
        txt = h.read_text(encoding="utf-8", errors="ignore")
        comments = "\n".join(ln.strip() for ln in txt.splitlines()[:45] if ln.strip().startswith("//") or "class " in ln or "struct " in ln)
        if len(comments) >= 24:
            chunks.append(("node_cpp", str(h.relative_to(REPO_ROOT)), h.stem, comments[:1200]))
    return chunks


def build_index(out_path: Path, describe_path: Path) -> dict:
    all_rows: List[Tuple[str, str, str, str]] = []

    doc_dirs = [
        REPO_ROOT / "docs" / "field",
        REPO_ROOT / "docs" / "headless",
        REPO_ROOT / "docs" / "nodes",
        REPO_ROOT / "docs" / "panels",
        REPO_ROOT / "docs" / "reference",
        REPO_ROOT / "docs" / "engine",
        REPO_ROOT / "docs" / "plans" / "field-coder",
        REPO_ROOT / "docs" / "research" / "spectral-field",
    ]
    for d in doc_dirs:
        if not d.exists():
            continue
        for md in sorted(d.glob("*.md")):
            all_rows.extend(chunk_markdown(md, str(md.relative_to(REPO_ROOT)), f"doc:{d.name}"))

    # Index ALL ai-skills (expression-globals, field-language, sound-craft, visual-craft, film-craft, live-session, map)
    skills_dir = REPO_ROOT / "docs" / "ai-skills"
    if skills_dir.exists():
        for md in sorted(skills_dir.rglob("*.md")):
            all_rows.extend(chunk_markdown(md, str(md.relative_to(REPO_ROOT)), "skill"))

    # Top-level architecture/reference files
    for extra in (REPO_ROOT / "CLAUDE.md", REPO_ROOT / "docs" / "OVERVIEW.md", REPO_ROOT / "docs" / "README.md"):
        if extra.exists():
            all_rows.extend(chunk_markdown(extra, str(extra.relative_to(REPO_ROOT)), "doc:core"))

    all_rows.extend(extract_cli_chunks(REPO_ROOT / "src" / "core" / "InfiniteCli.cpp", "src/core/InfiniteCli.cpp"))
    all_rows.extend(extract_node_cards(describe_path))
    all_rows.extend(extract_node_headers(REPO_ROOT / "src" / "nodes"))

    out_path.parent.mkdir(parents=True, exist_ok=True)
    if out_path.exists():
        out_path.unlink()

    con = sqlite3.connect(str(out_path))
    con.execute("CREATE VIRTUAL TABLE docs USING fts5(source_type, path, heading, body, tokenize='porter unicode61')")
    con.executemany("INSERT INTO docs(source_type, path, heading, body) VALUES (?, ?, ?, ?)", all_rows)
    con.execute("INSERT INTO docs(docs) VALUES ('optimize')")
    con.commit()
    con.close()

    by_type = {}
    for st, *_ in all_rows:
        by_type[st] = by_type.get(st, 0) + 1
    return {
        "out": str(out_path),
        "size_kb": round(out_path.stat().st_size / 1024, 1),
        "chunks": len(all_rows),
        "by_type": by_type,
    }


def query_index(db_path: Path, query: str, k: int = 4) -> List[dict]:
    if not db_path.exists():
        return []
    tokens = [t for t in re.findall(r"[a-zA-Z0-9_]+", query.lower()) if len(t) >= 2]
    if not tokens:
        return []
    fts_q = " OR ".join(f'"{t}"' for t in tokens[:12])
    con = sqlite3.connect(str(db_path))
    cur = con.execute(
        "SELECT source_type, path, heading, body, bm25(docs) AS score FROM docs WHERE docs MATCH ? ORDER BY score LIMIT ?",
        (fts_q, k),
    )
    res = [
        {"source_type": r[0], "path": r[1], "heading": r[2], "body": r[3], "score": round(float(r[4]), 3)}
        for r in cur.fetchall()
    ]
    con.close()
    return res


def main() -> int:
    ap = argparse.ArgumentParser(description="Build Infinite Field Coder offline SQLite FTS5 knowledge index")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    ap.add_argument("--describe", type=Path, default=REPO_ROOT / "build" / "field-coder" / "describe.json")
    ap.add_argument("--test-query", default=None)
    args = ap.parse_args()

    stats = build_index(args.out, args.describe)
    print(json.dumps(stats, indent=2))
    if args.test_query:
        print("\n--- TEST QUERY:", args.test_query, "---")
        for hit in query_index(args.out, args.test_query, k=3):
            print(f"[{hit['source_type']}] {hit['path']} :: {hit['heading']} (bm25={hit['score']})")
            print("  " + hit["body"][:200].replace("\n", " "))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
