#!/usr/bin/env python3
"""Headless MLX inference engine, prefix KV-cache pinning, output sanitization,
and closed-loop Infinite compiler repair for Field Coder.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import concurrent.futures
import copy
import importlib
import json
import os
import queue
import re
import sys
import threading
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Callable, Dict, Iterable, List, Optional, Tuple

TOOL_DIR = Path(__file__).resolve().parent
REPO_ROOT = TOOL_DIR.parent.parent
# An installed extension pack sets FIELD_CODER_HOME (Infinite passes it): adapters, model and runtime.json live there.
BUILD_DIR = Path(os.environ["FIELD_CODER_HOME"]) if os.environ.get("FIELD_CODER_HOME") else REPO_ROOT / "build" / "field-coder"
HF_CACHE_DIR = BUILD_DIR / "hf-cache"
# The checker: INFINITE_BIN (Infinite passes its own binary), else a dev build next to this source tree.
DEFAULT_BIN = os.environ.get("INFINITE_BIN") or str(REPO_ROOT.parent / "repo" / "build-dev" / "Infinite.app" / "Contents" / "MacOS" / "Infinite")
if not os.path.exists(DEFAULT_BIN):
    alt_bin = REPO_ROOT / "build-dev" / "Infinite.app" / "Contents" / "MacOS" / "Infinite"
    if alt_bin.exists():
        DEFAULT_BIN = str(alt_bin)

DEFAULT_MODEL = os.environ.get("FIELD_CODER_MODEL", "mlx-community/Qwen3.5-0.8B-4bit")
DEFAULT_CODER_MODEL = "mlx-community/Qwen2.5-Coder-1.5B-Instruct-4bit"


def make_engine(model_id: Optional[str] = None, adapter_path: Optional[str] = None, mock: bool = False) -> Any:
    """The engine for this install: llama.cpp when FIELD_CODER_HOME holds a pack's runtime.json, else MLX."""
    if not mock:
        try:
            from llama_backend import LlamaEngine, runtime_manifest  # noqa: PLC0415
            manifest = runtime_manifest(BUILD_DIR)
            if manifest is not None:
                return LlamaEngine(BUILD_DIR, manifest)
        except ImportError:
            pass
    if model_id is None:
        model_id, rt_adapter = resolve_default_runtime()
        adapter_path = adapter_path or rt_adapter
    return FieldCoderEngine(model_id=model_id, adapter_path=adapter_path, mock=mock)


def resolve_default_runtime() -> Tuple[str, Optional[str]]:
    """Return (default_model_id, default_adapter_path) preferring trained 1.5B unified-dpo when present."""
    env_model = os.environ.get("FIELD_CODER_MODEL")
    env_adapter = os.environ.get("FIELD_CODER_ADAPTER")
    if env_model:
        return env_model, env_adapter
    unified_dpo = BUILD_DIR / "adapters" / "unified-dpo"
    if unified_dpo.exists():
        return DEFAULT_CODER_MODEL, (env_adapter or str(unified_dpo))
    return DEFAULT_MODEL, env_adapter


def resolve_best_adapter(
    domain_or_kind: str,
    prompt: str = "",
    model_id: str = DEFAULT_CODER_MODEL,
    pillar_hint: Optional[str] = None,
) -> Tuple[Optional[str], Optional[str]]:
    """Hybrid TaskRouter adapter selection: returns (adapter_path, prompt_domain_override).

    Routes each pillar to its empirically strongest local adapter (validated on dev_v1):
      - sound              -> 1.5b/sound (domain prompt)
      - 3d                 -> 1.5b/3d (domain prompt)
      - visual             -> 1.5b/unified_dpo (unified prompt; DPO beats SFT-only on visual)
      - graph/fix/iterate  -> 1.5b/unified_dpo (unified prompt)
    """
    sub = "0.8b" if "0.8B" in model_id else ("3b" if "3B" in model_id else "1.5b")
    pillar = pillar_hint or resolve_prompt_domain(domain_or_kind)
    if pillar not in ("sound", "visual", "3d", "graph", "fix", "iterate"):
        pillar = "visual"
        try:
            wsp = importlib.import_module("wsp")
            if hasattr(wsp, "TaskRouter"):
                weights = wsp.TaskRouter().route(prompt, kind=domain_or_kind)
                if isinstance(weights, dict) and weights:
                    pillar = max(weights, key=lambda k: weights[k])
        except Exception:
            pass

    unified_cands = (
        BUILD_DIR / "adapters" / sub / "unified_dpo",
        BUILD_DIR / "adapters" / sub / "unified_sft",
        BUILD_DIR / "adapters" / ("unified-dpo-0.8b" if sub == "0.8b" else "unified-dpo"),
    )
    unified_path = next((str(p) for p in unified_cands if p.exists()), None)

    if pillar == "sound":
        for cand in (BUILD_DIR / "adapters" / sub / "sound_v2", BUILD_DIR / "adapters" / sub / "sound"):
            if cand.exists():
                return str(cand), "sound"
    elif pillar == "3d":
        for cand in (BUILD_DIR / "adapters" / sub / "3d_v2", BUILD_DIR / "adapters" / sub / "3d"):
            if cand.exists():
                return str(cand), "3d"
    elif pillar == "visual":
        if sub == "3b" and (BUILD_DIR / "adapters" / sub / "visual").exists():
            return str(BUILD_DIR / "adapters" / sub / "visual"), "visual"
        if unified_path:
            return unified_path, "unified"
        for cand in (BUILD_DIR / "adapters" / sub / "visual_v2", BUILD_DIR / "adapters" / sub / "visual"):
            if cand.exists():
                return str(cand), "visual"
    elif pillar in ("graph", "fix", "iterate"):
        if unified_path:
            return unified_path, "unified"
        for cand in (
            BUILD_DIR / "adapters" / sub / f"{pillar}_v2",
            BUILD_DIR / "adapters" / sub / pillar,
        ):
            if cand.exists():
                return str(cand), pillar

    return unified_path, ("unified" if unified_path else pillar)

ATTRIBUTION: Dict[str, str] = {
    "creator": "Naman Soni (n1m21n)",
    "credit_line": "Infinite, by Naman Soni (n1m21n), https://infinitedevices.org",
    "url": "https://infinitedevices.org",
}

if str(TOOL_DIR) not in sys.path:
    sys.path.insert(0, str(TOOL_DIR))

if HF_CACHE_DIR.exists() and "HF_HOME" not in os.environ:
    os.environ["HF_HOME"] = str(HF_CACHE_DIR)

CODE_KINDS = (
    "field-pixel",
    "field-synth",
    "field-effect",
    "field-notes",
    "field-primitive",
    "field-modifier",
    "sketch",
    "sketch3d",
    "shadertoy",
    "formula",
    "equation",
)

ALL_DOMAINS = CODE_KINDS + ("patch", "propose")

DOMAIN_PROMPT_MAP: Dict[str, str] = {
    "field-pixel": "visual",
    "sketch": "visual",
    "formula": "visual",
    "shadertoy": "visual",
    "visual": "visual",
    "field-synth": "sound",
    "field-effect": "sound",
    "field-notes": "sound",
    "equation": "sound",
    "sound": "sound",
    "field-primitive": "3d",
    "field-modifier": "3d",
    "sketch3d": "3d",
    "3d": "3d",
    "patch": "graph",
    "inf": "graph",
    "propose": "graph",
    "graph": "graph",
    "fix": "fix",
    "iterate": "iterate",
    "unified": "unified",
}


def resolve_prompt_domain(domain: str) -> str:
    """Map any granular Infinite kind or task name to a prompts.DOMAIN_PROMPTS key."""
    return DOMAIN_PROMPT_MAP.get(domain, "unified")


_FALLBACK_DOMAIN_PROMPTS: Dict[str, str] = {
    "visual": "You are Infinite Field Coder (Visual). Output ONLY valid Infinite code.",
    "sound": "You are Infinite Field Coder (Sound). Output ONLY valid Infinite code.",
    "3d": "You are Infinite Field Coder (3D). Output ONLY valid Infinite code.",
    "graph": "You are Infinite Field Coder (Graph & Patch). Output ONLY valid .inf patch or propose JSON.",
    "fix": "You are Infinite Field Coder (Fix). Output ONLY the corrected code or .inf patch.",
    "iterate": "You are Infinite Field Coder (Iterate). Output ONLY the updated code or .inf patch.",
    "unified": "You are Infinite Field Coder. Output ONLY valid Infinite code, .inf patch, or propose JSON.",
}


def _load_prompts_mod():
    try:
        return importlib.import_module("prompts")
    except ImportError:
        return None


def _load_oracles_mod():
    try:
        return importlib.import_module("oracles")
    except ImportError:
        return None


def get_oracle_bin() -> str:
    oracles = _load_oracles_mod()
    if oracles is not None and hasattr(oracles, "DEFAULT_BIN"):
        return str(oracles.DEFAULT_BIN)
    return DEFAULT_BIN


def get_domain_prompt(domain: str, use_rag_docs: bool = False) -> str:
    prompt_domain = resolve_prompt_domain(domain)
    prompts = _load_prompts_mod()
    if prompts is not None:
        if use_rag_docs and hasattr(prompts, "RAG_DOCS_PROMPT"):
            return str(prompts.RAG_DOCS_PROMPT)
        if hasattr(prompts, "DOMAIN_PROMPTS"):
            return prompts.DOMAIN_PROMPTS.get(prompt_domain) or prompts.DOMAIN_PROMPTS.get("unified", "")
    return _FALLBACK_DOMAIN_PROMPTS.get(prompt_domain, _FALLBACK_DOMAIN_PROMPTS["unified"])


def build_messages(
    domain: str,
    user_prompt: str,
    context: Optional[Any] = None,
    use_rag_docs: bool = False,
    prompt_domain_override: Optional[str] = None,
) -> List[Dict[str, str]]:
    """Build chat messages using prompts.build_chat_messages when available."""
    prompt_domain = resolve_prompt_domain(prompt_domain_override or domain)
    tagged_prompt = user_prompt
    norm_kind = domain.replace("-", " ").lower()
    if domain not in ("visual", "sound", "3d", "graph", "fix", "iterate", "unified", "inf", "patch", "propose"):
        if domain.lower() not in user_prompt.lower() and norm_kind not in user_prompt.lower():
            tagged_prompt = f"[{domain}] {user_prompt}"
    elif domain in ("inf", "patch") and ".inf" not in user_prompt:
        # The adapters learned graph requests as "Write an `.inf` patch ..."; plain wording drifts to Field code.
        tagged_prompt = f"Write an `.inf` patch: {user_prompt}"
    elif domain == "propose" and "propose" not in user_prompt.lower():
        tagged_prompt = f"Return a JSON `propose` call array: {user_prompt}"

    prompts = _load_prompts_mod()
    if prompts is not None and hasattr(prompts, "build_chat_messages"):
        return list(
            prompts.build_chat_messages(
                prompt_domain,
                tagged_prompt,
                context=context,
                use_rag_docs=use_rag_docs,
            )
        )

    sys_prompt = get_domain_prompt(prompt_domain, use_rag_docs=use_rag_docs)
    content = tagged_prompt
    if context:
        ctx_str = json.dumps(context, ensure_ascii=False) if not isinstance(context, str) else context
        content = f"Context:\n{ctx_str}\n\nTask:\n{tagged_prompt}"
    return [
        {"role": "system", "content": sys_prompt},
        {"role": "user", "content": content},
    ]


# ---- Output Sanitization --------------------------------------------------------------------------

_THINK_BLOCK_RE = re.compile(r"<think>.*?</think>", re.DOTALL | re.IGNORECASE)
_THINK_UNCLOSED_RE = re.compile(r"<think>.*$", re.DOTALL | re.IGNORECASE)
_FENCE_RE = re.compile(r"```([a-zA-Z0-9_.\-]*)\s*\n(.*?)```", re.DOTALL)


def strip_thinking(text: str) -> str:
    """Remove Qwen3.5 <think>...</think> blocks cleanly."""
    cleaned = _THINK_BLOCK_RE.sub("", text)
    cleaned = _THINK_UNCLOSED_RE.sub("", cleaned)
    return cleaned.strip()


def _extract_json_payload(text: str) -> Optional[str]:
    """Find the cleanest JSON array or object payload in generated text."""
    stripped = text.strip()
    try:
        parsed = json.loads(stripped)
        if isinstance(parsed, dict) and "calls" in parsed and isinstance(parsed["calls"], list):
            return json.dumps(parsed["calls"], indent=2)
        if isinstance(parsed, dict) and "method" in parsed:
            return json.dumps([parsed], indent=2)
        if isinstance(parsed, (list, dict)):
            return json.dumps(parsed, indent=2)
    except Exception:
        pass

    # Scan for balanced [...] or {...}
    for open_ch, close_ch in (("[", "]"), ("{", "}")):
        start = stripped.find(open_ch)
        while start != -1:
            depth = 0
            in_str = False
            esc = False
            for idx in range(start, len(stripped)):
                ch = stripped[idx]
                if in_str:
                    if esc:
                        esc = False
                    elif ch == "\\":
                        esc = True
                    elif ch == '"':
                        in_str = False
                    continue
                if ch == '"':
                    in_str = True
                elif ch == open_ch:
                    depth += 1
                elif ch == close_ch:
                    depth -= 1
                    if depth == 0:
                        candidate = stripped[start : idx + 1]
                        try:
                            parsed = json.loads(candidate)
                            if isinstance(parsed, dict) and "calls" in parsed and isinstance(parsed["calls"], list):
                                return json.dumps(parsed["calls"], indent=2)
                            if isinstance(parsed, dict) and "method" in parsed:
                                return json.dumps([parsed], indent=2)
                            if isinstance(parsed, (list, dict)):
                                return json.dumps(parsed, indent=2)
                        except Exception:
                            break
                        break
            start = stripped.find(open_ch, start + 1)
    return None


def sanitize_output(raw_text: str, domain: str = "field-pixel") -> str:
    """Strip thinking tags, chat stop tokens, and markdown code fences to isolate clean target output."""
    text = strip_thinking(raw_text)
    if not text:
        return ""
    for tok in ("<|im_end|>", "<|im_start|>", "<|endoftext|>"):
        pos = text.find(tok)
        if pos != -1:
            text = text[:pos]
    text = text.strip()
    if not text:
        return ""

    matches = _FENCE_RE.findall(text)
    if matches:
        preferred_langs = {
            "propose": {"json"},
            "patch": {"inf", "patch", "ini", "text", ""},
            "inf": {"inf", "patch", "ini", "text", ""},
            "sketch": {"javascript", "js", "sketch"},
            "sketch3d": {"javascript", "js", "sketch3d"},
            "shadertoy": {"glsl", "c", "cpp"},
            "formula": {"glsl", "field", ""},
            "equation": {"equation", "math", "txt", ""},
        }.get(domain, {"field", "glsl", "javascript", "js", ""})

        chosen = None
        for lang, body in matches:
            if lang.lower() in preferred_langs:
                chosen = body.strip()
                break
        if chosen is None:
            chosen = max((body.strip() for _, body in matches), key=len)
        text = chosen

    if domain == "propose":
        extracted = _extract_json_payload(text)
        if extracted is not None:
            return extracted

    return text.strip()


# ---- Prompt Cache Helpers (mlx_lm 0.32.2) ---------------------------------------------------------

def clone_prompt_cache(cache: List[Any], mx: Any) -> List[Any]:
    """Deep-clone a prompt cache across KVCache, RotatingKVCache, and ArraysCache layers."""
    cloned: List[Any] = []
    for layer in cache:
        new_layer = layer.__class__.__new__(layer.__class__)
        for k, v in layer.__dict__.items():
            if isinstance(v, mx.array):
                # Keeping a reference in the pinned cache + mx.array copy isolates slice mutations.
                new_layer.__dict__[k] = mx.array(v)
            elif isinstance(v, list):
                new_layer.__dict__[k] = [
                    mx.array(item) if isinstance(item, mx.array) else copy.deepcopy(item)
                    for item in v
                ]
            elif isinstance(v, dict):
                new_layer.__dict__[k] = copy.deepcopy(v)
            else:
                new_layer.__dict__[k] = copy.copy(v)
        cloned.append(new_layer)
    return cloned


def format_chat_prompt(
    tokenizer: Any,
    messages: List[Dict[str, str]],
    add_generation_prompt: bool = True,
) -> str:
    """Apply chat template with enable_thinking=False when supported by tokenizer."""
    try:
        return tokenizer.apply_chat_template(
            messages,
            tokenize=False,
            add_generation_prompt=add_generation_prompt,
            enable_thinking=False,
        )
    except TypeError:
        return tokenizer.apply_chat_template(
            messages,
            tokenize=False,
            add_generation_prompt=add_generation_prompt,
        )


def compute_system_prefix_tokens(tokenizer: Any, system_prompt: str) -> List[int]:
    """Find the exact token prefix shared by all user turns sharing `system_prompt`.

    Works on tokenizers like Qwen3.5 that reject single-system-message templates.
    """
    m_a = [{"role": "system", "content": system_prompt}, {"role": "user", "content": "ALPHA_QUERY"}]
    m_b = [{"role": "system", "content": system_prompt}, {"role": "user", "content": "BETA_QUERY"}]
    txt_a = format_chat_prompt(tokenizer, m_a, add_generation_prompt=True)
    txt_b = format_chat_prompt(tokenizer, m_b, add_generation_prompt=True)
    ids_a = tokenizer.encode(txt_a, add_special_tokens=False)
    ids_b = tokenizer.encode(txt_b, add_special_tokens=False)
    k = 0
    lim = min(len(ids_a), len(ids_b))
    while k < lim and ids_a[k] == ids_b[k]:
        k += 1
    return list(ids_a[:k])


# ---- Oracle Integration & Repair Formatting -------------------------------------------------------

HEALTH_WARNING_CODES = frozenset({"W_BLACK_FRAME", "W_CLIPPING", "W_SILENT"})


def _extract_health_warnings(ver: Dict[str, Any]) -> List[Dict[str, Any]]:
    """Return generic Infinite engine health warnings (W_BLACK_FRAME, W_CLIPPING, W_SILENT)."""
    out: List[Dict[str, Any]] = []
    for w in ver.get("warnings") or []:
        if isinstance(w, dict):
            code = str(w.get("code", ""))
            if code in HEALTH_WARNING_CODES:
                out.append({
                    "code": code,
                    "message": str(w.get("message", code)),
                })
        elif isinstance(w, str):
            code = w.split(":", 1)[0].strip()
            if code in HEALTH_WARNING_CODES:
                out.append({"code": code, "message": w})
    return out


def _normalize_oracle_result(res: Any) -> Dict[str, Any]:
    if not isinstance(res, dict):
        return {
            "ok": bool(res),
            "compiled": bool(res),
            "oracle_ok": bool(res),
            "errors": [] if res else [{"code": "E_ORACLE", "message": "Verification failed"}],
            "warnings": [],
            "raw": res,
        }
    compiled = bool(res.get("compiled", res.get("compile_ok", res.get("ok", False))))
    oracle_ok = bool(compiled and res.get("oracle_ok", compiled))
    ok = bool(compiled and oracle_ok)
    errors = res.get("errors")
    if errors is None:
        err_msg = res.get("error") or res.get("message")
        if err_msg and not ok:
            errors = [{"code": res.get("code", "E_VERIFY"), "message": str(err_msg)}]
        else:
            errors = []
    norm_errors: List[Dict[str, Any]] = []
    for err in errors:
        if isinstance(err, dict):
            norm_errors.append(
                {
                    "code": err.get("code", "E_VERIFY"),
                    "line": err.get("line", 0),
                    "col": err.get("col", 0),
                    "message": err.get("message", str(err)),
                    "hint": err.get("hint", ""),
                }
            )
        else:
            norm_errors.append({"code": "E_VERIFY", "line": 0, "col": 0, "message": str(err), "hint": ""})
    return {
        "ok": ok,
        "compiled": compiled,
        "oracle_ok": oracle_ok,
        "errors": norm_errors,
        "warnings": list(res.get("warnings") or []),
        "render_stats": {
            "frame_stats": res.get("frame_stats", []),
            "audio_summary": res.get("audio_summary"),
            "pixel_diff": res.get("pixel_diff", 0.0),
            **(res.get("render_stats") or res.get("stats") or {}),
        },
        "raw": res,
    }


def verify_artifact(
    output_text: str,
    domain: str,
    want_render: bool = False,
    want_audio: bool = False,
    predicates: Optional[Any] = None,
    start_patch: Optional[str] = None,
    bin_path: Optional[str] = None,
) -> Dict[str, Any]:
    """Run the domain's Infinite compiler / render oracle via oracles.py."""
    oracles = _load_oracles_mod()
    if oracles is None:
        return {
            "ok": False,
            "compiled": False,
            "oracle_ok": False,
            "errors": [{"code": "E_NO_ORACLES", "line": 0, "col": 0, "message": "oracles.py is not available", "hint": ""}],
            "render_stats": {},
        }

    resolved_bin = bin_path or get_oracle_bin()
    if domain in ("patch", "inf"):
        raw = oracles.verify_patch(
            output_text,
            want_visual=want_render,
            want_audio=want_audio,
            predicates=predicates,
            bin_path=resolved_bin,
        )
        return _normalize_oracle_result(raw)

    if domain == "propose":
        try:
            calls = json.loads(output_text)
        except Exception as exc:
            return {
                "ok": False,
                "compiled": False,
                "oracle_ok": False,
                "errors": [{"code": "E_JSON", "line": 0, "col": 0, "message": f"Invalid propose JSON: {exc}", "hint": "Output a JSON array of {method, params} objects."}],
                "render_stats": {},
            }
        if not isinstance(calls, list):
            return {
                "ok": False,
                "compiled": False,
                "oracle_ok": False,
                "errors": [{"code": "E_JSON", "line": 0, "col": 0, "message": "propose output must be a JSON array of calls", "hint": ""}],
                "render_stats": {},
            }
        raw = oracles.verify_propose(
            start_patch or "",
            calls,
            predicates=predicates,
            want_visual=want_render,
            want_audio=want_audio,
            bin_path=resolved_bin,
        )
        return _normalize_oracle_result(raw)

    raw = oracles.verify_code(
        output_text,
        domain,
        want_render=bool(want_render or want_audio),
        predicates=predicates,
        bin_path=resolved_bin,
    )
    return _normalize_oracle_result(raw)


def _format_health_warnings_block(health_warnings: List[Dict[str, Any]]) -> str:
    if not health_warnings:
        return ""
    lines = ["Engine health warnings (fix these):"]
    for w in health_warnings:
        code = w.get("code", "")
        msg = w.get("message", code)
        if code == "W_BLACK_FRAME":
            lines.append(f"- {code}: {msg} (ensure non-zero visible color/brightness and valid output wiring)")
        elif code == "W_CLIPPING":
            lines.append(f"- {code}: {msg} (lower output gain or wrap with `tanh(...)` so peak stays below 0 dBFS)")
        elif code == "W_SILENT":
            lines.append(f"- {code}: {msg} (ensure non-zero audible output signal above -70 LUFS)")
        else:
            lines.append(f"- {code}: {msg}")
    return "\n".join(lines)


def format_repair_prompt(
    domain: str,
    prev_output: str,
    errors: List[Dict[str, Any]],
    health_warnings: Optional[List[Dict[str, Any]]] = None,
) -> str:
    """Format exact Infinite compiler diagnostics (plus grammar hints and health warnings) for a targeted repair turn."""
    warn_block = _format_health_warnings_block(health_warnings or [])
    try:
        grammar = importlib.import_module("grammar")
        if hasattr(grammar, "enrich_repair_prompt"):
            base = str(grammar.enrich_repair_prompt(domain, prev_output, errors))
            return f"{base}\n\n{warn_block}" if warn_block else base
    except Exception:
        pass
    err_json = json.dumps(errors, indent=2, ensure_ascii=False)
    extra = f"\n\n{warn_block}" if warn_block else ""
    return (
        f"Your previous `{domain}` output failed verification with these exact compiler/oracle errors:\n"
        f"{err_json}{extra}\n\n"
        f"Previous output:\n```\n{prev_output}\n```\n\n"
        f"Fix every error above and output ONLY the corrected `{domain}` code/payload with no explanation."
    )


# ---- Engine Class ---------------------------------------------------------------------------------

@dataclass
class GenerationResult:
    ok: bool
    domain: str
    output: str
    raw_output: str
    compiled: bool = False
    oracle_ok: bool = False
    errors: List[Dict[str, Any]] = field(default_factory=list)
    render_stats: Dict[str, Any] = field(default_factory=dict)
    repairs: int = 0
    ttft_ms: float = 0.0
    gen_ms: float = 0.0
    verify_ms: float = 0.0
    total_ms: float = 0.0
    prompt_tokens: int = 0
    cached_tokens: int = 0
    tokens_out: int = 0
    peak_memory_gb: float = 0.0
    model: str = ""
    adapter: Optional[str] = None
    budget_hit: bool = False

    def to_dict(self) -> Dict[str, Any]:
        return {
            "ok": self.ok,
            "domain": self.domain,
            "output": self.output,
            "compiled": self.compiled,
            "oracle_ok": self.oracle_ok,
            "errors": self.errors,
            "render_stats": self.render_stats,
            "repairs": self.repairs,
            "timings": {
                "ttft_ms": round(self.ttft_ms, 2),
                "gen_ms": round(self.gen_ms, 2),
                "verify_ms": round(self.verify_ms, 2),
                "total_ms": round(self.total_ms, 2),
            },
            "tokens": {
                "prompt": self.prompt_tokens,
                "cached": self.cached_tokens,
                "completion": self.tokens_out,
            },
            "peak_memory_gb": round(self.peak_memory_gb, 4),
            "model": self.model,
            "adapter": self.adapter,
            "attribution": ATTRIBUTION,
        }


class FieldCoderEngine:
    """Resident MLX inference engine with pinned system-prompt KV caches and closed-loop repair."""

    def __init__(
        self,
        model_id: str = DEFAULT_MODEL,
        adapter_path: Optional[str] = None,
        mock: bool = False,
    ) -> None:
        self.model_id = model_id
        self.adapter_path = adapter_path
        self.mock = mock
        self._lock = threading.Lock()
        self._executor = concurrent.futures.ThreadPoolExecutor(max_workers=1, thread_name_prefix="fc_mlx")
        self._mx: Any = None
        self._model: Any = None
        self._tokenizer: Any = None
        self._stream_generate: Any = None
        self._make_prompt_cache: Any = None
        self._make_sampler: Any = None
        self._load_adapters: Any = None
        self._prefix_cache: Dict[str, Tuple[List[int], List[Any]]] = {}

        if not self.mock:
            self._executor.submit(self._load_model, model_id, adapter_path).result()

    def ensure_ready(self) -> None:
        self._ensure_mlx()

    def _ensure_mlx(self) -> None:
        if self._mx is not None:
            return
        import mlx.core as mx
        from mlx_lm import load, stream_generate
        from mlx_lm.models.cache import make_prompt_cache
        from mlx_lm.sample_utils import make_logits_processors, make_sampler
        from mlx_lm.utils import load_adapters

        self._mx = mx
        self._mlx_load = load
        self._stream_generate = stream_generate
        self._make_prompt_cache = make_prompt_cache
        self._make_logits_processors = make_logits_processors
        self._make_sampler = make_sampler
        self._load_adapters = load_adapters

    def _load_model(self, model_id: str, adapter_path: Optional[str] = None) -> None:
        self._ensure_mlx()
        self._prefix_cache.clear()
        self._model = None
        self._tokenizer = None
        self._mx.clear_cache()

        kwargs: Dict[str, Any] = {}
        if adapter_path:
            kwargs["adapter_path"] = adapter_path
        self._model, self._tokenizer = self._mlx_load(model_id, **kwargs)
        # mlx_lm 0.29 may omit Qwen's <|im_end|> (151645) from eos_token_ids, causing generation to run to max_tokens.
        if hasattr(self._tokenizer, "add_eos_token"):
            for stop_tok in (getattr(self._tokenizer, "eos_token_id", None), "<|im_end|>"):
                if stop_tok is not None:
                    try:
                        self._tokenizer.add_eos_token(str(stop_tok))
                    except Exception:
                        pass
        self.model_id = model_id
        self.adapter_path = adapter_path

    def switch_model(self, model_id: Optional[str] = None, adapter_path: Optional[str] = None) -> None:
        """Switch base model or hot-swap LoRA adapter cleanly without leaking Metal memory."""
        if self.mock:
            if model_id:
                self.model_id = model_id
            self.adapter_path = adapter_path
            return
        with self._lock:
            def _do_switch() -> None:
                target_model = model_id or self.model_id
                if target_model == self.model_id and adapter_path == self.adapter_path and self._model is not None:
                    return
                if (
                    target_model == self.model_id
                    and adapter_path is not None
                    and self.adapter_path is None
                    and self._model is not None
                ):
                    self._prefix_cache.clear()
                    self._model = self._load_adapters(self._model, adapter_path)
                    self.adapter_path = adapter_path
                    self._mx.clear_cache()
                    return
                self._load_model(target_model, adapter_path)
            self._executor.submit(_do_switch).result()

    def _get_or_prefill_prefix(self, system_prompt: str) -> Tuple[List[int], List[Any]]:
        """Prefill and pin the system-prompt KV/linear-attention cache once per system prompt."""
        if system_prompt in self._prefix_cache:
            return self._prefix_cache[system_prompt]

        prefix_ids = compute_system_prefix_tokens(self._tokenizer, system_prompt)
        cache = self._make_prompt_cache(self._model)
        if prefix_ids:
            mx = self._mx
            chunk_size = 512
            for off in range(0, len(prefix_ids), chunk_size):
                chunk = mx.array([prefix_ids[off : off + chunk_size]])
                _ = self._model(chunk, cache=cache)
                mx.eval([c.state for c in cache])
            mx.clear_cache()
        # Cap cache dictionary size to avoid unbounded memory growth across custom prompts
        if len(self._prefix_cache) >= 16:
            oldest = next(iter(self._prefix_cache))
            del self._prefix_cache[oldest]
            self._mx.clear_cache()
        self._prefix_cache[system_prompt] = (prefix_ids, cache)
        return prefix_ids, cache

    def warm_prefix(self, domain: str, use_rag_docs: bool = False) -> int:
        """Warm the pinned KV cache for a domain ahead of queries. Returns cached token count."""
        if self.mock:
            return 0
        with self._lock:
            sys_prompt = get_domain_prompt(domain, use_rag_docs=use_rag_docs)
            def _do_warm() -> int:
                prefix_ids, _ = self._get_or_prefill_prefix(sys_prompt)
                return len(prefix_ids)
            return int(self._executor.submit(_do_warm).result())

    def _mock_generate(self, messages: List[Dict[str, str]], domain: Optional[str]) -> str:
        last = messages[-1]["content"] if messages else ""
        if domain == "patch":
            return "version 1\nnode 1 FieldPixel\nnode 2 Output\ncable 1 2\n"
        if domain == "propose":
            return json.dumps([{"method": "create_node", "params": {"type": "FieldPixel", "x": 100, "y": 100}}])
        if domain in ("sketch", "sketch3d"):
            return "function draw(api) {\n  api.clear(0, 0, 0, 1);\n}\n"
        if domain in ("formula", "equation"):
            return "sin(x * 6.28318)"
        return "// Mock Field Coder output for: " + last[:60] + "\nout color = vec4(uv, 0.5, 1.0);\n"

    def generate_raw(
        self,
        messages: List[Dict[str, str]],
        domain: Optional[str] = None,
        max_tokens: int = 1024,
        temp: float = 0.0,
        top_p: float = 1.0,
        stream_cb: Optional[Callable[[str], None]] = None,
    ) -> Tuple[str, Dict[str, Any]]:
        """Run a single generation pass reusing the pinned system KV cache when applicable."""
        t_start = time.perf_counter()
        if self.mock:
            text = self._mock_generate(messages, domain)
            if stream_cb:
                stream_cb(text)
            dt = (time.perf_counter() - t_start) * 1000.0
            return text, {
                "ttft_ms": dt * 0.2,
                "gen_ms": dt * 0.8,
                "total_ms": dt,
                "prompt_tokens": 32,
                "cached_tokens": 16,
                "tokens_out": max(1, len(text.split())),
                "peak_memory_gb": 0.0,
            }

        with self._lock:
            chunk_q: Optional[queue.Queue[Optional[str]]] = queue.Queue() if stream_cb else None

            def _worker_run() -> Tuple[str, Dict[str, Any]]:
                mx = self._mx
                full_text = format_chat_prompt(self._tokenizer, messages, add_generation_prompt=True)
                full_ids = self._tokenizer.encode(full_text, add_special_tokens=False)

                cached_tokens = 0
                prompt_ids = full_ids
                cloned_cache = None
                if messages and messages[0].get("role") == "system":
                    sys_prompt = messages[0].get("content", "")
                    prefix_ids, pinned_cache = self._get_or_prefill_prefix(sys_prompt)
                    if prefix_ids and len(full_ids) > len(prefix_ids) and full_ids[: len(prefix_ids)] == prefix_ids:
                        cached_tokens = len(prefix_ids)
                        prompt_ids = full_ids[len(prefix_ids) :]
                        cloned_cache = clone_prompt_cache(pinned_cache, mx)

                sampler = self._make_sampler(temp=float(temp), top_p=float(top_p))
                # Preserve exact greedy decoding on clean single-shot turn; enable mild anti-loop penalty on repair/sampled passes.
                logits_procs = None
                if temp > 0.0 or len(messages) > 2:
                    logits_procs = self._make_logits_processors(
                        repetition_penalty=1.06,
                        repetition_context_size=32,
                    )
                chunks: List[str] = []
                ttft_ms = 0.0
                tokens_out = 0
                peak_mem = 0.0
                first_seen = False

                gen_kwargs: Dict[str, Any] = {
                    "max_tokens": max_tokens,
                    "sampler": sampler,
                }
                if logits_procs is not None:
                    gen_kwargs["logits_processors"] = logits_procs
                if cloned_cache is not None:
                    gen_kwargs["prompt_cache"] = cloned_cache

                try:
                    for resp in self._stream_generate(self._model, self._tokenizer, prompt_ids, **gen_kwargs):
                        if not first_seen:
                            ttft_ms = (time.perf_counter() - t_start) * 1000.0
                            first_seen = True
                        if resp.text:
                            chunks.append(resp.text)
                            if chunk_q is not None:
                                chunk_q.put(resp.text)
                        tokens_out = resp.generation_tokens
                        peak_mem = resp.peak_memory
                finally:
                    if chunk_q is not None:
                        chunk_q.put(None)

                total_ms = (time.perf_counter() - t_start) * 1000.0
                if not first_seen:
                    ttft_ms = total_ms
                gen_ms = max(0.0, total_ms - ttft_ms)
                mx.clear_cache()
                return "".join(chunks), {
                    "ttft_ms": ttft_ms,
                    "gen_ms": gen_ms,
                    "total_ms": total_ms,
                    "prompt_tokens": len(full_ids),
                    "cached_tokens": cached_tokens,
                    "tokens_out": tokens_out,
                    "peak_memory_gb": peak_mem,
                }

            fut = self._executor.submit(_worker_run)
            if chunk_q is not None and stream_cb is not None:
                while True:
                    piece = chunk_q.get()
                    if piece is None:
                        break
                    stream_cb(piece)
            return fut.result()

    def route_for_task(self, domain: str, prompt: str) -> Optional[str]:
        """Dynamically switch to the optimal local adapter for (domain, prompt) via TaskRouter."""
        adapter, prompt_override = resolve_best_adapter(domain, prompt=prompt, model_id=self.model_id)
        if adapter and adapter != self.adapter_path:
            self.switch_model(model_id=self.model_id, adapter_path=adapter)
        return prompt_override

    def _project_schema(self, text: str, domain: str) -> str:
        """Apply deterministic describe.json schema projection for .inf patches and propose JSON."""
        try:
            grammar = importlib.import_module("grammar")
            if domain in ("patch", "inf") and hasattr(grammar, "canonicalize_inf_patch"):
                return str(grammar.canonicalize_inf_patch(text))
            if domain == "propose" and hasattr(grammar, "canonicalize_propose_calls"):
                return str(grammar.canonicalize_propose_calls(text))
        except Exception:
            pass
        return text

    def _try_gym_tune(
        self,
        code: str,
        domain: str,
        predicates: Optional[Any],
        want_render: bool,
        want_audio: bool,
        start_patch: Optional[str],
        bin_path: Optional[str],
    ) -> Optional[Tuple[str, Dict[str, Any]]]:
        """Run Loop 1 coordinate parameter search when code compiled but failed media oracle."""
        if domain == "propose":
            return None
        try:
            gym = importlib.import_module("gym")
            if not hasattr(gym, "tune_parameters"):
                return None
            dom_key = resolve_prompt_domain(domain)
            tuned = gym.tune_parameters(
                code,
                kind=domain,
                domain=dom_key,
                predicates=predicates,
                max_evals=6,
                bin_path=bin_path or get_oracle_bin(),
            )
            if tuned.get("improved") and tuned.get("best_code") and tuned["best_code"] != code:
                best_code = str(tuned["best_code"])
                t_ver = verify_artifact(
                    best_code,
                    domain=domain,
                    want_render=want_render,
                    want_audio=want_audio,
                    predicates=predicates,
                    start_patch=start_patch,
                    bin_path=bin_path,
                )
                if t_ver["ok"] or (t_ver["compiled"] and len(t_ver["errors"]) < 1):
                    return best_code, t_ver
        except Exception:
            pass
        return None

    def generate_verified(
        self,
        domain: str,
        user_prompt: str,
        context: Optional[Any] = None,
        max_tokens: int = 1024,
        temp: float = 0.0,
        top_p: float = 1.0,
        max_repairs: int = 2,
        verify: bool = True,
        want_render: bool = False,
        want_audio: bool = False,
        predicates: Optional[Any] = None,
        start_patch: Optional[str] = None,
        use_rag_docs: bool = False,
        prompt_domain_override: Optional[str] = None,
        bin_path: Optional[str] = None,
        best_of: int = 1,
        creative_plan: bool = False,
        telemetry_refine: bool = False,
        schema_project: bool = False,
        gym_tune: bool = False,
        budget_ms: Optional[float] = None,
        fast_check: bool = False,
        task_context: bool = True,
    ) -> GenerationResult:
        oracles = _load_oracles_mod()
        token = oracles.FAST_CHECK.set(True) if (fast_check and oracles is not None) else None
        try:
            return self._generate_verified(
                domain, user_prompt, context, max_tokens, temp, top_p, max_repairs, verify,
                want_render, want_audio, predicates, start_patch, use_rag_docs,
                prompt_domain_override, bin_path, best_of, creative_plan, telemetry_refine,
                schema_project, gym_tune, budget_ms, task_context,
            )
        finally:
            if token is not None:
                oracles.FAST_CHECK.reset(token)

    def _generate_verified(
        self,
        domain: str,
        user_prompt: str,
        context: Optional[Any] = None,
        max_tokens: int = 1024,
        temp: float = 0.0,
        top_p: float = 1.0,
        max_repairs: int = 2,
        verify: bool = True,
        want_render: bool = False,
        want_audio: bool = False,
        predicates: Optional[Any] = None,
        start_patch: Optional[str] = None,
        use_rag_docs: bool = False,
        prompt_domain_override: Optional[str] = None,
        bin_path: Optional[str] = None,
        best_of: int = 1,
        creative_plan: bool = False,
        telemetry_refine: bool = False,
        schema_project: bool = False,
        gym_tune: bool = False,
        budget_ms: Optional[float] = None,
        task_context: bool = True,
    ) -> GenerationResult:
        """Generate target code/patch/propose calls with optional schema projection, best-of-N, Gym Loop 1, and closed-loop repair."""
        t0 = time.perf_counter()
        budget_hit = False

        def over_budget() -> bool:
            # Executor policy: once the budget is spent, stop improving and hand back.
            nonlocal budget_hit
            if budget_ms is not None and (time.perf_counter() - t0) * 1000.0 >= budget_ms:
                budget_hit = True
            return budget_hit

        effective_prompt = user_prompt
        if creative_plan:
            effective_prompt = (
                f"{user_prompt}\n\n"
                "Decompose mathematically before writing code: satisfy exact Infinite syntax, "
                "all parameter bounds, spatial/frequency invariants, and non-trivial output energy."
            )
        effective_prompt_override = prompt_domain_override
        if (
            effective_prompt_override is None
            and self.adapter_path
            and "unified" in Path(self.adapter_path).name.lower()
            and domain not in ("fix", "iterate", "propose")
        ):
            effective_prompt_override = "unified"

        if task_context:
            # C4 (docs/plans/ai-engine): the node map for the types the ask names, the current patch's nodes and
            # one worked answer for the kind, as the C1 bench gives a hosted model.
            try:
                import context as _task_ctx

                more = _task_ctx.for_task(domain, user_prompt, start_patch)
            except Exception:
                more = ""
            if more:
                effective_prompt = f"{effective_prompt}\n\n{more}"

        messages = build_messages(
            domain,
            effective_prompt,
            context=context,
            use_rag_docs=use_rag_docs,
            prompt_domain_override=effective_prompt_override,
        )

        raw_out, metrics = self.generate_raw(
            messages, domain=domain, max_tokens=max_tokens, temp=temp, top_p=top_p
        )
        clean_out = sanitize_output(raw_out, domain=domain)
        if schema_project:
            clean_out = self._project_schema(clean_out, domain)

        ttft_ms = metrics["ttft_ms"]
        gen_ms = metrics["gen_ms"]
        verify_ms = 0.0
        tokens_out = metrics["tokens_out"]
        cached_tokens = metrics["cached_tokens"]
        prompt_tokens = metrics["prompt_tokens"]
        peak_mem = metrics["peak_memory_gb"]

        if not verify:
            return GenerationResult(
                ok=True,
                domain=domain,
                output=clean_out,
                raw_output=raw_out,
                compiled=True,
                oracle_ok=True,
                repairs=0,
                ttft_ms=ttft_ms,
                gen_ms=gen_ms,
                verify_ms=0.0,
                total_ms=(time.perf_counter() - t0) * 1000.0,
                prompt_tokens=prompt_tokens,
                cached_tokens=cached_tokens,
                tokens_out=tokens_out,
                peak_memory_gb=peak_mem,
                model=self.model_id,
                adapter=self.adapter_path,
            )

        repairs = 0
        v_t0 = time.perf_counter()
        ver = verify_artifact(
            clean_out,
            domain=domain,
            want_render=want_render,
            want_audio=want_audio,
            predicates=predicates,
            start_patch=start_patch,
            bin_path=bin_path,
        )
        verify_ms += (time.perf_counter() - v_t0) * 1000.0

        # Loop 1 fast coordinate parameter tuning when compiled but media oracle failed
        if gym_tune and ver["compiled"] and not ver["ok"] and not over_budget():
            gt_t0 = time.perf_counter()
            tuned_hit = self._try_gym_tune(
                clean_out, domain, predicates, want_render, want_audio, start_patch, bin_path
            )
            verify_ms += (time.perf_counter() - gt_t0) * 1000.0
            if tuned_hit is not None:
                clean_out, ver = tuned_hit

        # Optional test-time compute Best-of-N sampling before entering compiler repair loop
        if not ver["ok"] and best_of > 1 and not over_budget():
            best_cand = (len(ver["errors"]) + (0 if ver["compiled"] else 10), raw_out, clean_out, ver)
            for _ in range(best_of - 1):
                c_raw, c_met = self.generate_raw(
                    messages, domain=domain, max_tokens=max_tokens, temp=0.45, top_p=0.95
                )
                c_clean = sanitize_output(c_raw, domain=domain)
                if schema_project:
                    c_clean = self._project_schema(c_clean, domain)
                gen_ms += c_met["total_ms"]
                tokens_out += c_met["tokens_out"]
                peak_mem = max(peak_mem, c_met["peak_memory_gb"])

                cv_t0 = time.perf_counter()
                c_ver = verify_artifact(
                    c_clean,
                    domain=domain,
                    want_render=want_render,
                    want_audio=want_audio,
                    predicates=predicates,
                    start_patch=start_patch,
                    bin_path=bin_path,
                )
                verify_ms += (time.perf_counter() - cv_t0) * 1000.0
                if gym_tune and c_ver["compiled"] and not c_ver["ok"]:
                    gt_t0 = time.perf_counter()
                    tuned_hit = self._try_gym_tune(
                        c_clean, domain, predicates, want_render, want_audio, start_patch, bin_path
                    )
                    verify_ms += (time.perf_counter() - gt_t0) * 1000.0
                    if tuned_hit is not None:
                        c_clean, c_ver = tuned_hit
                if c_ver["ok"]:
                    raw_out, clean_out, ver = c_raw, c_clean, c_ver
                    break
                score = len(c_ver["errors"]) + (0 if c_ver["compiled"] else 10)
                if score < best_cand[0]:
                    best_cand = (score, c_raw, c_clean, c_ver)
            else:
                _, raw_out, clean_out, ver = best_cand

        health_warnings = _extract_health_warnings(ver)
        best_rank = (1 if ver["ok"] else 0, 1 if ver["compiled"] else 0, -len(health_warnings), -len(ver["errors"]))
        best_state = (raw_out, clean_out, ver)

        while (not ver["ok"] or health_warnings) and repairs < max_repairs and not over_budget():
            repairs += 1
            if ver["compiled"] and (not ver["oracle_ok"] or health_warnings) and (want_render or want_audio):
                repair_user = format_repair_prompt(domain, clean_out, ver["errors"], health_warnings=health_warnings)
                try:
                    oracles = _load_oracles_mod()
                    gym = importlib.import_module("gym")
                    if oracles and hasattr(oracles, "compute_perceptual_reward") and hasattr(gym, "format_telemetry_critique"):
                        dom_key = resolve_prompt_domain(domain)
                        rep_for_score = {"compiled": True, "oracle_ok": bool(ver["oracle_ok"]), **ver.get("render_stats", {})}
                        graded = oracles.compute_perceptual_reward(rep_for_score, domain=dom_key, code=clean_out)
                        repair_user = gym.format_telemetry_critique(domain, clean_out, rep_for_score, graded)
                        warn_block = _format_health_warnings_block(health_warnings)
                        if warn_block:
                            repair_user = f"{repair_user}\n\n{warn_block}"
                except Exception:
                    pass
            else:
                repair_user = format_repair_prompt(domain, clean_out, ver["errors"], health_warnings=health_warnings)
            messages = messages + [
                {"role": "assistant", "content": clean_out},
                {"role": "user", "content": repair_user},
            ]
            rep_temp = temp if repairs == 1 else max(temp, 0.25)
            raw_out, r_metrics = self.generate_raw(
                messages, domain=domain, max_tokens=max_tokens, temp=rep_temp, top_p=top_p
            )
            clean_out = sanitize_output(raw_out, domain=domain)
            if schema_project:
                clean_out = self._project_schema(clean_out, domain)
            gen_ms += r_metrics["total_ms"]
            tokens_out += r_metrics["tokens_out"]
            peak_mem = max(peak_mem, r_metrics["peak_memory_gb"])

            v_t0 = time.perf_counter()
            ver = verify_artifact(
                clean_out,
                domain=domain,
                want_render=want_render,
                want_audio=want_audio,
                predicates=predicates,
                start_patch=start_patch,
                bin_path=bin_path,
            )
            verify_ms += (time.perf_counter() - v_t0) * 1000.0
            if gym_tune and ver["compiled"] and not ver["ok"]:
                gt_t0 = time.perf_counter()
                tuned_hit = self._try_gym_tune(
                    clean_out, domain, predicates, want_render, want_audio, start_patch, bin_path
                )
                verify_ms += (time.perf_counter() - gt_t0) * 1000.0
                if tuned_hit is not None:
                    clean_out, ver = tuned_hit
            health_warnings = _extract_health_warnings(ver)
            cand_rank = (1 if ver["ok"] else 0, 1 if ver["compiled"] else 0, -len(health_warnings), -len(ver["errors"]))
            if cand_rank > best_rank:
                best_rank = cand_rank
                best_state = (raw_out, clean_out, ver)

        raw_out, clean_out, ver = best_state

        # Optional Loop 2 perceptual telemetry self-critique when compiled code has low craft score
        if telemetry_refine and ver["compiled"] and not over_budget():
            try:
                oracles = _load_oracles_mod()
                gym = importlib.import_module("gym")
                if oracles and hasattr(oracles, "compute_perceptual_reward") and hasattr(gym, "format_telemetry_critique"):
                    dom_key = resolve_prompt_domain(domain)
                    rep_for_score = {"compiled": ver["compiled"], "oracle_ok": ver["oracle_ok"], **ver.get("render_stats", {})}
                    graded = oracles.compute_perceptual_reward(rep_for_score, domain=dom_key, code=clean_out)
                    if graded["reward"] < 0.70:
                        critique_msg = gym.format_telemetry_critique(domain, clean_out, rep_for_score, graded)
                        crit_msgs = messages + [
                            {"role": "assistant", "content": clean_out},
                            {"role": "user", "content": critique_msg},
                        ]
                        c_raw, c_met = self.generate_raw(
                            crit_msgs, domain=domain, max_tokens=max_tokens, temp=temp, top_p=top_p
                        )
                        c_clean = sanitize_output(c_raw, domain=domain)
                        gen_ms += c_met["total_ms"]
                        tokens_out += c_met["tokens_out"]
                        peak_mem = max(peak_mem, c_met["peak_memory_gb"])
                        cv_t0 = time.perf_counter()
                        c_ver = verify_artifact(
                            c_clean,
                            domain=domain,
                            want_render=want_render,
                            want_audio=want_audio,
                            predicates=predicates,
                            start_patch=start_patch,
                            bin_path=bin_path,
                        )
                        verify_ms += (time.perf_counter() - cv_t0) * 1000.0
                        if c_ver["compiled"]:
                            c_rep = {"compiled": c_ver["compiled"], "oracle_ok": c_ver["oracle_ok"], **c_ver.get("render_stats", {})}
                            c_graded = oracles.compute_perceptual_reward(c_rep, domain=dom_key, code=c_clean)
                            if c_graded["reward"] > graded["reward"]:
                                raw_out, clean_out, ver = c_raw, c_clean, c_ver
                                repairs += 1
            except Exception:
                pass

        return GenerationResult(
            ok=ver["ok"],
            domain=domain,
            output=clean_out,
            raw_output=raw_out,
            compiled=ver["compiled"],
            oracle_ok=ver["oracle_ok"],
            errors=ver["errors"],
            render_stats=ver.get("render_stats", {}),
            repairs=repairs,
            ttft_ms=ttft_ms,
            gen_ms=gen_ms,
            verify_ms=verify_ms,
            total_ms=(time.perf_counter() - t0) * 1000.0,
            budget_hit=budget_hit,
            prompt_tokens=prompt_tokens,
            cached_tokens=cached_tokens,
            tokens_out=tokens_out,
            peak_memory_gb=peak_mem,
            model=self.model_id,
            adapter=self.adapter_path,
        )


def find_knowledge_db() -> Optional[Path]:
    """Locate bundled `infinite_knowledge.sqlite` (extension pack or local build/)."""
    cands = []
    home = os.environ.get("FIELD_CODER_HOME")
    if home:
        cands.append(Path(home) / "fc" / "infinite_knowledge.sqlite")
        cands.append(Path(home) / "infinite_knowledge.sqlite")
    cands.append(Path(__file__).resolve().parent / "infinite_knowledge.sqlite")
    cands.append(Path(__file__).resolve().parents[2] / "build" / "field-coder" / "infinite_knowledge.sqlite")
    for p in cands:
        if p.is_file():
            return p
    return None


def retrieve_knowledge_context(query: str, k: int = 4) -> str:
    """Offline BM25 retrieval over manuals, ai-skills, headless CLI, and node cards (<5 ms)."""
    db = find_knowledge_db()
    if db is None:
        return ""
    try:
        import build_knowledge_index as bki  # type: ignore
        hits = bki.query_index(db, query, k=k)
    except Exception:
        return ""
    if not hits:
        return ""
    blocks = []
    for h in hits:
        blocks.append(f"[{h['source_type']}] {h['path']} — {h['heading']}\n{h['body'][:650]}")
    return "\n\n".join(blocks)

