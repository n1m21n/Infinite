#!/usr/bin/env python3
"""Field Coder on llama.cpp: the backend the installed extension pack uses on macOS, Windows and Linux.

Plan docs/plans/field-coder Block 5. The pack (tools/field-coder/build_pack.py) holds a GGUF base model, one GGUF
LoRA per trained route, llama.cpp's `llama-server` and this code. `runtime.json` at the pack root says where each
piece is. A resident llama-server loads the base and every LoRA once (scale 0); each request turns on only its
route's LoRA, so routing costs nothing. The server is started on first use by a small keeper process that stops it
after IDLE_SECONDS without a request, so no model stays in memory once the chat is done with it.

Standard library only: the pack's Python has nothing else installed.

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Any, Callable, Dict, List, Optional, Tuple

IDLE_SECONDS = 600
START_TIMEOUT_S = 180.0


def runtime_manifest(home: Path) -> Optional[Dict[str, Any]]:
    """The pack's runtime.json, or None when `home` is not an installed llama pack."""
    p = home / "runtime.json"
    if not p.is_file():
        return None
    try:
        m = json.loads(p.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    return m if isinstance(m, dict) and m.get("backend") == "llama" else None


def qwen_prompt(messages: List[Dict[str, str]]) -> str:
    """Qwen2.5 / Qwen3 ChatML, the template the adapters were trained with."""
    out = []
    for m in messages:
        out.append(f"<|im_start|>{m.get('role', 'user')}\n{m.get('content', '')}<|im_end|>\n")
    out.append("<|im_start|>assistant\n")
    return "".join(out)


# ---- the resident server and its keeper ---------------------------------------------------------

def _state_dir(home: Path) -> Path:
    """Writable per-user state (the pack folder may be read-only)."""
    base = os.environ.get("FIELD_CODER_STATE")
    if base:
        d = Path(base)
    elif sys.platform == "win32":
        d = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "Infinite" / "field-coder"
    elif sys.platform == "darwin":
        d = Path.home() / "Library" / "Caches" / "Infinite" / "field-coder"
    else:
        d = Path(os.environ.get("XDG_CACHE_HOME", str(Path.home() / ".cache"))) / "infinite" / "field-coder"
    d.mkdir(parents=True, exist_ok=True)
    return d


def _free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def _get(url: str, timeout: float = 2.0) -> Optional[Any]:
    try:
        with urllib.request.urlopen(url, timeout=timeout) as r:
            return json.loads(r.read().decode("utf-8") or "null")
    except (urllib.error.URLError, OSError, ValueError):
        return None


def _healthy(port: int) -> bool:
    h = _get(f"http://127.0.0.1:{port}/health")
    return isinstance(h, dict) and h.get("status") == "ok"


def model_file(home: Path, manifest: Dict[str, Any]) -> Path:
    """The base GGUF. It ships in its own pack (manifest "model_pack", a sibling folder) because base + LoRAs
    together pass GitHub's 2 GiB per-file limit; FIELD_CODER_MODEL_FILE overrides for tests and dev."""
    if os.environ.get("FIELD_CODER_MODEL_FILE"):
        return Path(os.environ["FIELD_CODER_MODEL_FILE"])
    if manifest.get("model_pack"):
        return home.parent / str(manifest["model_pack"]) / str(manifest["model"])
    return home / str(manifest["model"])


def server_command(home: Path, manifest: Dict[str, Any], port: int, *, force_cpu: bool = False) -> List[str]:
    """llama-server with the base model and every route's LoRA, all off until a request turns one on."""
    exe = str(home / manifest["server"])
    cmd = [exe, "-m", str(model_file(home, manifest)), "--host", "127.0.0.1", "--port", str(port),
           "-c", str(int(manifest.get("ctx", 4096))), "--no-webui"]
    threads = manifest.get("threads")
    if threads:
        cmd += ["-t", str(int(threads))]
    gpu = "0" if force_cpu else os.environ.get("FIELD_CODER_GPU_LAYERS", manifest.get("gpu_layers"))  # 0 = CPU only
    if gpu is not None and str(gpu) != "":
        cmd += ["-ngl", str(int(gpu))]
    loras = sorted(manifest.get("loras", {}).items())
    if loras:
        cmd += ["--lora-init-without-apply"]
        for _route, rel in loras:
            cmd += ["--lora", str(home / rel)]
    return cmd


def keeper_main(home: Path) -> int:
    """Run llama-server and stop it once the last request is IDLE_SECONDS old (`fc.py keeper`).

    If a GPU/Vulkan build fails quickly during startup (e.g., old/missing driver on Windows/Linux),
    automatically fall back once to CPU (`-ngl 0`).
    """
    manifest = runtime_manifest(home)
    if manifest is None:
        print("field-coder keeper: no llama runtime.json in " + str(home), file=sys.stderr)
        return 2
    state = _state_dir(home)
    port = _free_port()
    log = open(state / "llama-server.log", "ab")
    kw: Dict[str, Any] = {"stdout": log, "stderr": log, "stdin": subprocess.DEVNULL}
    if sys.platform == "win32":
        kw["creationflags"] = 0x08000000  # CREATE_NO_WINDOW
    want_gpu = str(os.environ.get("FIELD_CODER_GPU_LAYERS", manifest.get("gpu_layers", 0))) not in ("", "0")
    t_start = time.time()
    proc = subprocess.Popen(server_command(home, manifest, port), **kw)
    fell_back_cpu = False
    (state / "server.json").write_text(json.dumps({"port": port, "pid": proc.pid, "keeper": os.getpid()}), encoding="utf-8")
    touch(home)
    try:
        while True:
            rc = proc.poll()
            if rc is not None:
                # Auto-fallback GPU/Vulkan -> CPU once if driver fails during early startup.
                if want_gpu and not fell_back_cpu and (time.time() - t_start) < 25.0:
                    fell_back_cpu = True
                    log.write(f"\n[field-coder keeper] GPU launch exited ({rc}) early; retrying on CPU (-ngl 0)\n".encode("utf-8"))
                    log.flush()
                    port = _free_port()
                    proc = subprocess.Popen(server_command(home, manifest, port, force_cpu=True), **kw)
                    (state / "server.json").write_text(
                        json.dumps({"port": port, "pid": proc.pid, "keeper": os.getpid(), "cpu_fallback": True}),
                        encoding="utf-8",
                    )
                    touch(home)
                    continue
                break
            time.sleep(5.0)
            try:
                idle = time.time() - (state / "last_used").stat().st_mtime
            except OSError:
                idle = IDLE_SECONDS + 1
            if idle > IDLE_SECONDS:
                break
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
        try:
            (state / "server.json").unlink()
        except OSError:
            pass
    return 0


def touch(home: Path) -> None:
    p = _state_dir(home) / "last_used"
    p.write_text(str(time.time()))


def _start_keeper(home: Path) -> None:
    fc = Path(__file__).resolve().parent / "fc.py"
    kw: Dict[str, Any] = {"stdin": subprocess.DEVNULL, "stdout": subprocess.DEVNULL, "stderr": subprocess.DEVNULL,
                          "env": dict(os.environ, FIELD_CODER_HOME=str(home))}
    if sys.platform == "win32":
        kw["creationflags"] = 0x00000008 | 0x00000200 | 0x08000000  # DETACHED, NEW_PROCESS_GROUP, NO_WINDOW
    else:
        kw["start_new_session"] = True
    subprocess.Popen([sys.executable, str(fc), "keeper"], **kw)


def ensure_server(home: Path, timeout_s: float = START_TIMEOUT_S) -> int:
    """The port of a healthy resident server, starting one when none answers."""
    manifest = runtime_manifest(home) or {}
    if manifest and not model_file(home, manifest).is_file():
        raise RuntimeError(f"the {manifest.get('model_pack', 'Field Coder model')} extension is not installed")
    state = _state_dir(home)
    sj = state / "server.json"

    def current() -> Optional[int]:
        try:
            port = int(json.loads(sj.read_text())["port"])
        except (OSError, ValueError, KeyError, TypeError):
            return None
        return port if _healthy(port) else None

    port = current()
    if port:
        touch(home)
        return port
    lock = state / "start.lock"
    started = False
    try:
        fd = os.open(str(lock), os.O_CREAT | os.O_EXCL | os.O_WRONLY)
        os.close(fd)
        started = True
        try:
            sj.unlink()
        except OSError:
            pass
        _start_keeper(home)
    except FileExistsError:
        if time.time() - lock.stat().st_mtime > timeout_s:  # a start that died
            lock.unlink()
            return ensure_server(home, timeout_s)
    try:
        t0 = time.time()
        while time.time() - t0 < timeout_s:
            port = current()
            if port:
                touch(home)
                return port
            time.sleep(0.5)
    finally:
        if started:
            try:
                lock.unlink()
            except OSError:
                pass
    tail = ""
    try:
        tail = (state / "llama-server.log").read_text(errors="replace")[-600:]
    except OSError:
        pass
    raise RuntimeError("llama-server did not start" + (": " + tail.strip() if tail else ""))


# ---- the engine ---------------------------------------------------------------------------------

class LlamaEngine:
    """FieldCoderEngine's interface (generate_raw, switch_model, route_for_task, generate_verified) on llama.cpp."""

    def __init__(self, home: Path, manifest: Dict[str, Any]) -> None:
        from engine import FieldCoderEngine  # noqa: PLC0415  (engine imports this module lazily)

        self._base = FieldCoderEngine
        self.home = home
        self.manifest = manifest
        self.model_id = str(manifest.get("model_id", "field-coder-3B"))
        self.adapter_path: Optional[str] = None
        self.mock = False
        self.default_budget_ms = float(manifest.get("budget_ms", 4000))
        self._port: Optional[int] = None
        self._lock = threading.Lock()
        # route dir (as resolve_best_adapter returns it) -> LoRA index in the server's --lora order
        self._lora_ids: Dict[str, int] = {}
        for i, (route, _rel) in enumerate(sorted(manifest.get("loras", {}).items())):
            self._lora_ids[str((home / "adapters" / route).resolve())] = i

    # FieldCoderEngine's verified loop calls these through the class, with this object as self.
    def __getattr__(self, name: str) -> Any:
        attr = getattr(self._base, name)
        if callable(attr):
            return attr.__get__(self, type(self))
        return attr

    def ensure_ready(self) -> None:
        if self._port is None or not _healthy(self._port):
            self._port = ensure_server(self.home)

    _ensure_mlx = ensure_ready

    def switch_model(self, model_id: Optional[str] = None, adapter_path: Optional[str] = None) -> None:
        self.adapter_path = adapter_path

    def warm_prefix(self, domain: str, use_rag_docs: bool = False) -> int:
        return 0

    def _lora_body(self) -> List[Dict[str, Any]]:
        on = self._lora_ids.get(str(Path(self.adapter_path).resolve())) if self.adapter_path else None
        return [{"id": i, "scale": 1.0 if i == on else 0.0} for i in sorted(self._lora_ids.values())]

    def generate_raw(
        self,
        messages: List[Dict[str, str]],
        domain: Optional[str] = None,
        max_tokens: int = 1024,
        temp: float = 0.0,
        top_p: float = 1.0,
        stream_cb: Optional[Callable[[str], None]] = None,
    ) -> Tuple[str, Dict[str, Any]]:
        t0 = time.perf_counter()
        with self._lock:
            self.ensure_ready()
            body: Dict[str, Any] = {
                "prompt": qwen_prompt(messages),
                "n_predict": int(max_tokens),
                "temperature": float(temp),
                "top_p": float(top_p),
                "stop": ["<|im_end|>", "<|endoftext|>"],
                "cache_prompt": True,
            }
            if self._lora_ids:
                body["lora"] = self._lora_body()
            if temp > 0.0 or len(messages) > 2:  # the MLX path's mild anti-loop penalty on repair/sampled passes
                body.update({"repeat_penalty": 1.06, "repeat_last_n": 32})
            req = urllib.request.Request(f"http://127.0.0.1:{self._port}/completion",
                                         data=json.dumps(body).encode("utf-8"),
                                         headers={"Content-Type": "application/json"})
            with urllib.request.urlopen(req, timeout=300) as r:
                res = json.loads(r.read().decode("utf-8"))
            touch(self.home)
        text = str(res.get("content", ""))
        if stream_cb:
            stream_cb(text)
        timings = res.get("timings") or {}
        total_ms = (time.perf_counter() - t0) * 1000.0
        ttft = float(timings.get("prompt_ms", total_ms))
        return text, {
            "ttft_ms": ttft,
            "gen_ms": float(timings.get("predicted_ms", max(0.0, total_ms - ttft))),
            "total_ms": total_ms,
            "prompt_tokens": int(res.get("tokens_evaluated", 0)),
            "cached_tokens": int(res.get("tokens_cached", 0)),
            "tokens_out": int(res.get("tokens_predicted", 0)),
            "peak_memory_gb": 0.0,
        }
