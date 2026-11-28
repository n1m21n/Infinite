#!/usr/bin/env python3
"""Stdio JSON-RPC 2.0 MCP Server for Field Coder.

Exposes:
  - field_coder_code
  - field_coder_patch
  - field_coder_edit
  - field_coder_fix
  - field_coder_iterate

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional

TOOL_DIR = Path(__file__).resolve().parent
if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

from engine import (  # noqa: E402
    ATTRIBUTION,
    CODE_KINDS,
    DEFAULT_MODEL,
    FieldCoderEngine,
    resolve_default_runtime,
    verify_artifact,
)

MCP_PROTOCOL_VERSION = "2024-11-05"

TOOLS: List[Dict[str, Any]] = [
    {
        "name": "field_coder_code",
        "description": "Generate and compiler-verify Infinite node code (Field, Sketch, Sketch 3D, GLSL, Formula, Equation).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "prompt": {"type": "string", "description": "Natural-language specification of the node code."},
                "kind": {"type": "string", "enum": list(CODE_KINDS), "default": "field-pixel"},
                "verify_render": {"type": "boolean", "default": False},
                "max_repairs": {"type": "integer", "default": 2},
            },
            "required": ["prompt"],
        },
    },
    {
        "name": "field_coder_patch",
        "description": "Generate and verify a full Infinite .inf patch.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "prompt": {"type": "string", "description": "Natural-language description of the patch."},
                "verify_render": {"type": "boolean", "default": False},
                "max_repairs": {"type": "integer", "default": 2},
            },
            "required": ["prompt"],
        },
    },
    {
        "name": "field_coder_edit",
        "description": (
            "Run one task card on the local model: a small, checkable edit to one node's code or a few patch "
            "changes. Returns an edit that passed every check, or a typed hand-back (E_CARD, E_UNAVAILABLE, "
            "E_COMPILE, E_ACCEPT, E_BUDGET) meaning: do it yourself. Never returns an edit that failed a check."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "kind": {"type": "string", "description": "field-pixel, field-synth, field-effect, field-notes, field-primitive, field-modifier, sketch, sketch3d, shadertoy, formula, equation, inf or propose."},
                "target": {"type": "object", "description": "{code, node} for code kinds (no code: write new); {patch, node} for propose."},
                "intent": {"type": "string", "description": "The change, in plain words."},
                "constraints": {"type": "array", "items": {"type": "string"}},
                "accept": {"type": "object", "description": "Checks the edit must pass, e.g. {\"hue_range\": [200, 250]} or {\"min_onsets\": 4}."},
                "budget_ms": {"type": "number", "default": 4000},
                "prompt": {"type": "string", "description": "Older form: an edit instruction for a propose card."},
                "start_patch": {"type": "string", "description": "Older form: the .inf text that prompt edits."},
            },
        },
    },
    {
        "name": "field_coder_fix",
        "description": "Run Infinite compiler verification on existing code or .inf patch and repair any errors.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "source": {"type": "string", "description": "Code or .inf patch text to check and repair."},
                "kind": {"type": "string", "enum": list(CODE_KINDS) + ["patch"], "default": "field-pixel"},
                "max_repairs": {"type": "integer", "default": 2},
            },
            "required": ["source"],
        },
    },
    {
        "name": "field_coder_iterate",
        "description": "Iterate on existing Infinite code according to an edit instruction and re-verify.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "source": {"type": "string", "description": "Current code text."},
                "instruction": {"type": "string", "description": "Requested modification."},
                "kind": {"type": "string", "enum": list(CODE_KINDS), "default": "field-pixel"},
                "verify_render": {"type": "boolean", "default": False},
                "max_repairs": {"type": "integer", "default": 2},
            },
            "required": ["source", "instruction"],
        },
    },
]


class FieldCoderMCP:
    def __init__(
        self,
        model_id: str = DEFAULT_MODEL,
        adapter_path: Optional[str] = None,
        mock: bool = False,
    ) -> None:
        self.model_id = model_id
        self.adapter_path = adapter_path
        self.mock = mock
        self._engine: Optional[FieldCoderEngine] = None

    def _get_engine(self) -> FieldCoderEngine:
        if self._engine is None:
            self._engine = FieldCoderEngine(
                model_id=self.model_id,
                adapter_path=self.adapter_path,
                mock=self.mock,
            )
        return self._engine

    def call_tool(self, name: str, args: Dict[str, Any]) -> Dict[str, Any]:
        eng = self._get_engine()
        if name == "field_coder_code":
            res = eng.generate_verified(
                domain=args.get("kind", "field-pixel"),
                user_prompt=args["prompt"],
                max_repairs=int(args.get("max_repairs", 2)),
                verify=True,
                want_render=bool(args.get("verify_render", False)),
            )
            return res.to_dict()

        if name == "field_coder_patch":
            res = eng.generate_verified(
                domain="patch",
                user_prompt=args["prompt"],
                max_repairs=int(args.get("max_repairs", 2)),
                verify=True,
                want_render=bool(args.get("verify_render", False)),
            )
            return res.to_dict()

        if name == "field_coder_edit":
            import card as card_mod  # noqa: PLC0415
            c = dict(args)
            if "intent" not in c and "prompt" in c:  # older form: a propose edit
                c = {"kind": "propose", "intent": c.pop("prompt"),
                     "target": {"patch": c.pop("start_patch", "")}}
            c.pop("max_repairs", None)
            return card_mod.run_card(c, engine=eng)

        if name == "field_coder_fix":
            source = args["source"]
            kind = args.get("kind", "field-pixel")
            ver = verify_artifact(source, domain=kind)
            if ver["ok"]:
                return {
                    "ok": True,
                    "domain": kind,
                    "already_valid": True,
                    "output": source,
                    "errors": [],
                    "repairs": 0,
                    "attribution": ATTRIBUTION,
                }
            repair_prompt = (
                f"Fix the following `{kind}` source so it compiles and passes verification cleanly.\n"
                f"Exact errors:\n{json.dumps(ver['errors'], indent=2)}\n\n"
                f"Source:\n```\n{source}\n```"
            )
            res = eng.generate_verified(
                domain=kind,
                user_prompt=repair_prompt,
                max_repairs=int(args.get("max_repairs", 2)),
                verify=True,
            )
            return res.to_dict()

        if name == "field_coder_iterate":
            kind = args.get("kind", "field-pixel")
            prompt = (
                f"Modify the following `{kind}` code according to this instruction: {args['instruction']}\n\n"
                f"Current code:\n```\n{args['source']}\n```\n\n"
                f"Return the complete updated `{kind}` code."
            )
            res = eng.generate_verified(
                domain=kind,
                user_prompt=prompt,
                max_repairs=int(args.get("max_repairs", 2)),
                verify=True,
                want_render=bool(args.get("verify_render", False)),
            )
            return res.to_dict()

        raise KeyError(f"Unknown tool: {name}")

    def handle_request(self, req: Dict[str, Any]) -> Optional[Dict[str, Any]]:
        req_id = req.get("id")
        method = req.get("method", "")
        params = req.get("params") or {}

        # Notifications have no id and require no response
        if req_id is None and method.startswith("notifications/"):
            return None

        if method == "initialize":
            return {
                "jsonrpc": "2.0",
                "id": req_id,
                "result": {
                    "protocolVersion": MCP_PROTOCOL_VERSION,
                    "capabilities": {"tools": {"listChanged": False}},
                    "serverInfo": {
                        "name": "field-coder",
                        "version": "1.0.0",
                        "attribution": ATTRIBUTION,
                    },
                },
            }

        if method == "ping":
            return {"jsonrpc": "2.0", "id": req_id, "result": {"attribution": ATTRIBUTION}}

        if method == "tools/list":
            return {"jsonrpc": "2.0", "id": req_id, "result": {"tools": TOOLS}}

        if method == "tools/call":
            tool_name = params.get("name", "")
            tool_args = params.get("arguments") or {}
            try:
                payload = self.call_tool(tool_name, tool_args)
                payload.setdefault("attribution", ATTRIBUTION)
                return {
                    "jsonrpc": "2.0",
                    "id": req_id,
                    "result": {
                        "content": [{"type": "text", "text": json.dumps(payload, indent=2, ensure_ascii=False)}],
                        "structuredContent": payload,
                        "isError": not bool(payload.get("ok", True)),
                    },
                }
            except KeyError as exc:
                return {
                    "jsonrpc": "2.0",
                    "id": req_id,
                    "error": {"code": -32601, "message": str(exc)},
                }
            except Exception as exc:
                return {
                    "jsonrpc": "2.0",
                    "id": req_id,
                    "error": {"code": -32000, "message": str(exc)},
                }

        if req_id is None:
            return None
        return {
            "jsonrpc": "2.0",
            "id": req_id,
            "error": {"code": -32601, "message": f"Method not found: {method}"},
        }


def main(argv: Optional[List[str]] = None) -> int:
    rt_model, rt_adapter = resolve_default_runtime()
    parser = argparse.ArgumentParser(description="Field Coder stdio MCP server")
    parser.add_argument("--model", default=rt_model)
    parser.add_argument("--adapter", default=rt_adapter)
    parser.add_argument("--mock", action="store_true")
    args = parser.parse_args(argv)

    mock = args.mock or os.environ.get("FIELD_CODER_MOCK", "") == "1"
    server = FieldCoderMCP(model_id=args.model, adapter_path=args.adapter, mock=mock)

    for raw_line in sys.stdin:
        line = raw_line.strip()
        if not line:
            continue
        try:
            req = json.loads(line)
        except Exception as exc:
            resp = {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": f"Parse error: {exc}"}}
            sys.stdout.write(json.dumps(resp) + "\n")
            sys.stdout.flush()
            continue

        resp = server.handle_request(req)
        if resp is not None:
            sys.stdout.write(json.dumps(resp, ensure_ascii=False) + "\n")
            sys.stdout.flush()

    return 0


if __name__ == "__main__":
    sys.exit(main())
