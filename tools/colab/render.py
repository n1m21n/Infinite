#!/usr/bin/env python3
"""Render an Infinite patch on a Linux GPU machine (Google Colab): build once, then stills or a run of frames.

    python3 tools/colab/render.py --patch film/patch.inf --out renders/film --seconds 12 --fps 24 --size 1080x1350

Every finished frame is copied to --out at once, and a restart carries on from the first frame that is missing there.
The build is kept as one archive in --cache (a Drive folder), so only the first run on a new commit compiles.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tarfile
import time

SRC = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUILD = "/content/infinite-build" if os.path.isdir("/content") else os.path.join(SRC, "build-colab")

def run(cmd, **kw):
    print("$", " ".join(cmd), flush=True)
    return subprocess.run(cmd, check=True, **kw)

def whole_png(path):
    """A PNG with its closing chunk: one still being written (or cut off by a stopped machine) is not a frame."""
    try:
        with open(path, "rb") as f:
            f.seek(-12, os.SEEK_END)
            return f.read(12)[4:8] == b"IEND"
    except OSError:
        return False

def publish(src, dst):
    """Copy that never leaves a half file under the final name."""
    shutil.copyfile(src, dst + ".part")
    os.replace(dst + ".part", dst)

def build(cache, jobs):
    binary = os.path.join(BUILD, "Infinite")
    if os.path.exists(binary):
        return binary
    key = subprocess.run(["git", "-C", SRC, "rev-parse", "--short=12", "HEAD"], capture_output=True, text=True).stdout.strip() or "nogit"
    archive = os.path.join(cache, "infinite-linux-%s.tar.gz" % key) if cache else None
    t0 = time.time()
    if not shutil.which("glslangValidator") or not os.path.exists("/usr/include/vulkan/vulkan.h"):
        run(["bash", os.path.join(SRC, "tools/linux/deps-apt.sh")], stdout=subprocess.DEVNULL)
    if archive and os.path.exists(archive):
        print("Using the build kept in Drive (%s)." % os.path.basename(archive), flush=True)
        with tarfile.open(archive) as t:
            t.extractall(os.path.dirname(BUILD))
        return binary
    print("No kept build for this version: compiling. This happens once and takes a while on a small machine.", flush=True)
    env = dict(os.environ, CC="clang", CXX="clang++")
    run(["cmake", "-S", SRC, "-B", BUILD, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DINFINITE_VULKAN=ON",
         "-DINFINITE_ENABLE_VST3=OFF"], env=env, stdout=subprocess.DEVNULL)
    run(["ninja", "-C", BUILD, "-j", str(jobs), "Infinite"], env=env)
    print("Compiled in %.0f min." % ((time.time() - t0) / 60), flush=True)
    if archive:
        os.makedirs(cache, exist_ok=True)
        skip = (".o", ".a", ".ninja_log", ".ninja_deps", ".nupkg", ".zip", ".xz")
        with tarfile.open("/tmp/infinite-build.tar.gz", "w:gz", compresslevel=1) as t:
            t.add(BUILD, arcname=os.path.basename(BUILD),
                  filter=lambda i: None if i.name.endswith(skip) or "/CMakeFiles" in i.name or i.name.endswith("-src/.git") else i)
        publish("/tmp/infinite-build.tar.gz", archive)
    return binary

def engine_env(traced):
    env = dict(os.environ, INFINITE_RHI="vulkan", INFINITE_RUNUP_DRAFT="1")
    env["INFINITE_NO_SCREEN"] = "1"  # EGL on the GPU, no X server
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    if traced:
        env["INFINITE_LIVE_ENGINE"] = "15"  # the path-traced, settled picture whatever the patch's view was set to
    return env

class Log:
    """Echoes what matters from the app's output and keeps the GPU line."""
    def __init__(self):
        self.gpu = None
        self.problems = []

    def line(self, s):
        m = re.match(r"vulkan: (.*), ray query (on|off)", s)
        if m and not self.gpu:
            self.gpu = m.group(1)
            print("GPU: %s | ray query: %s" % (m.group(1), m.group(2)), flush=True)
        elif re.search(r"vulkan|E_[A-Z]+|W_ENGINE|error|Error", s):
            self.problems.append(s)
            print(s[:300], flush=True)

def app(binary, args, env, log, tick=None):
    """Runs the app, following its output; `tick` is called about once a second while it works."""
    logpath = "/tmp/infinite-run.log"
    with open(logpath, "w") as out:
        p = subprocess.Popen([binary] + args, env=env, stdout=out, stderr=subprocess.STDOUT)
    seen = 0
    while True:
        done = p.poll() is not None
        with open(logpath, errors="replace") as f:
            f.seek(seen)
            while True:
                at = f.tell()
                s = f.readline()
                if not s or (not s.endswith("\n") and not done):
                    seen = at
                    break
                log.line(s.rstrip("\n"))
        if tick:
            tick(done)
        if done:
            return p.returncode
        time.sleep(1)

def size_args(a):
    # --render-size makes the 3D nodes of that shape render at it; --size alone only rescales the finished picture.
    return ["--render-size", a.size, "--size", a.size] if a.size else []

def frames(binary, a, env):
    total = max(1, round(a.seconds * a.fps))
    os.makedirs(a.out, exist_ok=True)
    name = lambda i: "%06d.png" % i  # the app's own sequence names
    first = 0
    while first < total and whole_png(os.path.join(a.out, name(first))):
        first += 1
    if first == total:
        print("All %d frames are already in %s. Nothing to do." % (total, a.out))
        return 0
    print("Rendering frames %d to %d of %d." % (first, total - 1, total), flush=True)
    local = "/tmp/infinite-frames"
    shutil.rmtree(local, ignore_errors=True)
    os.makedirs(local)
    state = {"next": first, "t": time.time(), "saved": 0}

    def save(done):
        # A frame is saved once it is whole; the writer works in order.
        while state["next"] < total:
            src = os.path.join(local, name(state["next"]))
            if not whole_png(src):
                return
            publish(src, os.path.join(a.out, name(state["next"])))
            os.remove(src)
            now = time.time()
            note = " (includes loading and any run-up)" if state["saved"] == 0 else ""
            print("frame %d/%d saved, %.1f s%s" % (state["next"] + 1, total, now - state["t"], note), flush=True)
            state["t"] = now
            state["next"] += 1
            state["saved"] += 1

    log = Log()
    t0 = time.time()
    args = ["--frames-dir", a.patch, local, "--range", "%d-%d" % (first, total - 1), "--fps", str(a.fps), "--timeout", "86400"]
    args += size_args(a)
    rc = app(binary, args, env, log, save)
    save(True)
    if state["saved"]:
        print("Average %.1f s per frame over %d frames." % ((time.time() - t0) / state["saved"], state["saved"]))
    if state["next"] < total:
        print("Stopped at frame %d with code %d. Press play again to carry on from there." % (state["next"], rc))
        return rc or 1
    print("Done: %d frames in %s" % (total, a.out))
    return 0

def still(binary, a, env):
    os.makedirs(a.out, exist_ok=True)
    local = "/tmp/infinite-still.png"
    if os.path.exists(local):
        os.remove(local)
    args = ["--frame", a.patch, str(a.time), local, "--timeout", "86400"]
    args += size_args(a)
    t0 = time.time()
    rc = app(binary, args, env, Log())
    if not whole_png(local):
        print("No picture (code %d)." % rc)
        return rc or 1
    dst = os.path.join(a.out, "still_%gs.png" % a.time)
    publish(local, dst)
    print("Saved %s in %.1f s (loading included)." % (dst, time.time() - t0))
    return 0

def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--patch", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--still", action="store_true", help="one picture at --time instead of a run of frames")
    p.add_argument("--time", type=float, default=0.0)
    p.add_argument("--seconds", type=float, default=10.0)
    p.add_argument("--fps", type=int, default=24)
    p.add_argument("--size", default="", help="WxH; empty = the patch's own")
    p.add_argument("--keep-engine", action="store_true", help="use the engine the patch is set to, not the path tracer")
    p.add_argument("--cache", default="", help="folder that keeps the compiled build")
    p.add_argument("--jobs", type=int, default=0)
    a = p.parse_args()
    a.patch = os.path.abspath(a.patch)
    a.out = os.path.abspath(a.out)
    if not os.path.isfile(a.patch):
        sys.exit("No patch at %s" % a.patch)
    subprocess.run([sys.executable, os.path.join(SRC, "tools/colab/probe.py")])
    mem_gb = os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") / 1e9
    jobs = a.jobs or max(1, min(os.cpu_count() or 2, int(mem_gb / 2.5)))
    binary = build(a.cache, jobs)
    env = engine_env(not a.keep_engine)
    return still(binary, a, env) if a.still else frames(binary, a, env)

if __name__ == "__main__":
    sys.exit(main())
