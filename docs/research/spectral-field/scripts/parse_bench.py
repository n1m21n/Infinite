#!/usr/bin/env python3
"""Parse INFINITE_SPECTRALFIELDTEST=1 stdout into data/spectral-bench.csv and data/provenance.json."""
import csv
import datetime
import hashlib
import json
import os
import platform
import re
import subprocess
import sys

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
STUDY_DIR = os.path.dirname(SCRIPT_DIR)
DATA_DIR = os.path.join(STUDY_DIR, "data")


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def parse_output(text):
    rows = []
    # Identity lines: "  0 identity 512         OK    error -139.0 dB, latency 512"
    id_re = re.compile(
        r"^\s*(0b?)\s+identity\s+(\d+)\s+(OK|FAIL)\s+error\s+([-\d.]+)\s+dB,\s+latency\s+(\d+)"
    )
    # CPU lines: "    Low-pass           2048:   223.1 us (2.09%)   8192:   234.0 us (2.19%)"
    cpu_re = re.compile(
        r"^\s+([A-Za-z][A-Za-z /_-]+?)\s+2048:\s+([\d.]+)\s+us\s+\(([\d.]+)%\)\s+8192:\s+([\d.]+)\s+us\s+\(([\d.]+)%\)"
    )
    alloc_re = re.compile(r"^\s+no allocation\s+(OK|FAIL)\s+(.+)$")

    for line in text.splitlines():
        m = id_re.match(line)
        if m:
            tag, fft_n, status, err_db, lat = m.groups()
            mode = "raw" if tag == "0b" else "vocoder"
            rows.append({
                "section": "H1_identity",
                "preset_or_case": f"identity_{mode}",
                "fft_size": int(fft_n),
                "signal": "noise_lcg_12345",
                "metric": "error_db",
                "value": float(err_db),
                "unit": "dB",
                "status": status,
                "notes": f"latency={lat}",
            })
            continue

        m = alloc_re.match(line)
        if m:
            status, detail = m.groups()
            rows.append({
                "section": "H2_alloc",
                "preset_or_case": "no_allocation",
                "fft_size": 0,
                "signal": "3_presets_x_200_blocks",
                "metric": "heap_allocations",
                "value": 0 if status == "OK" else 1,
                "unit": "count",
                "status": status,
                "notes": detail.strip(),
            })
            continue

        m = cpu_re.match(line)
        if m:
            name, us2048, pct2048, us8192, pct8192 = m.groups()
            name = name.strip()
            for fft_n, us, pct in ((2048, us2048, pct2048), (8192, us8192, pct8192)):
                rows.append({
                    "section": "H2_cpu",
                    "preset_or_case": name,
                    "fft_size": fft_n,
                    "signal": "stereo_512block_48kHz",
                    "metric": "us_per_block",
                    "value": float(us),
                    "unit": "us",
                    "status": "OK",
                    "notes": f"{pct}% of 10.67ms budget",
                })
    return rows


def main():
    if len(sys.argv) < 3:
        print("Usage: parse_bench.py <log_path> <binary_path>", file=sys.stderr)
        return 2
    log_path, bin_path = sys.argv[1], sys.argv[2]
    text = open(log_path, encoding="utf-8").read()
    rows = parse_output(text)
    if not rows:
        print("ERROR: no benchmark rows parsed from log", file=sys.stderr)
        return 1

    os.makedirs(DATA_DIR, exist_ok=True)
    csv_path = os.path.join(DATA_DIR, "spectral-bench.csv")
    fields = ["section", "preset_or_case", "fft_size", "signal", "metric", "value", "unit", "status", "notes"]
    with open(csv_path, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        w.writerows(rows)

    repo_root = os.path.abspath(os.path.join(STUDY_DIR, "..", "..", ".."))
    sha = subprocess.check_output(["git", "-C", repo_root, "rev-parse", "HEAD"], text=True).strip()
    prov = {
        "commit_sha": sha,
        "timestamp_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "os": f"{platform.system()} {platform.release()} {platform.machine()}",
        "cpu": "Apple M2, 8 cores, 8 GB RAM",
        "compiler": "Apple clang (shipped Infinite.app binary)",
        "build_flags": "Release binary; sha256=" + sha256_file(bin_path),
        "command": "INFINITE_BIN=<path-to-Infinite> ./docs/research/spectral-field/scripts/run_all.sh",
        "seed": 12345,
        "outputs": [
            "spectral-bench.csv",
            "spectral-bench.log",
        ],
    }
    prov_path = os.path.join(DATA_DIR, "provenance.json")
    with open(prov_path, "w", encoding="utf-8") as f:
        json.dump(prov, f, indent=2)
        f.write("\n")

    print(f"Wrote {len(rows)} rows to {csv_path} and provenance to {prov_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
