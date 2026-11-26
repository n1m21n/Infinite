#!/usr/bin/env python3
"""End-to-end test suite for Field Coder.

Modes:
  --no-model     Fast structural, sanitizer, HTTP/SSE wire format, MCP stdio,
                 CLI, and benchmark statistical math verification (no MLX load).
  --live-model   Full integration with MLX inference + Infinite oracles across
                 code, patch, edit, fix, iterate, serve, and mcp_server.py.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path
from typing import Any, Dict, List

TOOL_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOL_DIR.parent.parent
VENV_PY = REPO_ROOT / "build" / "field-coder" / ".venv" / "bin" / "python"
PY_BIN = str(VENV_PY) if VENV_PY.exists() else sys.executable

if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

import bench  # noqa: E402
import engine  # noqa: E402
import server  # noqa: E402


def _assert(cond: bool, msg: str) -> None:
    if not cond:
        raise AssertionError(msg)


def test_sanitizer_and_attribution() -> None:
    raw = "<think>let me reason about uv</think>\n```field\nout color = vec4(uv, 0.0, 1.0);\n```"
    clean = engine.sanitize_output(raw, domain="field-pixel")
    _assert(clean == "out color = vec4(uv, 0.0, 1.0);", f"Unexpected clean output: {clean!r}")

    raw_unclosed = "<think>partial thinking"
    _assert(engine.strip_thinking(raw_unclosed) == "", "Unclosed think block should be stripped")

    raw_propose = "Here is the edit:\n```json\n{\"calls\": [{\"method\": \"create_node\", \"params\": {\"type\": \"FieldPixel\"}}]}\n```"
    clean_prop = engine.sanitize_output(raw_propose, domain="propose")
    parsed = json.loads(clean_prop)
    _assert(isinstance(parsed, list) and parsed[0]["method"] == "create_node", f"Bad propose parse: {parsed}")

    _assert(engine.ATTRIBUTION["url"] == "https://infinitedevices.org", "Attribution URL mismatch")
    _assert("Naman Soni" in engine.ATTRIBUTION["credit_line"], "Attribution credit mismatch")


def test_bench_stats() -> None:
    p, lo, hi = bench.wilson_ci(8, 10)
    _assert(abs(p - 0.8) < 1e-6 and 0.45 < lo < 0.6 and 0.9 < hi <= 1.0, f"Wilson CI unexpected: {(p, lo, hi)}")

    diff, b_lo, b_hi = bench.paired_bootstrap_ci([0, 0, 0, 0, 1, 0], [1, 1, 1, 1, 1, 0], n_boot=500, seed=7)
    _assert(diff > 0.5 and b_lo > 0.0 and b_hi <= 1.0, f"Bootstrap CI unexpected: {(diff, b_lo, b_hi)}")

    p_val = bench.mcnemar_exact_p([False] * 8 + [True] * 2, [True] * 10)
    _assert(0.0 < p_val < 0.02, f"McNemar p unexpected: {p_val}")

    lat = bench.latency_summary([10.0, 20.0, 30.0, 40.0, 50.0])
    _assert(lat["median"] == 30.0 and lat["iqr"] == 20.0, f"Latency summary unexpected: {lat}")


def test_http_sse_server(mock: bool = True) -> None:
    srv = server.create_server(host="127.0.0.1", port=0, mock=mock)
    port = srv.server_address[1]
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    try:
        base = f"http://127.0.0.1:{port}"
        with urllib.request.urlopen(f"{base}/health", timeout=5) as r:
            health = json.loads(r.read().decode("utf-8"))
        _assert(health["status"] == "ok" and "attribution" in health, f"Bad /health: {health}")

        with urllib.request.urlopen(f"{base}/v1/models", timeout=5) as r:
            models = json.loads(r.read().decode("utf-8"))
        _assert(models["object"] == "list" and len(models["data"]) >= 1, f"Bad /v1/models: {models}")

        # Non-streaming completion
        req = urllib.request.Request(
            f"{base}/v1/chat/completions",
            data=json.dumps({
                "model": "field-coder",
                "messages": [{"role": "user", "content": "radial gradient field-pixel"}],
                "stream": False,
            }).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=30) as r:
            comp = json.loads(r.read().decode("utf-8"))
        _assert(comp["choices"][0]["message"]["content"], f"Empty completion: {comp}")
        _assert("attribution" in comp, "Missing attribution in chat completion")

        # Streaming SSE matching OpenAIAgent.cpp parser
        sreq = urllib.request.Request(
            f"{base}/v1/chat/completions",
            data=json.dumps({
                "model": "field-coder",
                "messages": [{"role": "user", "content": "sine wave field-synth"}],
                "stream": True,
            }).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        sse_lines: List[str] = []
        with urllib.request.urlopen(sreq, timeout=30) as r:
            for raw in r:
                line = raw.decode("utf-8").strip()
                if line.startswith("data:"):
                    sse_lines.append(line)
        _assert(sse_lines[-1] == "data: [DONE]", f"SSE did not terminate with [DONE]: {sse_lines[-3:]}")
        _assert(len(sse_lines) >= 3, f"Too few SSE chunks: {sse_lines}")

        # /v1/field-coder/execute
        ereq = urllib.request.Request(
            f"{base}/v1/field-coder/execute",
            data=json.dumps({
                "domain": "field-pixel",
                "prompt": "solid red",
                "verify": not mock,
            }).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(ereq, timeout=30) as r:
            eres = json.loads(r.read().decode("utf-8"))
        _assert("output" in eres and "attribution" in eres, f"Bad /execute response: {eres}")
    finally:
        srv.shutdown()
        srv.server_close()


def test_mcp_stdio(mock: bool = True) -> None:
    cmd = [PY_BIN, str(TOOL_DIR / "mcp_server.py")]
    if mock:
        cmd.append("--mock")
    reqs = [
        {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2024-11-05"}},
        {"jsonrpc": "2.0", "method": "notifications/initialized"},
        {"jsonrpc": "2.0", "id": 2, "method": "tools/list"},
        {
            "jsonrpc": "2.0",
            "id": 3,
            "method": "tools/call",
            "params": {"name": "field_coder_code", "arguments": {"prompt": "plasma shader", "kind": "field-pixel"}},
        },
    ]
    stdin_payload = "\n".join(json.dumps(r) for r in reqs) + "\n"
    proc = subprocess.run(cmd, input=stdin_payload, capture_output=True, text=True, timeout=60, check=False)
    _assert(proc.returncode == 0, f"mcp_server failed rc={proc.returncode}: {proc.stderr}")
    lines = [json.loads(line) for line in proc.stdout.strip().splitlines() if line.strip()]
    _assert(len(lines) == 3, f"Expected 3 JSON-RPC responses (notification ignored), got {len(lines)}: {lines}")
    _assert(lines[0]["id"] == 1 and "tools" in lines[0]["result"]["capabilities"], f"Bad initialize: {lines[0]}")
    tool_names = {t["name"] for t in lines[1]["result"]["tools"]}
    expected_tools = {
        "field_coder_code",
        "field_coder_patch",
        "field_coder_edit",
        "field_coder_fix",
        "field_coder_iterate",
    }
    _assert(tool_names == expected_tools, f"Tool mismatch: {tool_names}")
    call_res = lines[2]["result"]["structuredContent"]
    _assert("attribution" in call_res and "output" in call_res, f"Bad tool result: {call_res}")


def test_cli_surface(mock: bool = True) -> None:
    wrapper = str(TOOL_DIR / "field-coder")
    proc = subprocess.run([wrapper, "--help"], capture_output=True, text=True, timeout=15, check=False)
    _assert(proc.returncode == 0 and "code" in proc.stdout and "patch" in proc.stdout, f"CLI --help failed: {proc.stderr}")

    if mock:
        with tempfile.TemporaryDirectory() as td:
            out_code = Path(td) / "test.field"
            c_proc = subprocess.run(
                [wrapper, "code", "rainbow gradient", "--kind", "field-pixel", "--out", str(out_code), "--no-repair", "--mock", "--json"],
                capture_output=True,
                text=True,
                timeout=30,
                check=False,
            )
            # With --no-repair and without oracles.py, verify_artifact may fail gracefully; still emits valid JSON with attribution
            data = json.loads(c_proc.stdout)
            _assert("attribution" in data and out_code.exists(), f"CLI code failed: {c_proc.stdout} {c_proc.stderr}")

            # Fix & iterate CLI parsing check
            f_proc = subprocess.run([wrapper, "fix", "--help"], capture_output=True, text=True, timeout=10, check=False)
            i_proc = subprocess.run([wrapper, "iterate", "--help"], capture_output=True, text=True, timeout=10, check=False)
            e_proc = subprocess.run([wrapper, "edit", "--help"], capture_output=True, text=True, timeout=10, check=False)
            _assert(f_proc.returncode == 0 and i_proc.returncode == 0 and e_proc.returncode == 0, "Subcommand --help failed")


def test_live_model_e2e() -> None:
    wrapper = str(TOOL_DIR / "field-coder")
    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        code_file = td_path / "live.field"
        patch_file = td_path / "live.inf"
        edited_patch = td_path / "edited.inf"

        for cmd in [
            [wrapper, "code", "smooth radial rainbow glow from center", "--kind", "field-pixel", "--out", str(code_file), "--json"],
            [wrapper, "patch", "sine wave Field Synth into Reverb and Audio Out", "--out", str(patch_file), "--json"],
            [wrapper, "edit", "add a Gain node", "--patch", str(patch_file), "--out", str(edited_patch), "--json"],
            [wrapper, "iterate", "add subtle time animation", "--file", str(code_file), "--in-place", "--json"],
            [wrapper, "fix", str(code_file), "--in-place", "--json"],
        ]:
            proc = subprocess.run(cmd, capture_output=True, text=True, timeout=180, check=False)
            data = json.loads(proc.stdout)
            _assert(data.get("attribution", {}).get("url") == "https://infinitedevices.org", f"Missing attribution in {cmd}")
            _assert(proc.returncode == 0 and data.get("ok"), f"Live command failed {cmd}: {data}")


def main(argv: List[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Field Coder E2E tests")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--no-model", action="store_true", help="Run structural/protocol/mock tests without MLX model load")
    group.add_argument("--live-model", action="store_true", help="Run full live MLX + Infinite oracle E2E tests")
    args = parser.parse_args(argv)

    run_live = bool(args.live_model)
    tests = [
        ("sanitizer_and_attribution", test_sanitizer_and_attribution),
        ("bench_stats", test_bench_stats),
        ("http_sse_server", lambda: test_http_sse_server(mock=not run_live)),
        ("mcp_stdio", lambda: test_mcp_stdio(mock=not run_live)),
        ("cli_surface", lambda: test_cli_surface(mock=not run_live)),
    ]
    if run_live:
        tests.append(("live_model_e2e", test_live_model_e2e))

    for name, fn in tests:
        t0 = time.perf_counter()
        fn()
        dt = (time.perf_counter() - t0) * 1000.0
        print(f"PASS {name} ({dt:.1f} ms)")

    print(f"All {len(tests)} Field Coder E2E checks passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
