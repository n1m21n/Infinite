// One engine run: a fresh folder, its own user, limits, then the folder is deleted. Nothing a job
// writes is trusted: outputs are opened without following links and size-checked before use.
const fs = require("fs");
const path = require("path");
const crypto = require("crypto");
const { spawn, spawnSync } = require("child_process");

const FIRST_UID = 20000;
const OUTPUT_CAP = 1024 * 1024;
// Read-only things the engine needs besides its own folder (Landlock; file permissions apply too).
const READABLE = ["/opt/infinite", "/usr/share", "/etc/ld.so.cache", "/etc/fonts", "/var/cache/fontconfig",
  "/proc/self", "/proc/cpuinfo", "/proc/meminfo", "/proc/stat", "/sys/devices/system/cpu", "/dev/urandom", "/dev/zero"];

class JobError extends Error {
  constructor(message, kind) { super(message); this.kind = kind; }
}

class Engine {
  constructor(cfg) {
    this.cfg = cfg.engine;
    this.free = Array.from({ length: this.cfg.slots }, (_, i) => i);
    this.waiting = [];
    fs.mkdirSync(this.cfg.jobsDir, { recursive: true });
    fs.chmodSync(this.cfg.jobsDir, 0o711); // a job may enter its own folder, not list the others
    for (const f of fs.readdirSync(this.cfg.jobsDir)) fs.rmSync(path.join(this.cfg.jobsDir, f), { recursive: true, force: true });
  }

  // Which sandbox layers this machine has. Throws when jobs cannot be isolated.
  probe() {
    if (process.getuid() !== 0) throw new Error("the server must start as root so each job can run as its own unprivileged user");
    const r = spawnSync(this.cfg.jail, ["--probe"], { encoding: "utf-8", timeout: 10000 });
    if (r.status !== 0) throw new Error(`sandbox unavailable: ${(r.stderr || "").trim()}`);
    const layers = JSON.parse(r.stdout);
    if (this.cfg.needLandlock && !layers.landlock) throw new Error("REQUIRE_LANDLOCK=1 and this kernel has no Landlock");
    // Shared scratch folders: no job may write outside its own.
    for (const d of ["/tmp", "/var/tmp", "/dev/shm", "/dev/mqueue", "/run/lock"]) {
      try { fs.chmodSync(d, 0o700); } catch {}
    }
    return layers;
  }

  async slot() {
    if (this.free.length) return this.free.pop();
    if (this.waiting.length >= this.cfg.queue) throw new JobError("the server is busy; try again in a minute", "busy");
    return new Promise((resolve) => this.waiting.push(resolve));
  }
  release(slot) {
    const next = this.waiting.shift();
    if (next) next(slot);
    else this.free.push(slot);
  }

  // plan(dir) -> { files: {name: text or bytes}, args: [...], outputs: [names], program? (default: the engine) }
  async run(plan) {
    const slot = await this.slot();
    const uid = FIRST_UID + slot;
    let dir = null;
    try {
      dir = path.join(this.cfg.jobsDir, crypto.randomBytes(12).toString("hex"));
      const { files = {}, args, outputs = [], program } = plan(dir);
      fs.mkdirSync(dir, { mode: 0o700 });
      for (const sub of ["home", "tmp"]) {
        fs.mkdirSync(path.join(dir, sub), { mode: 0o700 });
        fs.chownSync(path.join(dir, sub), uid, uid);
      }
      for (const [name, data] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, name), data, { mode: 0o600 });
        fs.chownSync(path.join(dir, name), uid, uid);
      }
      // Each job gets its own copy of the shader cache, so one job cannot poison another's.
      if (this.cfg.shaderCache && fs.existsSync(this.cfg.shaderCache)) {
        const cache = path.join(dir, "shader-cache");
        fs.cpSync(this.cfg.shaderCache, cache, { recursive: true });
        chownTree(cache, uid);
      }
      fs.chownSync(dir, uid, uid);
      const result = await this.exec(dir, uid, args, program || this.cfg.binary);
      result.outputs = {};
      for (const name of outputs) {
        const data = this.collect(path.join(dir, name), uid);
        if (data) result.outputs[name] = data;
      }
      return result;
    } finally {
      if (dir) fs.rmSync(dir, { recursive: true, force: true });
      this.release(slot);
    }
  }

  collect(file, uid) {
    let fd = null;
    try {
      fd = fs.openSync(file, fs.constants.O_RDONLY | fs.constants.O_NOFOLLOW | fs.constants.O_NONBLOCK);
      const st = fs.fstatSync(fd);
      if (!st.isFile() || st.nlink !== 1 || st.uid !== uid || st.size > this.cfg.fileBytes) return null;
      return fs.readFileSync(fd);
    } catch {
      return null;
    } finally {
      if (fd !== null) fs.closeSync(fd);
    }
  }

  exec(dir, uid, args, program) {
    const c = this.cfg;
    const home = path.join(dir, "home");
    // Nothing from the server's environment (secrets, tokens) reaches a job.
    const env = {
      PATH: "/nonexistent",
      LANG: "C.UTF-8",
      LD_LIBRARY_PATH: path.join(path.dirname(c.binary), "lib"),
      HOME: home,
      XDG_CONFIG_HOME: path.join(home, ".config"),
      XDG_CACHE_HOME: path.join(home, ".cache"),
      XDG_DATA_HOME: path.join(home, ".local/share"),
      XDG_RUNTIME_DIR: path.join(dir, "tmp"),
      TMPDIR: path.join(dir, "tmp"),
      LIBGL_ALWAYS_SOFTWARE: "1",
      GALLIUM_DRIVER: "llvmpipe",
      MESA_SHADER_CACHE_DIR: path.join(dir, "shader-cache"),
      INFINITE_NO_UPDATE_CHECK: "1",
      INFINITE_NO_SINGLE_INSTANCE: "1",
      INFINITE_NO_SCREEN: "1", // software EGL, no display server
    };
    const jail = ["--uid", String(uid), "--cpu", String(c.cpuSec), "--mem", String(c.memBytes), "--fsize", String(c.fileBytes),
      "--threads", String(c.threads), "--rw", dir];
    for (const p of READABLE) jail.push("--ro", p);
    if (c.needLandlock) jail.push("--need-landlock");
    jail.push("--", program, ...args);

    return new Promise((resolve, reject) => {
      const started = Date.now();
      const child = spawn(c.jail, jail, { cwd: dir, env, detached: true, stdio: ["ignore", "pipe", "pipe"] });
      let stdout = "";
      let stderr = "";
      let killed = null;
      let peakRss = 0;
      const kill = (why) => {
        killed = killed || why;
        try { process.kill(-child.pid, "SIGKILL"); } catch {}
        try { child.kill("SIGKILL"); } catch {}
      };
      child.stdout.on("data", (d) => { stdout = (stdout + d).slice(-OUTPUT_CAP); });
      child.stderr.on("data", (d) => { stderr = (stderr + d).slice(-16 * 1024); });
      const timer = setTimeout(() => kill("time"), c.timeoutSec * 1000);
      const watch = setInterval(() => {
        const rss = rssOf(child.pid);
        peakRss = Math.max(peakRss, rss);
        if (rss > c.memBytes) kill("memory");
        else if (sizeOf(dir) > c.dirBytes) kill("disk");
      }, 100);
      const done = () => { clearTimeout(timer); clearInterval(watch); };
      child.on("error", (err) => { done(); reject(err); });
      child.on("close", (code, signal) => {
        done();
        if (code === 126 && stderr.includes("jail:")) return reject(new Error(stderr.trim()));
        if (!killed && signal === "SIGXFSZ") killed = "disk";
        if (!killed && signal === "SIGXCPU") killed = "time";
        let status = null;
        const last = stdout.trim().split("\n").pop();
        try { status = JSON.parse(last); } catch {}
        resolve({ code, signal, killed, status, stdout, stderr, ms: Date.now() - started, peakRss });
      });
    });
  }
}

function chownTree(p, uid) {
  fs.chownSync(p, uid, uid);
  if (fs.statSync(p).isDirectory()) for (const f of fs.readdirSync(p)) chownTree(path.join(p, f), uid);
}

function rssOf(pid) {
  try {
    const m = /VmRSS:\s+(\d+) kB/.exec(fs.readFileSync(`/proc/${pid}/status`, "utf-8"));
    return m ? Number(m[1]) * 1024 : 0;
  } catch {
    return 0;
  }
}

// Bytes a job holds on disk. Bounded walk: a job that makes very many files counts as too big.
function sizeOf(root) {
  let total = 0;
  let seen = 0;
  const walk = (dir) => {
    let entries;
    try { entries = fs.readdirSync(dir, { withFileTypes: true }); } catch { return; }
    for (const e of entries) {
      if (++seen > 2000) { total = Number.MAX_SAFE_INTEGER; return; }
      const p = path.join(dir, e.name);
      if (e.isDirectory()) walk(p);
      else {
        try { total += fs.lstatSync(p).blocks * 512; } catch {}
      }
    }
  };
  walk(root);
  return total;
}

module.exports = { Engine, JobError };
