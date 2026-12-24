#!/usr/bin/env python3
"""Writes data/provenance.json for the build in INFINITE_BIN: python3 provenance.py <commit the build came from> [study]"""
import datetime, json, os, pathlib, platform, re, subprocess, sys

STUDY = sys.argv[2] if len(sys.argv) > 2 else "proof-of-done"
DATA = pathlib.Path(__file__).resolve().parents[2] / STUDY / "data"
cache = (pathlib.Path(os.environ["INFINITE_BIN"]).resolve().parent / "CMakeCache.txt").read_text()
value = lambda key: re.search(rf"^{key}:\w+=(.*)$", cache, re.M).group(1)
cpu = next(l.split(":")[1].strip() for l in open("/proc/cpuinfo") if l.startswith("model name"))
(DATA / "provenance.json").write_text(json.dumps({
    "commit_sha": sys.argv[1], "timestamp_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds"),
    "os": platform.platform(), "cpu": f"{cpu}, {os.cpu_count()} threads; pictures by Mesa llvmpipe, no GPU",
    "compiler": subprocess.run([value("CMAKE_CXX_COMPILER"), "--version"], capture_output=True, text=True).stdout.splitlines()[0],
    "build_flags": f"{value('CMAKE_BUILD_TYPE')} {value('CMAKE_CXX_FLAGS')} {value('CMAKE_CXX_FLAGS_' + value('CMAKE_BUILD_TYPE').upper())}".strip(),
    "command": f"docs/research/{STUDY}/scripts/run_all.sh", "seed": 20261224,
    "outputs": sorted(p.name for p in DATA.iterdir() if p.name != "provenance.json")}, indent=1) + "\n")
