#!/usr/bin/env python3
"""Build the Field Coder extension packs (plan docs/plans/field-coder Block 5).

Two packs, because the base model plus the LoRAs pass GitHub's 2 GiB per-file limit:
  field-coder-model  the GGUF base model, one zip for every platform   (field-coder-model-any.zip)
  field-coder        Python, llama.cpp's llama-server, Field Coder's code, one GGUF LoRA per route, runtime.json
                     (field-coder-<platform>.zip, platform = macos | windows-x64 | windows-arm64 | linux-x64)
Infinite installs field-coder-model with field-coder (catalog "requires").

Everything third-party is pinned and fetched from its own release: llama.cpp (MIT) and python-build-standalone
(PSF/MIT). CI only; nothing here runs on the owner's Mac.

Usage:
    python3 build_pack.py runtime --platform linux-x64 --loras LORA_DIR --version 1.0.0 --out OUT
    python3 build_pack.py model --gguf base.gguf --version 1.0.0 --out OUT

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
import zipfile
from pathlib import Path
from typing import Dict

TOOL_DIR = Path(__file__).resolve().parent
LLAMA_TAG = "b12774"                     # llama.cpp v1.1.0
PY_RELEASE, PY_VERSION = "20261201", "3.12.16"
MODEL_FILE = "field-coder-v7-dpo-q4_k_m.gguf"
MODEL_PACK = "field-coder-model"
GH_LIMIT = 2 * 1024 ** 3                 # GitHub release asset limit (host >2 GiB GGUF on Hugging Face)

PLATFORMS: Dict[str, Dict[str, str]] = {
    "macos":         {"llama": "macos-arm64.tar.gz",       "py": "aarch64-apple-darwin",     "exe": "",
                      "wheel": "macosx_11_0_arm64",        "gpu": "99", "budget": "4000"},
    "macos-x64":     {"llama": "macos-x64.tar.gz",         "py": "x86_64-apple-darwin",      "exe": "",
                      "wheel": "macosx_11_0_x86_64",       "gpu": "0",  "budget": "30000"},
    # Vulkan builds (~27-39 MB, no 400 MB CUDA toolkit) accelerate NVIDIA/AMD/Intel/Adreno GPUs
    # and llama_backend.py automatically falls back to CPU (-ngl 0) if a Vulkan driver fails.
    "windows-x64":   {"llama": "win-vulkan-x64.zip",       "py": "x86_64-pc-windows-msvc",   "exe": ".exe",
                      "wheel": "win_amd64",                "gpu": "99", "budget": "4000"},
    "windows-arm64": {"llama": "win-vulkan-arm64.zip",     "py": "aarch64-pc-windows-msvc",  "exe": ".exe",
                      "wheel": "win_arm64",                "gpu": "99", "budget": "4000"},
    "linux-x64":     {"llama": "ubuntu-vulkan-x64.tar.gz", "py": "x86_64-unknown-linux-gnu", "exe": "",
                      "wheel": "manylinux_2_28_x86_64",    "gpu": "99", "budget": "4000"},
}
# The checks that measure a rendered picture (oracles.image_attrs, verify_patch) need these; without them every
# visual and 3D check sees "no picture to measure". Binary wheels for the pack's own platform and Python.
WHEELS = ["numpy>=2.1,<3", "pillow>=11,<14"]

# The card path and what it imports lazily. Training, notebooks and the bench stay in the repo.
CODE = ["fc.py", "card.py", "engine.py", "llama_backend.py", "oracles.py", "context.py", "prompts.py",
        "grammar.py", "gym.py", "continual.py", "wsp.py", "server.py", "pack_smoke.py",
        "build_knowledge_index.py", "__init__.py"]
SHARED_LIB = (".dll", ".dylib", ".so")


def fetch(url: str, cache: Path) -> Path:
    cache.mkdir(parents=True, exist_ok=True)
    dst = cache / url.rsplit("/", 1)[-1]
    if not dst.is_file():
        print("fetch", url, flush=True)
        tmp = dst.with_suffix(dst.suffix + ".part")
        with urllib.request.urlopen(url, timeout=600) as r, open(tmp, "wb") as f:
            shutil.copyfileobj(r, f, 1 << 20)
        tmp.rename(dst)
    return dst


def unpack(archive: Path, into: Path) -> None:
    into.mkdir(parents=True, exist_ok=True)
    if archive.name.endswith(".zip"):
        with zipfile.ZipFile(archive) as z:
            for info in z.infolist():
                z.extract(info, into)
                mode = info.external_attr >> 16
                if mode:
                    os.chmod(into / info.filename, mode)
    else:
        with tarfile.open(archive) as t:
            try:
                t.extractall(into, filter="tar")
            except TypeError:  # Python before 3.12
                t.extractall(into)


def zip_dir(src: Path, out: Path, store: bool = False) -> None:
    """Zip with unix modes kept (Infinite restores the exec bit on macOS and Linux)."""
    comp = zipfile.ZIP_STORED if store else zipfile.ZIP_DEFLATED
    with zipfile.ZipFile(out, "w", comp, allowZip64=True) as z:
        for p in sorted(src.rglob("*")):
            rel = p.relative_to(src).as_posix()
            if p.is_dir():
                if p.is_symlink():
                    raise SystemExit(f"{p}: a folder symlink cannot go in a pack")
                continue
            # Infinite unpacks plain files only, so a file symlink (python3 -> python3.12) becomes a copy.
            info = zipfile.ZipInfo.from_file(p.resolve(), rel)
            p = p.resolve()
            info.compress_type = zipfile.ZIP_STORED if (store or p.suffix == ".gguf") else comp
            with open(p, "rb") as f, z.open(info, "w", force_zip64=p.stat().st_size > (1 << 31)) as w:
                shutil.copyfileobj(f, w, 1 << 20)
    size = out.stat().st_size
    print(f"{out.name}: {size / 1e6:.1f} MB", flush=True)
    if size >= GH_LIMIT:
        raise SystemExit(f"{out.name} is {size} bytes, over GitHub's 2 GiB asset limit")


def build_runtime(a: argparse.Namespace) -> int:
    plat = PLATFORMS[a.platform]
    cache, out = Path(a.cache), Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    loras: Dict[str, str] = {}
    if a.loras:
        loras = json.loads((Path(a.loras) / "loras.json").read_text())
    with tempfile.TemporaryDirectory() as td:
        root = Path(td) / "pack"
        root.mkdir()
        # Python
        py = fetch(f"https://github.com/astral-sh/python-build-standalone/releases/download/{PY_RELEASE}/"
                   f"cpython-{PY_VERSION}+{PY_RELEASE}-{plat['py']}-install_only_stripped.tar.gz", cache)
        unpack(py, root)
        if not (root / "python").is_dir():
            raise SystemExit("python-build-standalone layout changed: no python/ folder")
        for junk in ("lib/python3.12/test", "Lib/test", "lib/python3.12/idlelib", "Lib/idlelib",
                     "lib/python3.12/tkinter", "Lib/tkinter", "lib/python3.12/ensurepip", "Lib/ensurepip"):
            shutil.rmtree(root / "python" / junk, ignore_errors=True)
        python = "python/python.exe" if plat["exe"] else "python/bin/python3"
        site = root / "python" / ("Lib/site-packages" if plat["exe"] else "lib/python3.12/site-packages")
        cmd = [sys.executable, "-m", "pip", "install", "--quiet", "--no-deps", "--only-binary=:all:",
               "--python-version", "3.12", "--implementation", "cp", "--platform", plat["wheel"], "--target", str(site)]
        subprocess.run(cmd + WHEELS, check=True)
        # llama.cpp: llama-server and the shared libraries next to it
        ll = fetch(f"https://github.com/ggml-org/llama.cpp/releases/download/{LLAMA_TAG}/"
                   f"llama-{LLAMA_TAG}-bin-{plat['llama']}", cache)
        raw = Path(td) / "llama"
        unpack(ll, raw)
        server = next(raw.rglob("llama-server" + plat["exe"]), None)
        if server is None:
            raise SystemExit(f"{ll.name} has no llama-server")
        (root / "llama").mkdir()
        for f in server.parent.iterdir():
            if f == server or (f.is_file() and any(s in f.name for s in SHARED_LIB)):
                shutil.copy2(f, root / "llama" / f.name, follow_symlinks=True)
        lic = next(raw.rglob("LICENSE*"), None)
        if lic:
            shutil.copy2(lic, root / "llama" / "LICENSE-llama.cpp")
        # Field Coder
        (root / "fc").mkdir()
        for name in CODE:
            shutil.copy2(TOOL_DIR / name, root / "fc" / name)
        # Offline SQLite FTS5 knowledge index (manuals, ai-skills, headless CLI, node cards) for zero-hallucination Q&A.
        kb_src = TOOL_DIR.parents[1] / "build" / "field-coder" / "infinite_knowledge.sqlite"
        if kb_src.is_file():
            shutil.copy2(kb_src, root / "fc" / "infinite_knowledge.sqlite")
        if loras:
            (root / "loras").mkdir()
            for route, name in loras.items():
                shutil.copy2(Path(a.loras) / name, root / "loras" / name)
                # resolve_best_adapter routes by folder; each route's folder marks that its LoRA is installed.
                d = root / "adapters" / route
                d.mkdir(parents=True)
                (d / "README.txt").write_text(f"Field Coder route {route}: weights in loras/{name}\n")
        runtime = {
            "backend": "llama", "model_id": "field-coder-v7",
            "python": python, "entry": "fc/fc.py",
            "server": f"llama/llama-server{plat['exe']}",
            "model_pack": MODEL_PACK, "model": a.model_file or MODEL_FILE,
            "ctx": 4096, "gpu_layers": int(plat["gpu"]),
            # Metal/Vulkan match ~4 s budget; Intel macOS CPU (and auto-fallback CPU) gets longer.
            "budget_ms": int(plat["budget"]),
            "loras": {route: f"loras/{name}" for route, name in loras.items()},
            "llama_cpp": LLAMA_TAG, "python_build": f"{PY_VERSION}+{PY_RELEASE}",
        }
        (root / "runtime.json").write_text(json.dumps(runtime, indent=1), encoding="utf-8")
        (root / "pack.json").write_text(json.dumps({"id": "field-coder", "version": a.version,
                                                    "requires": [MODEL_PACK]}, indent=1), encoding="utf-8")
        (root / "NOTICE.txt").write_text(
            "Field Coder, by Naman Soni (n1m21n), https://infinitedevices.org\n"
            f"llama.cpp {LLAMA_TAG} (MIT), https://github.com/ggml-org/llama.cpp\n"
            f"CPython {PY_VERSION} (PSF), python-build-standalone {PY_RELEASE} (MIT/BSD)\n"
            "Model built on Qwen/Qwen3-4B (Apache License 2.0, Copyright Alibaba Cloud).\n"
            + APACHE_NOTICE, encoding="utf-8")
        zip_dir(root, out / f"field-coder-{a.platform}.zip")
    return 0


APACHE_NOTICE = (
    "Licensed under the Apache License, Version 2.0.\n"
    "https://www.apache.org/licenses/LICENSE-2.0\n"
)


def build_model(a: argparse.Namespace) -> int:
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    name = a.model_file or Path(a.gguf).name or MODEL_FILE
    with tempfile.TemporaryDirectory() as td:
        root = Path(td) / "pack"
        root.mkdir()
        try:
            os.link(a.gguf, root / name)  # no 2.5 GB copy when on the same disk
        except OSError:
            shutil.copy2(a.gguf, root / name)
        (root / "pack.json").write_text(json.dumps({"id": MODEL_PACK, "version": a.version, "file": name}, indent=1), encoding="utf-8")
        (root / "NOTICE.txt").write_text(
            "Field Coder v7 (Qwen/Qwen3-4B fine-tune), Q4_K_M GGUF.\n"
            "Base model: Qwen/Qwen3-4B (Apache License 2.0, Alibaba Cloud).\n"
            + APACHE_NOTICE, encoding="utf-8")
        zip_path = out / f"{MODEL_PACK}-any.zip"
        try:
            zip_dir(root, zip_path, store=True)
        except SystemExit:
            print(f"NOTE: {zip_path.name} exceeds GitHub's 2 GiB cap — host the GGUF directly on Hugging Face.", flush=True)
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("runtime")
    r.add_argument("--platform", required=True, choices=list(PLATFORMS))
    r.add_argument("--loras", default="", help="Optional convert_gguf.py output (loras.json + *.gguf); omit for merged GGUF")
    r.add_argument("--model-file", default=MODEL_FILE, help="GGUF filename expected inside field-coder-model")
    r.add_argument("--version", required=True)
    r.add_argument("--out", required=True)
    r.add_argument("--cache", default=str(Path(tempfile.gettempdir()) / "fc-pack-cache"))
    m = sub.add_parser("model")
    m.add_argument("--gguf", required=True)
    m.add_argument("--model-file", default="", help="Override GGUF filename in pack")
    m.add_argument("--version", required=True)
    m.add_argument("--out", required=True)
    a = ap.parse_args()
    return build_runtime(a) if a.cmd == "runtime" else build_model(a)


if __name__ == "__main__":
    sys.exit(main())
