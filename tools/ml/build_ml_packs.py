#!/usr/bin/env python3
"""Build the 2D AI extension packs for every platform (select, ocr, upscale, art, inpaint, inpaint-clean, pose).

What: one zip per pack per platform, <id>-<platform>.zip, ready for tools/release/publish_extensions.py. Each zip
holds pack.json, models/<files> (exactly what src/core/ml/ModelRegistry.cpp names for that pack), lib/<ONNX
Runtime for that platform>, LICENSE-onnxruntime, the model licences and NOTICE.txt.
Why: the packs used to be built by hand for macOS only (build_pack.sh), so Windows and Linux users saw the AI
tools with nothing to install.

Inputs:
  --models DIR   every model file flat in one folder (the macOS install keeps them in
                 ~/Library/Application Support/Infinite/extensions/<pack>/models; --models may repeat)
  --ort DIR      DIR/<platform>/lib/... and DIR/LICENSE-onnxruntime; the tracking pack's runtime per platform
                 (unzip tracking-*-<platform>.zip 'lib/*' LICENSE-onnxruntime -d DIR/<platform>)
  --apache FILE  the Apache License 2.0 text (apache.org/licenses/LICENSE-2.0.txt)
Models with a SHA-256 in the registry are checked against it before packing.

Usage:
    python3 tools/ml/build_ml_packs.py --models M1 --models M2 --ort ORT --apache LICENSE-2.0.txt --out OUT [--only select ocr]

Infinite, by Naman Soni (n1m21n), https://infinitedevices.org
"""
from __future__ import annotations

import argparse, hashlib, json, os, sys, zipfile
from pathlib import Path

PLATFORMS = ("macos", "windows-x64", "windows-arm64", "linux-x64")

MIT_PICSART = """MIT License

Copyright (c) 2024 Picsart AI Research (PAIR)

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of
the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
"""

MIT_INFINITE = MIT_PICSART.replace("2024 Picsart AI Research (PAIR)", "2026 Naman Soni (n1m21n)")

# id -> version, model files (with the registry SHA-256 where it pins one), licence files, notice
PACKS = {
    "select": {
        "version": "1.0.0",
        "models": {"sam_enc.onnx": "", "vision_encoder.onnx_data": "", "sam_dec.onnx": "",
                   "prompt_encoder_mask_decoder.onnx_data": "", "depth.onnx": "",
                   "modnet.onnx": "25f165da9bfd30830a575f1f0490f1acd995975cb349bc02f3d79332e1fe5cf6",
                   "dfine_s_coco.onnx": "900316a5c18fd176ff5bd08048768c892d051156d9b0fe0bf692e753331e8ed1"},
        "licences": {"LICENSE-Apache-2.0": "apache"},
        "notice": ["Meta SAM 2.1 Tiny (Apache-2.0). https://github.com/facebookresearch/sam2",
                   "Depth Anything V2 Small (Apache-2.0). https://github.com/DepthAnything/Depth-Anything-V2",
                   "MODNet (ZHKKKe, Apache-2.0). Ke et al., AAAI 2022. https://github.com/ZHKKKe/MODNet",
                   "D-FINE-S COCO (Peterande, Apache-2.0; MS COCO CC-BY-4.0). https://github.com/Peterande/D-FINE"],
    },
    "ocr": {
        "version": "1.0.0",
        "models": {"ppocr_det.onnx": "d2a7720d45a54257208b1e13e36a8479894cb74155a5efe29462512d42f49da9",
                   "ppocr_rec.onnx": "48fc40f24f6d2a207a2b1091d3437eb3cc3eb6b676dc3ef9c37384005483683b",
                   "ppocr_keys_v1.txt": ""},
        "licences": {"LICENSE-Apache-2.0": "apache"},
        "notice": ["PaddleOCR PP-OCRv4 Mobile / RapidOCR (Apache-2.0). https://github.com/PaddlePaddle/PaddleOCR"],
    },
    "upscale": {
        "version": "1.0.0",
        "models": {"span_2x_clean.onnx": "5dafe91d3466726d03a2c07c5c8020fc77d66e806428eaa88941ceb6e9fef509"},
        "licences": {"LICENSE-Apache-2.0": "apache"},
        "notice": ["Clean-room SPAN 2x (Apache-2.0), by Naman Soni (n1m21n). Trained on PD12M (CC0) and Infinite "
                   "renders."],
    },
    "art": {
        "version": "1.0.0",
        "models": {"lineart_clean.onnx": "3dbdb68c06b7e0d7cbd9a1b00cd940efedffc942d576d0fcfdd7f83060a51b56",
                   "colorize_clean.onnx": "f12c6018da46d00571e80f25bb837ab118dcee7d57247af5fa36754e5915ef96"},
        "licences": {"LICENSE-MIT": "mit_infinite", "LICENSE-Apache-2.0": "apache"},
        "notice": ["Clean-room Photo-to-Lineart (MIT) and Auto-Colorize (Apache-2.0), by Naman Soni (n1m21n). "
                   "Trained on Infinite G-buffer renders and PD12M (CC0)."],
    },
    "inpaint": {
        "version": "0.1.1",
        "models": {"migan_pipeline_v2.onnx": ""},
        "licences": {"LICENSE-MI-GAN": "mit_picsart"},
        "notice": ["MI-GAN (Picsart AI Research, MIT licence: LICENSE-MI-GAN). Sargsyan et al., \"MI-GAN: A Simple "
                   "Baseline for Image Inpainting on Mobile Devices\", ICCV 2023. "
                   "https://github.com/Picsart-AI-Research/MI-GAN",
                   "",
                   "These weights were trained on Places2 (places2.csail.mit.edu), which its authors offer for "
                   "academic research and education. Installing this pack is your choice; Infinite's Remove tool "
                   "works without it."],
    },
    "inpaint-clean": {
        "version": "1.0.0",
        "models": {"migan_clean_512.onnx": "35c4ce8c1aa050a6cbff2ef3c059db1b784b7cf649e386b8768a54b4c15ae09d"},
        "licences": {"LICENSE-MIT": "mit_infinite"},
        "notice": ["Clean-room 512x512 inpainting (MIT), by Naman Soni (n1m21n). Trained on PD12M (CC0) and "
                   "Infinite renders; no Places2."],
    },
    "pose": {
        "version": "1.0.0",
        "models": {"rtmpose_s_coco_clean.onnx": "ba375a7041624b9a74774fe10135e22b2a5b0f074471f0f65a4ee414ec05218d"},
        "licences": {"LICENSE-Apache-2.0": "apache"},
        "notice": ["Clean-room 17-keypoint pose (Apache-2.0), by Naman Soni (n1m21n). Trained on MS COCO val2017 "
                   "(CC-BY-4.0)."],
    },
}


def sha256(p: Path) -> str:
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def find(name: str, dirs) -> Path:
    for d in dirs:
        p = Path(d) / name
        if p.is_file():
            return p
    sys.exit(f"{name}: not in any --models folder")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--models", action="append", required=True)
    ap.add_argument("--ort", required=True)
    ap.add_argument("--apache", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--only", nargs="*")
    a = ap.parse_args()

    texts = {"apache": Path(a.apache).read_text(), "mit_picsart": MIT_PICSART, "mit_infinite": MIT_INFINITE}
    if "Apache License" not in texts["apache"] or "Version 2.0" not in texts["apache"]:
        sys.exit(f"{a.apache}: not the Apache License 2.0 text")
    ort = Path(a.ort)
    ort_lic = (ort / "LICENSE-onnxruntime").read_text()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)

    for pid, spec in PACKS.items():
        if a.only and pid not in a.only:
            continue
        files = {}
        for name, want in spec["models"].items():
            p = find(name, a.models)
            if want and sha256(p) != want:
                sys.exit(f"{p}: SHA-256 does not match the registry")
            files[name] = p
        notice = "\n".join(spec["notice"]) + "\n\nONNX Runtime (Microsoft, MIT licence: LICENSE-onnxruntime).\n"
        for plat in PLATFORMS:
            libdir = ort / plat / "lib"
            libs = sorted(libdir.iterdir()) if libdir.is_dir() else []
            if not libs:
                sys.exit(f"{libdir}: no ONNX Runtime for {plat}")
            zp = out / f"{pid}-{plat}.zip"
            with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as z:
                z.writestr("pack.json", json.dumps({"id": pid, "version": spec["version"]}) + "\n")
                for name, p in files.items():
                    z.write(p, f"models/{name}")
                for lib in libs:
                    info = zipfile.ZipInfo(f"lib/{lib.name}", date_time=(2026, 1, 1, 0, 0, 0))
                    info.external_attr = 0o100755 << 16
                    info.compress_type = zipfile.ZIP_DEFLATED
                    z.writestr(info, lib.read_bytes())
                z.writestr("LICENSE-onnxruntime", ort_lic)
                for fname, key in spec["licences"].items():
                    z.writestr(fname, texts[key])
                z.writestr("NOTICE.txt", notice)
            print(f"{zp.name}: {zp.stat().st_size / 1e6:.1f} MB", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
