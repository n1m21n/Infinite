#!/usr/bin/env python3
"""Resident OpenAI-compatible HTTP/SSE + Field Coder structured server.

Matches the SSE wire format expected by Infinite's C++ OpenAIStreamParser
(src/core/chat/OpenAIAgent.cpp):
  - GET  /health
  - GET  /v1/models
  - POST /v1/chat/completions  (stream=true SSE and stream=false JSON)
  - POST /v1/field-coder/execute (warm KV cache + closed-loop compiler repair)

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import sys
import threading
import time
import uuid
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any, Dict, List, Optional

TOOL_DIR = Path(__file__).resolve().parent
if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

from engine import (  # noqa: E402
    ALL_DOMAINS,
    ATTRIBUTION,
    DEFAULT_MODEL,
    FieldCoderEngine,
    resolve_default_runtime,
    strip_thinking,
)


def _detect_domain(messages: List[Dict[str, str]], requested: Optional[str] = None) -> Optional[str]:
    if requested and requested in ALL_DOMAINS:
        return requested
    combined = "\n".join(m.get("content", "") for m in messages[:2]).lower()
    for d in ALL_DOMAINS:
        if d in combined:
            return d
    return None


class FieldCoderServerState:
    def __init__(self, engine: FieldCoderEngine, auto_route: bool = True) -> None:
        self.engine = engine
        self.auto_route = auto_route
        self.started_at = int(time.time())
        self.lock = threading.Lock()  # one card at a time: one model, 8 GB


def make_handler(state: FieldCoderServerState):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, format: str, *args: Any) -> None:
            sys.stderr.write(f"[field-coder-server] {format % args}\n")

        def _read_json_body(self) -> Dict[str, Any]:
            length = int(self.headers.get("Content-Length", "0") or "0")
            raw = self.rfile.read(length) if length > 0 else b"{}"
            return json.loads(raw.decode("utf-8"))

        def _send_json(self, code: int, obj: Dict[str, Any]) -> None:
            body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Access-Control-Allow-Origin", "*")
            self.end_headers()
            self.wfile.write(body)

        def do_OPTIONS(self) -> None:
            self.send_response(204)
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
            self.send_header("Access-Control-Allow-Headers", "Content-Type, Authorization")
            self.send_header("Content-Length", "0")
            self.end_headers()

        def do_GET(self) -> None:
            path = self.path.split("?", 1)[0]
            if path == "/health":
                self._send_json(
                    200,
                    {
                        "status": "ok",
                        "model": state.engine.model_id,
                        "adapter": state.engine.adapter_path,
                        "auto_route": state.auto_route,
                        "mock": state.engine.mock,
                        "uptime_s": int(time.time()) - state.started_at,
                        "attribution": ATTRIBUTION,
                    },
                )
                return

            if path == "/v1/models":
                self._send_json(
                    200,
                    {
                        "object": "list",
                        "data": [
                            {
                                "id": state.engine.model_id,
                                "object": "model",
                                "created": state.started_at,
                                "owned_by": "Infinite / Naman Soni (n1m21n)",
                            },
                            {
                                "id": "field-coder",
                                "object": "model",
                                "created": state.started_at,
                                "owned_by": "Infinite / Naman Soni (n1m21n)",
                            },
                        ],
                        "attribution": ATTRIBUTION,
                    },
                )
                return

            self._send_json(404, {"error": {"message": f"Unknown path: {path}"}})

        def do_POST(self) -> None:
            path = self.path.split("?", 1)[0]
            try:
                req = self._read_json_body()
            except Exception as exc:
                self._send_json(400, {"error": {"message": f"Invalid JSON body: {exc}"}})
                return

            if path == "/v1/chat/completions":
                self._handle_chat_completions(req)
                return

            if path == "/v1/field-coder/execute":
                self._handle_execute(req)
                return

            if path == "/v1/field-coder/card":
                # Plan Block 3: one task card on the resident engine (no model load per call).
                import card as card_mod  # noqa: PLC0415
                with state.lock:
                    self._send_json(200, card_mod.run_card(req, engine=state.engine))
                return

            self._send_json(404, {"error": {"message": f"Unknown path: {path}"}})

        def _handle_execute(self, req: Dict[str, Any]) -> None:
            domain = req.get("domain") or req.get("kind") or "field-pixel"
            prompt = req.get("prompt", "")
            if not prompt:
                self._send_json(400, {"error": {"message": "Missing 'prompt'"}})
                return
            prompt_override = None
            if state.auto_route and not state.engine.mock:
                prompt_override = state.engine.route_for_task(domain, prompt)
            res = state.engine.generate_verified(
                domain=domain,
                user_prompt=prompt,
                context=req.get("context"),
                max_tokens=int(req.get("max_tokens", 1024)),
                temp=float(req.get("temperature", 0.0)),
                max_repairs=int(req.get("max_repairs", 2)),
                verify=bool(req.get("verify", True)),
                want_render=bool(req.get("verify_render", False)),
                want_audio=bool(req.get("verify_audio", False)),
                start_patch=req.get("start_patch"),
                prompt_domain_override=prompt_override,
                schema_project=bool(req.get("schema_project", True)),
                gym_tune=bool(req.get("gym_tune", True)),
                task_context=bool(req.get("task_context", True)),
            )
            self._send_json(200, res.to_dict())

        def _handle_chat_completions(self, req: Dict[str, Any]) -> None:
            messages = req.get("messages") or []
            if not isinstance(messages, list) or not messages:
                self._send_json(400, {"error": {"message": "Missing 'messages' array"}})
                return

            stream = bool(req.get("stream", False))
            max_tokens = int(req.get("max_tokens", 1024))
            temp = float(req.get("temperature", 0.0))
            top_p = float(req.get("top_p", 1.0))
            model_name = req.get("model") or state.engine.model_id
            domain = _detect_domain(messages, req.get("domain"))
            if state.auto_route and not state.engine.mock:
                last_user = next((m.get("content", "") for m in reversed(messages) if m.get("role") == "user"), "")
                state.engine.route_for_task(domain or "visual", last_user)
            comp_id = f"chatcmpl-{uuid.uuid4().hex[:16]}"
            created = int(time.time())

            if not stream:
                raw_text, metrics = state.engine.generate_raw(
                    messages,
                    domain=domain,
                    max_tokens=max_tokens,
                    temp=temp,
                    top_p=top_p,
                )
                clean_text = strip_thinking(raw_text)
                self._send_json(
                    200,
                    {
                        "id": comp_id,
                        "object": "chat.completion",
                        "created": created,
                        "model": model_name,
                        "choices": [
                            {
                                "index": 0,
                                "message": {"role": "assistant", "content": clean_text},
                                "finish_reason": "stop",
                            }
                        ],
                        "usage": {
                            "prompt_tokens": metrics["prompt_tokens"],
                            "completion_tokens": metrics["tokens_out"],
                            "total_tokens": metrics["prompt_tokens"] + metrics["tokens_out"],
                            "prompt_tokens_details": {"cached_tokens": metrics["cached_tokens"]},
                        },
                        "attribution": ATTRIBUTION,
                    },
                )
                return

            # Streaming SSE matching src/core/chat/OpenAIAgent.cpp OpenAIStreamParser
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream; charset=utf-8")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("Connection", "close")
            self.send_header("Access-Control-Allow-Origin", "*")
            self.end_headers()

            def send_sse(obj: Dict[str, Any]) -> None:
                line = f"data: {json.dumps(obj, ensure_ascii=False)}\n\n".encode("utf-8")
                self.wfile.write(line)
                self.wfile.flush()

            # Role delta chunk
            send_sse(
                {
                    "id": comp_id,
                    "object": "chat.completion.chunk",
                    "created": created,
                    "model": model_name,
                    "choices": [{"index": 0, "delta": {"role": "assistant"}, "finish_reason": None}],
                }
            )

            in_think = False
            pending = ""

            def on_token(piece: str) -> None:
                nonlocal in_think, pending
                pending += piece
                # Suppress <think>...</think> spans cleanly during streaming
                while pending:
                    if in_think:
                        end_idx = pending.find("</think>")
                        if end_idx != -1:
                            pending = pending[end_idx + len("</think>") :]
                            in_think = False
                            continue
                        if len(pending) > 16:
                            pending = pending[-16:]
                        return
                    start_idx = pending.find("<think>")
                    if start_idx != -1:
                        emit = pending[:start_idx]
                        pending = pending[start_idx + len("<think>") :]
                        in_think = True
                        if emit:
                            send_sse(
                                {
                                    "id": comp_id,
                                    "object": "chat.completion.chunk",
                                    "created": created,
                                    "model": model_name,
                                    "choices": [{"index": 0, "delta": {"content": emit}, "finish_reason": None}],
                                }
                            )
                        continue
                    # Hold back partial prefix of "<think>" if trailing '<' exists
                    lt = pending.rfind("<")
                    if lt != -1 and "<think>".startswith(pending[lt:]):
                        emit = pending[:lt]
                        pending = pending[lt:]
                        if emit:
                            send_sse(
                                {
                                    "id": comp_id,
                                    "object": "chat.completion.chunk",
                                    "created": created,
                                    "model": model_name,
                                    "choices": [{"index": 0, "delta": {"content": emit}, "finish_reason": None}],
                                }
                            )
                        return
                    emit = pending
                    pending = ""
                    send_sse(
                        {
                            "id": comp_id,
                            "object": "chat.completion.chunk",
                            "created": created,
                            "model": model_name,
                            "choices": [{"index": 0, "delta": {"content": emit}, "finish_reason": None}],
                        }
                    )

            _, metrics = state.engine.generate_raw(
                messages,
                domain=domain,
                max_tokens=max_tokens,
                temp=temp,
                top_p=top_p,
                stream_cb=on_token,
            )
            if pending and not in_think:
                send_sse(
                    {
                        "id": comp_id,
                        "object": "chat.completion.chunk",
                        "created": created,
                        "model": model_name,
                        "choices": [{"index": 0, "delta": {"content": pending}, "finish_reason": None}],
                    }
                )

            send_sse(
                {
                    "id": comp_id,
                    "object": "chat.completion.chunk",
                    "created": created,
                    "model": model_name,
                    "choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}],
                    "usage": {
                        "prompt_tokens": metrics["prompt_tokens"],
                        "completion_tokens": metrics["tokens_out"],
                        "total_tokens": metrics["prompt_tokens"] + metrics["tokens_out"],
                        "prompt_tokens_details": {"cached_tokens": metrics["cached_tokens"]},
                    },
                }
            )
            self.wfile.write(b"data: [DONE]\n\n")
            self.wfile.flush()

    return Handler


def create_server(
    host: str = "127.0.0.1",
    port: int = 8099,
    model_id: Optional[str] = None,
    adapter_path: Optional[str] = None,
    auto_route: bool = True,
    mock: bool = False,
) -> ThreadingHTTPServer:
    rt_model, rt_adapter = resolve_default_runtime()
    engine = FieldCoderEngine(
        model_id=model_id or rt_model,
        adapter_path=adapter_path if adapter_path is not None else rt_adapter,
        mock=mock,
    )
    state = FieldCoderServerState(engine, auto_route=auto_route)
    return ThreadingHTTPServer((host, port), make_handler(state))


def main(argv: Optional[List[str]] = None) -> int:
    rt_model, rt_adapter = resolve_default_runtime()
    parser = argparse.ArgumentParser(description="Field Coder OpenAI-compatible HTTP/SSE server")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8099)
    parser.add_argument("--model", default=rt_model)
    parser.add_argument("--adapter", default=rt_adapter)
    parser.add_argument("--no-auto-route", action="store_true", help="Disable dynamic TaskRouter adapter switching")
    parser.add_argument("--mock", action="store_true")
    args = parser.parse_args(argv)

    srv = create_server(
        host=args.host,
        port=args.port,
        model_id=args.model,
        adapter_path=args.adapter,
        auto_route=not args.no_auto_route,
        mock=args.mock,
    )
    sys.stderr.write(
        f"[field-coder-server] Listening on http://{args.host}:{args.port} "
        f"(model={args.model}, auto_route={not args.no_auto_route})\n"
    )
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        srv.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
