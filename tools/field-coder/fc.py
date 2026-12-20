#!/usr/bin/env python3
"""Field Coder CLI (`field-coder` / `fc.py`).

Subcommands:
  code     Generate node code (Field, Sketch, GLSL, Formula, Equation)
  patch    Generate a full .inf patch + run patch-layout + verify render
  edit     Generate and optionally apply propose JSON edits
  fix      Check a file or patch with Infinite compiler and repair it
  iterate  Pull existing code from file or live node, modify it, verify & push
  wsp      Inspect/compose/route Weight-Space-Projected adapters (wsp.py)
  serve    Start the OpenAI-compatible HTTP/SSE + Field Coder server
  card     Run one task card: a checked edit or a typed hand-back (Block 3)
  bench    Run frozen benchmark evaluation (bench.py)

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import importlib
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any, Dict, List, Optional

TOOL_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOL_DIR.parent.parent
PATCH_LAYOUT_PY = REPO_ROOT / "tools" / "patch-layout.py"

if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

from engine import (  # noqa: E402
    ATTRIBUTION,
    CODE_KINDS,
    DEFAULT_MODEL,
    FieldCoderEngine,
    GenerationResult,
    get_oracle_bin,
    make_engine,
    resolve_default_runtime,
    retrieve_knowledge_context,
    sanitize_output,
    strip_thinking,
    verify_artifact,
)

KIND_EXT = {
    "field-pixel": ".field",
    "field-synth": ".synth.field",
    "field-effect": ".effect.field",
    "field-notes": ".notes.field",
    "field-primitive": ".primitive.field",
    "field-modifier": ".modifier.field",
    "sketch": ".sketch.js",
    "sketch3d": ".sketch3d.js",
    "shadertoy": ".glsl",
    "formula": ".formula",
    "equation": ".equation",
}


def _infer_kind_from_path(path: Path) -> str:
    name = path.name.lower()
    if name.endswith(".inf"):
        return "patch"
    for kind, ext in KIND_EXT.items():
        if name.endswith(ext):
            return kind
    if name.endswith(".js"):
        return "sketch"
    if name.endswith(".field"):
        return "field-pixel"
    return "field-pixel"


def _run_infinite_cli(args: List[str], stdin_text: Optional[str] = None, bin_path: Optional[str] = None) -> subprocess.CompletedProcess[str]:
    cmd = [bin_path or get_oracle_bin(), "--cli"] + args
    return subprocess.run(
        cmd,
        input=stdin_text,
        capture_output=True,
        text=True,
        check=False,
    )


def _emit_result(res: Dict[str, Any], as_json: bool, text_body: Optional[str] = None) -> int:
    if as_json:
        out = dict(res)
        out.setdefault("attribution", ATTRIBUTION)
        print(json.dumps(out, indent=2, ensure_ascii=False))
    else:
        if text_body is not None:
            print(text_body)
        elif "output" in res:
            print(res["output"])
        else:
            print(json.dumps(res, indent=2, ensure_ascii=False))
        if not res.get("ok", True) and res.get("errors"):
            for err in res["errors"]:
                print(f"[error] {err.get('code', 'E')}: {err.get('message', err)}", file=sys.stderr)
    return 0 if res.get("ok", True) else 1


def _build_engine(args: argparse.Namespace) -> FieldCoderEngine:
    rt_model, rt_adapter = resolve_default_runtime()
    return make_engine(
        model_id=getattr(args, "model", None) or rt_model,
        adapter_path=getattr(args, "adapter", None) if getattr(args, "adapter", None) is not None else rt_adapter,
        mock=bool(getattr(args, "mock", False)),
    )


# ---- Subcommand Handlers --------------------------------------------------------------------------

def cmd_code(args: argparse.Namespace) -> int:
    eng = _build_engine(args)
    res: GenerationResult = eng.generate_verified(
        domain=args.kind,
        user_prompt=args.prompt,
        max_tokens=args.max_tokens,
        max_repairs=0 if args.no_repair else 2,
        verify=True,
        want_render=args.verify_render,
        bin_path=args.bin,
    )
    payload = res.to_dict()

    if args.out:
        out_path = Path(args.out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(res.output + "\n", encoding="utf-8")
        payload["out_file"] = str(out_path)

    if args.push:
        ext = KIND_EXT.get(args.kind, ".field")
        with tempfile.NamedTemporaryFile("w", suffix=ext, delete=False, encoding="utf-8") as tf:
            tf.write(res.output + "\n")
            tmp_path = tf.name
        try:
            cli_args = ["code", "push", tmp_path, "--node", args.push]
            if args.patch:
                cli_args += ["--patch", args.patch]
            proc = _run_infinite_cli(cli_args, bin_path=args.bin)
            payload["pushed"] = proc.returncode == 0
            payload["push_stdout"] = proc.stdout.strip()
            if proc.returncode != 0:
                payload["push_stderr"] = proc.stderr.strip()
                payload["ok"] = False
        finally:
            try:
                os.unlink(tmp_path)
            except OSError:
                pass

    return _emit_result(payload, args.json, text_body=res.output)


def cmd_patch(args: argparse.Namespace) -> int:
    eng = _build_engine(args)
    patch_prompt = args.prompt
    low_p = patch_prompt.lower()
    if ".inf" not in low_p and "infinite-patch" not in low_p:
        patch_prompt = f"Write a valid `.inf` patch: {patch_prompt}"
    res: GenerationResult = eng.generate_verified(
        domain="patch",
        user_prompt=patch_prompt,
        max_tokens=args.max_tokens,
        max_repairs=0 if args.no_repair else 2,
        verify=True,
        want_render=args.verify_render,
        best_of=1 if args.no_repair else 2,
        bin_path=args.bin,
    )
    patch_text = res.output
    if not res.ok and not args.no_repair:
        try:
            grammar = importlib.import_module("grammar")
            canon = grammar.canonicalize_inf_patch(patch_text)
            if canon != patch_text:
                recheck = verify_artifact(canon, domain="patch", want_render=args.verify_render, bin_path=args.bin)
                if recheck["compiled"] or len(recheck["errors"]) < len(res.errors):
                    patch_text = canon
                    res.output = canon
                    res.compiled = recheck["compiled"]
                    res.oracle_ok = recheck["oracle_ok"]
                    res.ok = recheck["ok"]
                    res.errors = recheck["errors"]
        except Exception:
            pass
    out_path: Optional[Path] = Path(args.out) if args.out else None

    # Write to target (or temp file) so patch-layout.py can lay out node positions cleanly
    tmp_created = False
    if out_path is None:
        tf = tempfile.NamedTemporaryFile("w", suffix=".inf", delete=False, encoding="utf-8")
        tf.write(patch_text + "\n")
        tf.close()
        work_path = Path(tf.name)
        tmp_created = True
    else:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(patch_text + "\n", encoding="utf-8")
        work_path = out_path

    payload = res.to_dict()
    try:
        if PATCH_LAYOUT_PY.exists():
            lp = subprocess.run(
                [sys.executable, str(PATCH_LAYOUT_PY), str(work_path)],
                capture_output=True,
                text=True,
                check=False,
            )
            payload["layout_applied"] = lp.returncode == 0
            if lp.returncode == 0:
                patch_text = work_path.read_text(encoding="utf-8")
                payload["output"] = patch_text

        # Re-verify render/compile stats after layout if requested
        if args.verify_render:
            post_ver = verify_artifact(patch_text, domain="patch", want_render=True, bin_path=args.bin)
            payload["render_stats"] = post_ver.get("render_stats", payload.get("render_stats", {}))
            payload["ok"] = post_ver["ok"]
            payload["errors"] = post_ver["errors"]

        if args.apply:
            ap = _run_infinite_cli(["apply", str(work_path)], bin_path=args.bin)
            payload["applied"] = ap.returncode == 0
            payload["apply_stdout"] = ap.stdout.strip()
            if ap.returncode != 0:
                payload["apply_stderr"] = ap.stderr.strip()
                payload["ok"] = False

        if out_path is not None:
            payload["out_file"] = str(out_path)
    finally:
        if tmp_created:
            try:
                os.unlink(work_path)
            except OSError:
                pass

    return _emit_result(payload, args.json, text_body=payload["output"])


def cmd_edit(args: argparse.Namespace) -> int:
    start_patch = ""
    if args.patch:
        start_patch = Path(args.patch).read_text(encoding="utf-8")

    eng = _build_engine(args)
    edit_prompt = args.prompt
    if "propose" not in edit_prompt.lower() and "json" not in edit_prompt.lower():
        edit_prompt = f"Emit a JSON `propose` call array to edit this `.inf` patch: {edit_prompt}"
    res: GenerationResult = eng.generate_verified(
        domain="propose",
        user_prompt=edit_prompt,
        context={"patch": start_patch} if start_patch else None,
        max_tokens=args.max_tokens,
        max_repairs=0 if args.no_repair else 2,
        verify=True,
        start_patch=start_patch,
        bin_path=args.bin,
    )
    payload = res.to_dict()

    try:
        calls = json.loads(res.output)
    except Exception:
        calls = []

    if args.patch and args.out and isinstance(calls, list):
        try:
            oracles = importlib.import_module("oracles")
            if hasattr(oracles, "apply_propose_calls"):
                new_patch = oracles.apply_propose_calls(start_patch, calls)
                out_path = Path(args.out)
                out_path.parent.mkdir(parents=True, exist_ok=True)
                out_path.write_text(new_patch, encoding="utf-8")
                payload["out_file"] = str(out_path)
        except Exception as exc:
            payload["ok"] = False
            payload["errors"].append({"code": "E_APPLY_PROPOSE", "message": str(exc)})

    if args.live and isinstance(calls, list):
        proc = _run_infinite_cli(["batch", "-"], stdin_text=json.dumps(calls), bin_path=args.bin)
        payload["live_applied"] = proc.returncode == 0
        payload["live_stdout"] = proc.stdout.strip()
        if proc.returncode != 0:
            payload["live_stderr"] = proc.stderr.strip()
            payload["ok"] = False

    return _emit_result(payload, args.json, text_body=res.output)


def cmd_fix(args: argparse.Namespace) -> int:
    target = Path(args.file)
    if not target.exists():
        return _emit_result(
            {"ok": False, "errors": [{"code": "E_NOT_FOUND", "message": f"File not found: {target}"}]},
            args.json,
        )

    source_text = target.read_text(encoding="utf-8")
    kind = args.kind or _infer_kind_from_path(target)

    # First check with Infinite compiler / oracle
    initial_ver = verify_artifact(source_text, domain=kind, bin_path=args.bin)
    if initial_ver["ok"]:
        payload = {
            "ok": True,
            "domain": kind,
            "file": str(target),
            "already_valid": True,
            "output": source_text,
            "repairs": 0,
            "errors": [],
            "attribution": ATTRIBUTION,
        }
        return _emit_result(payload, args.json, text_body=source_text)

    eng = _build_engine(args)
    repair_prompt = (
        f"Fix the following `{kind}` source so it compiles and passes Infinite verification cleanly.\n"
        f"Exact errors:\n{json.dumps(initial_ver['errors'], indent=2)}\n\n"
        f"Source:\n```\n{source_text}\n```"
    )
    res: GenerationResult = eng.generate_verified(
        domain=kind,
        user_prompt=repair_prompt,
        max_tokens=args.max_tokens,
        max_repairs=0 if args.no_repair else 2,
        verify=True,
        prompt_domain_override="fix",
        bin_path=args.bin,
    )
    payload = res.to_dict()
    payload["file"] = str(target)

    if args.in_place and res.ok:
        target.write_text(res.output + "\n", encoding="utf-8")
        payload["written_in_place"] = True

    return _emit_result(payload, args.json, text_body=res.output)


def cmd_iterate(args: argparse.Namespace) -> int:
    if not args.file and not args.node:
        return _emit_result(
            {"ok": False, "errors": [{"code": "E_ARGS", "message": "Provide --file or --node"}]},
            args.json,
        )

    current_code = ""
    kind = args.kind
    if args.file:
        p = Path(args.file)
        if not p.exists():
            return _emit_result(
                {"ok": False, "errors": [{"code": "E_NOT_FOUND", "message": f"File not found: {p}"}]},
                args.json,
            )
        current_code = p.read_text(encoding="utf-8")
        if not kind:
            kind = _infer_kind_from_path(p)
    else:
        pull_args = ["code", "pull", args.node]
        if args.patch:
            pull_args += ["--patch", args.patch]
        proc = _run_infinite_cli(pull_args, bin_path=args.bin)
        if proc.returncode != 0:
            return _emit_result(
                {"ok": False, "errors": [{"code": "E_PULL", "message": proc.stderr.strip() or proc.stdout.strip()}]},
                args.json,
            )
        current_code = proc.stdout
        if not kind:
            kind = "field-pixel"

    eng = _build_engine(args)
    iter_prompt = (
        f"Modify the following `{kind}` code according to this instruction: {args.instruction}\n\n"
        f"Current code:\n```\n{current_code}\n```\n\n"
        f"Return the complete updated `{kind}` code."
    )
    res: GenerationResult = eng.generate_verified(
        domain=kind,
        user_prompt=iter_prompt,
        max_tokens=args.max_tokens,
        max_repairs=0 if args.no_repair else 2,
        verify=True,
        want_render=args.verify_render,
        prompt_domain_override="iterate",
        bin_path=args.bin,
    )
    payload = res.to_dict()

    if args.file and args.in_place and res.ok:
        Path(args.file).write_text(res.output + "\n", encoding="utf-8")
        payload["written_in_place"] = True

    if args.node and res.ok:
        ext = KIND_EXT.get(kind, ".field")
        with tempfile.NamedTemporaryFile("w", suffix=ext, delete=False, encoding="utf-8") as tf:
            tf.write(res.output + "\n")
            tmp_path = tf.name
        try:
            push_args = ["code", "push", tmp_path, "--node", args.node]
            if args.patch:
                push_args += ["--patch", args.patch]
            proc = _run_infinite_cli(push_args, bin_path=args.bin)
            payload["pushed"] = proc.returncode == 0
            if proc.returncode != 0:
                payload["ok"] = False
                payload["errors"].append({"code": "E_PUSH", "message": proc.stderr.strip() or proc.stdout.strip()})
        finally:
            try:
                os.unlink(tmp_path)
            except OSError:
                pass

    return _emit_result(payload, args.json, text_body=res.output)


def cmd_wsp(args: argparse.Namespace) -> int:
    try:
        wsp = importlib.import_module("wsp")
    except ImportError as exc:
        return _emit_result({"ok": False, "errors": [{"code": "E_IMPORT", "message": f"wsp.py unavailable: {exc}"}]}, True)

    return int(wsp.main(args.wsp_args))


def cmd_serve(args: argparse.Namespace) -> int:
    import server

    return server.main(
        [
            "--host",
            args.host,
            "--port",
            str(args.port),
            "--model",
            args.model,
            *(["--adapter", args.adapter] if args.adapter else []),
            *(["--mock"] if args.mock else []),
        ]
    )


def _resident_card(card_obj: Any, port: int) -> Optional[Dict[str, Any]]:
    """Run the card on a resident `field-coder serve`, if one answers; None when none does."""
    import urllib.request  # noqa: PLC0415

    base = f"http://127.0.0.1:{port}"
    try:
        with urllib.request.urlopen(base + "/health", timeout=0.3) as r:
            if r.status != 200:
                return None
    except Exception:
        return None
    req = urllib.request.Request(base + "/v1/field-coder/card", data=json.dumps(card_obj).encode("utf-8"),
                                 headers={"Content-Type": "application/json"}, method="POST")
    with urllib.request.urlopen(req, timeout=120) as r:
        return json.loads(r.read().decode("utf-8"))


def cmd_card(args: argparse.Namespace) -> int:
    """Plan Block 3.2: one task card in, a checked edit or a typed hand-back out (JSON on stdout)."""
    import card as card_mod  # noqa: PLC0415

    text = sys.stdin.read() if args.card == "-" else Path(args.card).read_text(encoding="utf-8")
    card_obj = card_mod.load_card(text)
    result = None
    if not args.mock and not args.no_resident and not card_mod.validate_card(card_obj):
        try:
            result = _resident_card(card_obj, args.port)
        except Exception as exc:
            print(f"[field-coder] resident server failed, running here: {exc}", file=sys.stderr)
    if result is None:
        engine = None if card_mod.validate_card(card_obj) else make_engine(mock=args.mock)
        result = card_mod.run_card(card_obj, engine=engine, bin_path=args.bin)
    print(json.dumps(result, ensure_ascii=False))
    return card_mod.exit_code(result)


def cmd_keeper(args: argparse.Namespace) -> int:
    """Run the resident llama-server for an installed pack (started by the pack itself, not by people)."""
    from engine import BUILD_DIR  # noqa: PLC0415
    from llama_backend import keeper_main  # noqa: PLC0415
    return keeper_main(BUILD_DIR)


def cmd_bench(args: argparse.Namespace) -> int:
    import bench

    return bench.main(args.bench_args)


def cmd_ask(args: argparse.Namespace) -> int:
    """Offline zero-hallucination Q&A grounded in `infinite_knowledge.sqlite` (manuals, ai-skills, CLI, nodes)."""
    q = " ".join(args.question).strip()
    ctx = retrieve_knowledge_context(q, k=args.top_k)
    if args.sources_only or not q:
        return _emit_result({"ok": bool(ctx), "query": q, "context": ctx}, args.json, text_body=ctx or "No matching Infinite documentation found.")
    eng = _build_engine(args)
    sys_msg = (
        "You are Infinite Field Coder, an offline assistant built into Infinite. "
        "Answer ONLY from the provided Infinite documentation, CLI reference, and node cards. "
        "Be concise, exact, and never invent flags, nodes, or parameters."
    )
    user_msg = f"Reference from Infinite docs/CLI/nodes:\n\n{ctx}\n\nQuestion: {q}" if ctx else q
    messages = [{"role": "system", "content": sys_msg}, {"role": "user", "content": user_msg}]
    if eng.mock:
        answer = ctx or "[mock] No matching Infinite documentation found."
    else:
        out_txt, _met = eng.generate_raw(messages, max_tokens=args.max_tokens, temp=0.1)
        answer = strip_thinking(out_txt).strip()
    return _emit_result({"ok": True, "query": q, "output": answer, "has_context": bool(ctx)}, args.json, text_body=answer)


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="field-coder",
        description="Field Coder CLI — local MLX code/patch/edit engine for Infinite.",
    )
    sub = parser.add_subparsers(dest="command", required=True)

    def add_common(p: argparse.Namespace if False else argparse.ArgumentParser) -> None:
        rt_model, rt_adapter = resolve_default_runtime()
        p.add_argument("--model", default=rt_model, help="MLX model ID or path")
        p.add_argument("--adapter", default=rt_adapter, help="Optional LoRA adapter path")
        p.add_argument("--max-tokens", type=int, default=512, help="Max generation tokens")
        p.add_argument("--no-repair", action="store_true", help="Disable closed-loop compiler repair")
        p.add_argument("--bin", default=None, help="Path to Infinite binary")
        p.add_argument("--mock", action="store_true", help="Use mock model output (no MLX load)")
        p.add_argument("--json", action="store_true", help="Emit JSON output")

    # code
    p_code = sub.add_parser("code", help="Generate Infinite node code")
    p_code.add_argument("prompt", help="Natural-language code specification")
    p_code.add_argument("--kind", choices=CODE_KINDS, default="field-pixel")
    p_code.add_argument("--out", default=None, help="Write generated code to file")
    p_code.add_argument("--push", default=None, help="Push generated code to live/patch node")
    p_code.add_argument("--patch", default=None, help="Optional .inf patch path for --push")
    p_code.add_argument("--verify-render", action="store_true", help="Verify render output via oracle")
    add_common(p_code)
    p_code.set_defaults(func=cmd_code)

    # patch
    p_patch = sub.add_parser("patch", help="Generate a full .inf patch")
    p_patch.add_argument("prompt", help="Patch description")
    p_patch.add_argument("--out", default=None, help="Output .inf path")
    p_patch.add_argument("--apply", action="store_true", help="Apply patch to live Infinite via --cli apply")
    p_patch.add_argument("--verify-render", action="store_true", help="Verify visual render via oracle")
    add_common(p_patch)
    p_patch.set_defaults(func=cmd_patch)

    # edit
    p_edit = sub.add_parser("edit", help="Generate propose JSON edits")
    p_edit.add_argument("prompt", help="Edit instruction")
    p_edit.add_argument("--patch", default=None, help="Input .inf patch")
    p_edit.add_argument("--out", default=None, help="Output .inf patch after applying propose calls")
    p_edit.add_argument("--live", action="store_true", help="Apply propose calls to live Infinite via batch -")
    add_common(p_edit)
    p_edit.set_defaults(func=cmd_edit)

    # fix
    p_fix = sub.add_parser("fix", help="Check and repair a code or .inf file")
    p_fix.add_argument("file", help="Path to code file or .inf patch")
    p_fix.add_argument("--kind", choices=CODE_KINDS + ("patch",), default=None)
    p_fix.add_argument("--in-place", action="store_true", help="Overwrite input file if fixed")
    add_common(p_fix)
    p_fix.set_defaults(func=cmd_fix)

    # iterate
    p_iter = sub.add_parser("iterate", help="Iterate on an existing code file or live node")
    p_iter.add_argument("instruction", help="Change instruction")
    p_iter.add_argument("--file", default=None, help="Code file to read (and optionally update with --in-place)")
    p_iter.add_argument("--node", default=None, help="Live node ref to pull from and push to")
    p_iter.add_argument("--patch", default=None, help="Optional .inf patch path for --node")
    p_iter.add_argument("--kind", choices=CODE_KINDS, default=None)
    p_iter.add_argument("--in-place", action="store_true", help="Write updated code back to --file")
    p_iter.add_argument("--verify-render", action="store_true", help="Verify render output via oracle")
    add_common(p_iter)
    p_iter.set_defaults(func=cmd_iterate)

    # wsp
    p_wsp = sub.add_parser("wsp", help="Weight-Space-Projected adapter inspection & composition")
    p_wsp.add_argument("wsp_args", nargs=argparse.REMAINDER)
    p_wsp.set_defaults(func=cmd_wsp)

    # serve
    p_srv = sub.add_parser("serve", help="Run OpenAI-compatible HTTP/SSE + Field Coder server")
    p_srv.add_argument("--host", default="127.0.0.1")
    p_srv.add_argument("--port", type=int, default=8099)
    p_srv.add_argument("--model", default=DEFAULT_MODEL)
    p_srv.add_argument("--adapter", default=None)
    p_srv.add_argument("--mock", action="store_true")
    p_srv.set_defaults(func=cmd_serve)

    # card
    p_card = sub.add_parser("card", help="Run one task card: a checked edit or a typed hand-back")
    p_card.add_argument("card", help="Card JSON file, or - for stdin")
    p_card.add_argument("--port", type=int, default=8099, help="Resident `serve` port tried first")
    p_card.add_argument("--no-resident", action="store_true", help="Do not try a resident server")
    p_card.add_argument("--bin", default=None, help="Path to Infinite binary")
    p_card.add_argument("--mock", action="store_true", help="Use mock model output (no MLX load)")
    p_card.set_defaults(func=cmd_card)

    # bench
    p_keep = sub.add_parser("keeper", help="Run the pack's resident llama-server until it is idle (internal)")
    p_keep.set_defaults(func=cmd_keeper)

    p_ask = sub.add_parser("ask", help="Offline Q&A grounded in Infinite manuals, ai-skills, CLI, and node cards")
    p_ask.add_argument("question", nargs="+", help="Question about Infinite, Field language, nodes, or CLI")
    p_ask.add_argument("--top-k", type=int, default=4, help="Number of knowledge chunks to retrieve")
    p_ask.add_argument("--sources-only", action="store_true", help="Print retrieved docs without loading the model")
    add_common(p_ask)
    p_ask.set_defaults(func=cmd_ask)

    p_bench = sub.add_parser("bench", help="Run Field Coder benchmark harness")
    p_bench.add_argument("bench_args", nargs=argparse.REMAINDER)
    p_bench.set_defaults(func=cmd_bench)

    return parser


def main(argv: Optional[List[str]] = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return int(args.func(args))


if __name__ == "__main__":
    sys.exit(main())
