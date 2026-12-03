"""llama.cpp backend tests (plan Block 5). No model and no llama-server: a fake HTTP server stands in for it.

Run: python3 tools/field-coder/test_llama_backend.py
"""
from __future__ import annotations

import json
import os
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import llama_backend as lb  # noqa: E402

SEEN = []


class Fake(BaseHTTPRequestHandler):
    def log_message(self, *a):  # quiet
        pass

    def do_GET(self):
        self._send({"status": "ok"})

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        SEEN.append(body)
        self._send({"content": "out = sin(t)", "tokens_predicted": 4, "tokens_evaluated": 20,
                    "timings": {"prompt_ms": 5.0, "predicted_ms": 7.0}})

    def _send(self, obj):
        b = json.dumps(obj).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)


def make_home(d: Path) -> dict:
    m = {"backend": "llama", "server": "bin/llama-server", "model": "model/base.gguf", "model_id": "field-coder-3B",
         "loras": {"sound/sound_v2": "loras/sound.gguf", "3d/3d_v2": "loras/3d.gguf"}}
    (d / "runtime.json").write_text(json.dumps(m))
    for route in m["loras"]:
        (d / "adapters" / route).mkdir(parents=True)
    return m


def main() -> int:
    fails = []

    def check(name, ok):
        print(("ok    " if ok else "FAIL  ") + name)
        if not ok:
            fails.append(name)

    with tempfile.TemporaryDirectory() as td:
        home = Path(td)
        os.environ["FIELD_CODER_STATE"] = str(home / "state")
        check("no runtime.json -> not a pack", lb.runtime_manifest(home) is None)
        m = make_home(home)
        check("runtime.json read", lb.runtime_manifest(home) == m)

        cmd = lb.server_command(home, m, 4321)
        check("server loads loras off", "--lora-init-without-apply" in cmd and cmd.count("--lora") == 2)
        check("lora order is sorted routes", cmd[cmd.index("--lora") + 1].endswith("3d.gguf"))
        check("chatml prompt", lb.qwen_prompt([{"role": "user", "content": "hi"}])
              == "<|im_start|>user\nhi<|im_end|>\n<|im_start|>assistant\n")

        srv = HTTPServer(("127.0.0.1", 0), Fake)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        eng = lb.LlamaEngine(home, m)
        eng._port = srv.server_address[1]
        eng.switch_model(adapter_path=str(home / "adapters" / "sound" / "sound_v2"))
        text, t = eng.generate_raw([{"role": "system", "content": "s"}, {"role": "user", "content": "u"}], max_tokens=9)
        check("completion text", text == "out = sin(t)")
        check("timings mapped", t["tokens_out"] == 4 and t["ttft_ms"] == 5.0)
        body = SEEN[-1]
        check("only the routed lora is on", body["lora"] == [{"id": 0, "scale": 0.0}, {"id": 1, "scale": 1.0}])
        check("n_predict and stops", body["n_predict"] == 9 and "<|im_end|>" in body["stop"])
        check("greedy first pass has no penalty", "repeat_penalty" not in body)
        eng.switch_model(adapter_path=None)
        eng.generate_raw([{"role": "user", "content": "u"}])
        check("no adapter -> all loras off", all(x["scale"] == 0.0 for x in SEEN[-1]["lora"]))
        check("default budget 4000 without budget_ms", eng.default_budget_ms == 4000.0)
        check("FieldCoderEngine methods delegate", callable(eng.route_for_task) and callable(eng.generate_verified))
        srv.shutdown()

        os.environ["FIELD_CODER_HOME"] = str(home)
        sys.modules.pop("engine", None)
        import engine  # noqa: PLC0415
        check("make_engine picks llama for a pack", isinstance(engine.make_engine(), lb.LlamaEngine))
        check("make_engine mock stays MLX", not isinstance(engine.make_engine(mock=True), lb.LlamaEngine))

    print(f"{'PASS' if not fails else 'FAIL'} llama backend ({len(fails)} failed)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
