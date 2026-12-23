#!/usr/bin/env python3
"""Summarise a RealtimeSanitizer log: which unsafe calls happen on the audio thread, and where.

Usage: rtsan_summary.py LOG [--top N]

Each RTSan report names the unsafe call (malloc, pthread_mutex_lock, ...) and
a stack. This groups reports by (unsafe call, first frame inside src/) so one
node that allocates every block shows up once with a count, and prints the
top offenders. Exit code is always 0: the CI job is informational.
"""
import re
import sys
from collections import Counter

ERROR_RE = re.compile(r"==\d+==ERROR: RealtimeSanitizer: (\S+)")
CALL_RE = re.compile(r"call to (?:real-time unsafe function|blocking function) `([^`]+)`", re.I)
FRAME_RE = re.compile(r"^\s*#(\d+) 0x[0-9a-f]+ in (.+?) (/\S+?):(\d+)(?::\d+)?\s*$")


def project_frame(frames):
    """First frame whose file is Infinite's own source, not a runtime or std header."""
    for func, path, line in frames:
        if "/src/" in path and "compiler-rt" not in path and "/include/c++/" not in path:
            short = path[path.index("/src/") + 1:]
            return f"{short}:{line} {func}"
    if frames:
        func, path, line = frames[0]
        return f"{path}:{line} {func}"
    return "(no stack)"


def parse(lines):
    reports = []
    cur = None
    for raw in lines:
        m = ERROR_RE.search(raw)
        if m:
            if cur:
                reports.append(cur)
            cur = {"kind": m.group(1), "call": "?", "frames": []}
            continue
        if cur is None:
            continue
        m = CALL_RE.search(raw)
        if m:
            cur["call"] = m.group(1)
            continue
        m = FRAME_RE.match(raw)
        if m:
            cur["frames"].append((m.group(2), m.group(3), m.group(4)))
        elif cur["frames"] and not raw.strip():
            reports.append(cur)
            cur = None
    if cur:
        reports.append(cur)
    return reports


def main():
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 0
    top = 40
    if "--top" in args:
        i = args.index("--top")
        top = int(args[i + 1])
        del args[i:i + 2]
    with open(args[0], errors="replace") as f:
        reports = parse(f)

    by_site = Counter((r["call"], project_frame(r["frames"])) for r in reports)
    by_call = Counter(r["call"] for r in reports)

    print(f"RTSan reports: {len(reports)}  unique sites: {len(by_site)}")
    if not reports:
        return 0
    print("\nBy unsafe call:")
    for call, n in by_call.most_common():
        print(f"  {n:6d}  {call}")
    print(f"\nTop {min(top, len(by_site))} sites (unsafe call <- first Infinite frame):")
    for (call, site), n in by_site.most_common(top):
        print(f"  {n:6d}  {call:<24} <- {site}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
