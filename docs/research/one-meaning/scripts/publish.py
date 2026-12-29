#!/usr/bin/env python3
"""Builds website/research/one-meaning.{html,pdf} with tools/research/build_lab_note.py. From the repo root: python3 docs/research/one-meaning/scripts/publish.py
The builder says one commit reproduces every number. Here the numbers come from three builds, so that sentence is replaced."""
import os, pathlib, sys

ROOT = pathlib.Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "research"))
import build_lab_note  # noqa: E402

build_lab_note.CHROME = os.environ.get("CHROME", build_lab_note.CHROME)
run = build_lab_note.subprocess.run


def print_true_footer(cmd, **kw):
    if cmd[0] == build_lab_note.CHROME:   # the PDF's footer says the same sentence
        f = pathlib.Path(cmd[-1].removeprefix("file://"))
        f.write_text(f.read_text(encoding="utf-8").replace("reproduces every number in this report", "holds the study; the app builds are named under Reproducing"), encoding="utf-8")
    return run(cmd, **kw)


build_lab_note.subprocess.run = print_true_footer
sys.argv = ["build_lab_note.py", "one-meaning"]
build_lab_note.main()
page = ROOT / "website" / "research" / "one-meaning.html"
s = page.read_text(encoding="utf-8")
assert "</code></a> reproduces every number in this report" in s
page.write_text(s.replace("</code></a> reproduces every number in this report", "</code></a> holds the study; the app builds behind each number are named under Reproducing"), encoding="utf-8")
