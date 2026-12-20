#!/usr/bin/env python3
"""Smoke-test an unpacked Field Coder pack on this OS: the bundled Python starts llama-server through the keeper,
one routed completion comes back, the server stops. Run with the pack's own Python:

    <ext>/field-coder/python/bin/python3 -I <ext>/field-coder/fc/pack_smoke.py      (python\\python.exe on Windows)

<ext> also holds field-coder-model/. Exit 0 on success. CI (.github/workflows/field-coder-pack.yml) runs it on
macOS, Windows x64, Windows ARM64 and Linux.
"""
from __future__ import annotations

import json
import os
import signal
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
HOME = HERE.parent
os.environ["FIELD_CODER_HOME"] = str(HOME)
os.environ.setdefault("FIELD_CODER_STATE", str(HOME / ".smoke-state"))
sys.path.insert(0, str(HERE))

import llama_backend as lb  # noqa: E402


def main() -> int:
    try:
        import numpy  # noqa: F401  the picture checks (oracles.image_attrs) need both
        from PIL import Image  # noqa: F401
    except Exception as e:  # noqa: BLE001
        print(f"FAIL picture checks cannot load: {e}")
        return 1
    m = lb.runtime_manifest(HOME)
    if m is None:
        print("FAIL no runtime.json")
        return 1
    eng = lb.LlamaEngine(HOME, m)
    loras = m.get("loras") or {}
    if loras:
        route = sorted(loras)[0]
        eng.switch_model(adapter_path=str(HOME / "adapters" / route))
    else:
        route = "merged"
        eng.switch_model(adapter_path=None)
    t0 = time.time()
    text, t = eng.generate_raw([{"role": "system", "content": "You write Infinite Field code."},
                                {"role": "user", "content": "A sine oscillator at 220 Hz. Code only."}],
                               max_tokens=48)
    print(f"route {route}: {t['tokens_out']} tokens in {time.time() - t0:.1f} s (incl. server start)")
    print(text[:300])
    ok = bool(text.strip()) and t["tokens_out"] > 0
    # Stop the keeper (and with it llama-server) so the runner can clean up.
    try:
        sj = json.loads((lb._state_dir(HOME) / "server.json").read_text())
        for pid in (sj.get("keeper"), sj.get("pid")):
            if pid:
                try:
                    os.kill(int(pid), signal.SIGTERM)
                except OSError:
                    pass
    except (OSError, ValueError):
        pass
    print("PASS pack smoke" if ok else "FAIL pack smoke: empty completion")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
