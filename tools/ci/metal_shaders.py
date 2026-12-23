#!/usr/bin/env python3
"""Compile the 3D engine's Metal shaders without a GPU.

The app compiles them when it runs, so a Mac build that passes says nothing about them. This takes each `NSString* const k...Shader`
out of src/engine/rhi/MetalDevice.mm together with the shared R3D_* macros, and gives the text to Xcode's own compiler (macOS only).

  python3 tools/ci/metal_shaders.py            compile them all
  python3 tools/ci/metal_shaders.py --out dir  only write the .metal files (any system)
"""
import argparse, os, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "src", "engine", "rhi", "MetalDevice.mm")
# Shader, name of the variant, extra defines: the app compiles the raster library twice.
VARIANTS = {"kRasterShader": [("", []), ("_inv", ["-DINV_POS=1"])]}


def write_shaders(out):
    text = open(SRC, encoding="utf-8").read()
    found = re.findall(r'NSString\* const (k\w*Shader) = @(R"\(.*?\)");\n', text, re.S)
    if not found:
        sys.exit("metal_shaders: no shader found in MetalDevice.mm")
    includes = "".join(l + "\n" for l in re.findall(r'^#include "nodes/Render3D\w+\.h"', text, re.M))
    paths = []
    for name, body in found:
        cpp, exe = os.path.join(out, name + ".cpp"), os.path.join(out, name + ".exe")
        with open(cpp, "w", encoding="utf-8") as f:
            f.write('#include "engine/rhi/RasterRecords.h"\n' + includes + "#include <cstdio>\nstatic const char* const s = " + body +
                    ";\nint main() { std::fputs(s, stdout); }\n")
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-w", "-I", os.path.join(ROOT, "src"), cpp, "-o", exe], check=True)
        path = os.path.join(out, name + ".metal")
        with open(path, "wb") as f:
            f.write(subprocess.run([exe], check=True, stdout=subprocess.PIPE).stdout)
        paths.append((name, path))
    return paths


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out")
    a = ap.parse_args()
    if a.out:
        os.makedirs(a.out, exist_ok=True)
        for name, path in write_shaders(a.out):
            print(path, os.path.getsize(path), "bytes")
        return 0
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        for name, path in write_shaders(d):
            for tag, defines in VARIANTS.get(name, [("", [])]):
                r = subprocess.run(["xcrun", "-sdk", "macosx", "metal", "-std=macos-metal2.4", "-w", *defines, "-c", path, "-o",
                                    os.path.join(d, name + tag + ".air")], capture_output=True, text=True)
                print(name + tag, "OK" if r.returncode == 0 else "FAILED")
                if r.returncode != 0:
                    print(r.stderr[:6000])
                bad += r.returncode != 0
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
