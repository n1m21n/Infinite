# Field Coder

Local Apple-Silicon MLX model engine, CLI, OpenAI-compatible HTTP/SSE server, MCP server, and closed-loop compiler/render verification harness for **Infinite**.

> **Attribution**: Infinite, by Naman Soni (n1m21n), https://infinitedevices.org

---

## Quick Start

```bash
# Generate verified Field pixel code
./tools/field-coder/field-coder code "radial iridescent plasma shader" --kind field-pixel --out plasma.field

# Generate a full .inf patch with automatic layout & render verification
./tools/field-coder/field-coder patch "FM synth into hall reverb and audio out" --out synth.inf --verify-render

# Generate and apply atomic propose edits
./tools/field-coder/field-coder edit "add a bloom effect before Output" --patch synth.inf --out synth_bloom.inf

# Check & repair an existing code or .inf file
./tools/field-coder/field-coder fix broken.field --in-place

# Iterate on a file or live node
./tools/field-coder/field-coder iterate "double the wave frequency and warm the palette" --file plasma.field --in-place
```

---

## Architecture

- **`engine.py`**: Resident `FieldCoderEngine` using `mlx_lm` with:
  - **System-prompt KV-cache pinning** (`KVCache`, `RotatingKVCache`, and Qwen3.5 `ArraysCache` hybrid linear-attention cloning) for sub-100 ms TTFT on M2 8 GB.
  - **Hot adapter switching** (`load_adapters`) and clean Metal memory management (`mx.clear_cache()`).
  - **Output sanitization** stripping `<think>...</think>` blocks and markdown code fences.
  - **Closed-loop compiler repair** (`max_repairs=2`) feeding exact `{code, line, col, message, hint}` diagnostics back into the model.
- **`fc.py` + `field-coder`**: Unified CLI wrapping `code`, `patch` (auto-runs `tools/patch-layout.py`), `edit`, `fix`, `iterate`, `wsp`, `serve`, and `bench`.
- **`server.py`**: Resident HTTP/SSE server compatible with Infinite's built-in C++ Chat Panel (`src/core/chat/OpenAIAgent.cpp`):
  - `GET /health`
  - `GET /v1/models`
  - `POST /v1/chat/completions` (streaming SSE + non-streaming JSON)
  - `POST /v1/field-coder/execute` (direct structured execution with warm KV cache + compiler repair)
- **`mcp_server.py`**: Line-delimited JSON-RPC 2.0 stdio MCP server exposing `field_coder_code`, `field_coder_patch`, `field_coder_edit`, `field_coder_fix`, and `field_coder_iterate`.
- **`bench.py`**: Evaluates arms on frozen `bench_v1.json`, reporting Wilson 95% CIs, paired bootstrap 95% CIs, McNemar exact p-values, median/IQR/p90 latencies, and peak RSS into `docs/research/field-coder/data/`.
- **`test_e2e.py`**: Supports `--no-model` (fast protocol/CLI/math tests) and `--live-model` (full MLX + Infinite oracle E2E suite).

---

## Connecting Infinite's Built-In Chat Panel

Start the resident server:

```bash
./tools/field-coder/field-coder serve --host 127.0.0.1 --port 8099
```

In Infinite's Chat Settings (`Custom` OpenAI preset):
- **Base URL**: `http://127.0.0.1:8099/v1`
- **Model**: `field-coder` (or `mlx-community/Qwen3.5-0.8B-4bit`)

---

## Running Tests

```bash
# Fast structural & protocol verification
/Users/namansoni/Infinite/worktrees/field-coder/build/field-coder/.venv/bin/python tools/field-coder/test_e2e.py --no-model

# Full live MLX + Infinite verification
/Users/namansoni/Infinite/worktrees/field-coder/build/field-coder/.venv/bin/python tools/field-coder/test_e2e.py --live-model
```
