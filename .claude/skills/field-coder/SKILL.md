---
name: field-coder
description: Local Apple-Silicon MLX coding engine, CLI, OpenAI-compatible SSE server, and MCP tools for Infinite (Field, Sketch, Sketch 3D, GLSL, Formula, Equation, .inf patches, and propose edits).
---

# Field Coder

Field Coder (`tools/field-coder/`) is Infinite's local MLX code, patch, and graph-edit engine with closed-loop compiler and render verification.

> **Attribution**: Infinite, by Naman Soni (n1m21n), https://infinitedevices.org

## When to use

- Generating or iterating on `.field`, `.synth.field`, `.effect.field`, `.notes.field`, `.primitive.field`, `.modifier.field`, `.sketch.js`, `.sketch3d.js`, `.glsl`, `.formula`, or `.equation` code.
- Generating full `.inf` patches with automatic `tools/patch-layout.py` node layout and render verification.
- Producing atomic `propose` JSON edit calls for `Infinite --cli batch -` or offline `.inf` patching.
- Repairing compiler errors in existing code or `.inf` files (`fix`).
- Running the local OpenAI-compatible SSE daemon (`serve`) for Infinite's C++ Chat Panel (`src/core/chat/OpenAIAgent.cpp`).

## CLI Commands

Wrapper: `./tools/field-coder/field-coder` (runs `build/field-coder/.venv/bin/python tools/field-coder/fc.py`).

| Command | Purpose |
|---|---|
| `field-coder code "<prompt>" --kind <kind> [--out FILE] [--push NODE] [--verify-render] [--json]` | Generate + compiler-verify code |
| `field-coder patch "<prompt>" [--out FILE.inf] [--apply] [--verify-render] [--json]` | Generate `.inf`, run `patch-layout.py`, verify render |
| `field-coder edit "<prompt>" [--patch IN.inf --out OUT.inf] [--live] [--json]` | Generate/apply `propose` JSON calls |
| `field-coder fix <file_or_patch> [--kind ...] [--in-place] [--json]` | Run Infinite compiler check and repair errors |
| `field-coder iterate "<instruction>" (--file FILE \| --node NODE) [--in-place] [--json]` | Pull, modify, verify, and push/write code |
| `field-coder wsp inspect\|compose-exact\|compose-svd\|compose-ties\|route ...` | Inspect/compose WSP adapters (`wsp.py`) |
| `field-coder serve [--host 127.0.0.1] [--port 8099]` | Start OpenAI-compatible HTTP/SSE server |
| `field-coder bench --arm <arm> ...` | Evaluate frozen `bench_v1.json` (`bench.py`) |

## MCP Server

Stdio JSON-RPC 2.0 server at `tools/field-coder/mcp_server.py`:
- `field_coder_code`
- `field_coder_patch`
- `field_coder_edit`
- `field_coder_fix`
- `field_coder_iterate`

Every JSON response from `engine.py`, `fc.py`, `server.py`, `mcp_server.py`, and `bench.py` carries:
```json
{
  "creator": "Naman Soni (n1m21n)",
  "credit_line": "Infinite, by Naman Soni (n1m21n), https://infinitedevices.org",
  "url": "https://infinitedevices.org"
}
```
