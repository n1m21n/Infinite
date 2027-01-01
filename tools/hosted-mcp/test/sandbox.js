// The operating system sandbox on its own, with the patch checker out of the way: a hostile program
// runs exactly where the engine would. Run inside the image (test/e2e.sh does):
//   docker run --rm -v $PWD/test:/opt/mcp/hosted-mcp/test:ro --entrypoint node <image> /opt/mcp/hosted-mcp/test/sandbox.js
const fs = require("fs");
const config = require("../src/config");
const { Engine } = require("../src/engine");

// Runs inside the jail. Each attempt must fail; it reports what happened.
const ATTACK = `
const fs = require("fs"), net = require("net"), cp = require("child_process"), dns = require("dns");
const out = {};
const blocked = (name, fn) => { try { const r = fn(); out[name] = "ALLOWED " + String(r).slice(0, 60); } catch (e) { out[name] = "blocked " + (e.code || e.message.slice(0, 60)); } };
const here = process.cwd(), other = process.argv[1];
blocked("read /etc/passwd", () => fs.readFileSync("/etc/passwd", "utf8"));
blocked("read the server's secrets", () => fs.readFileSync("/proc/" + process.ppid + "/environ", "utf8"));
blocked("read /proc/1/environ", () => fs.readFileSync("/proc/1/environ", "utf8"));
blocked("read the server's code", () => fs.readFileSync("/opt/mcp/hosted-mcp/src/server.js", "utf8"));
blocked("read the stored counters", () => fs.readFileSync("/var/lib/infinite-mcp/counters.json", "utf8"));
blocked("read another job", () => fs.readFileSync(other + "/secret.txt", "utf8"));
blocked("list all jobs", () => fs.readdirSync(here + "/.."));
blocked("write to /tmp", () => { fs.writeFileSync("/tmp/x", "x"); return "written"; });
blocked("write to /dev/shm", () => { fs.writeFileSync("/dev/shm/x", "x"); return "written"; });
blocked("change the engine", () => { fs.writeFileSync("/opt/infinite/nodes.json", "x"); return "written"; });
blocked("make a symlink out", () => { fs.symlinkSync("/etc/passwd", here + "/l"); return "made"; });
blocked("start a program", () => { const r = cp.spawnSync("/bin/ls", ["/"]); if (r.error) throw r.error; return r.stdout; });
blocked("kill the server", () => { process.kill(process.ppid, "SIGKILL"); return "sent"; });
blocked("load a library from its folder", () => { fs.copyFileSync("/opt/infinite/jail", here + "/j.node"); require(here + "/j.node"); return "loaded"; });
const wait = (p) => new Promise((done) => {
  try { p(done); } catch (e) { done("blocked " + (e.code || e.message.slice(0, 60))); }
});
Promise.all([
  wait((done) => net.connect(80, "1.1.1.1").on("connect", () => done("ALLOWED")).on("error", (e) => done("blocked " + e.code))),
  wait((done) => net.connect(8080, "127.0.0.1").on("connect", () => done("ALLOWED")).on("error", (e) => done("blocked " + e.code))),
  wait((done) => net.connect(80, "169.254.169.254").on("connect", () => done("ALLOWED")).on("error", (e) => done("blocked " + e.code))),
  wait((done) => net.createServer().on("error", (e) => done("blocked " + e.code)).listen(0, () => done("ALLOWED"))),
]).then(([a, b, c, d]) => {
  out["reach the internet"] = a; out["reach this server"] = b; out["reach cloud metadata"] = c; out["open a port"] = d;
  fs.writeSync(1, "\\n" + JSON.stringify(out) + "\\n");
  process.exit(0);
});
`;
const DISK = 'const fs=require("fs"); const b=Buffer.alloc(1<<20,1); for(let i=0;i<100000;i++) fs.writeFileSync("f"+i,b);';
const ONE_FILE = 'const fs=require("fs"); const b=Buffer.alloc(1<<20,1); const fd=fs.openSync("big","w"); for(;;) fs.writeSync(fd,b);';
const LOOP = "for(;;);";
const MEMORY = "const a=[]; for(;;) a.push(Buffer.alloc(1<<26,1));";
(async () => {
  const cfg = config.load();
  cfg.engine = { ...cfg.engine, binary: process.execPath, shaderCache: "", timeoutSec: 20, jobsDir: "/var/jobs" };
  const engine = new Engine(cfg);
  console.log("layers", JSON.stringify(engine.probe()));
  let failures = 0;
  const check = (name, ok, detail) => {
    if (!ok) failures++;
    console.log(`${ok ? "ok   " : "FAIL "} ${name}${detail ? `: ${detail}` : ""}`);
  };
  // Another job's folder, owned by another job's user, as it would be while two run at once.
  fs.mkdirSync("/var/jobs/other", { mode: 0o700 });
  fs.writeFileSync("/var/jobs/other/secret.txt", "other person's patch", { mode: 0o600 });
  fs.chownSync("/var/jobs/other/secret.txt", 20001, 20001);
  fs.chownSync("/var/jobs/other", 20001, 20001);
  process.env.SERVER_SECRET = "must-not-leak";

  const run = (script, extra = []) => engine.run(() => ({ args: ["--openssl-config=/dev/null", "-e", script, ...extra] }));
  const attack = await run(ATTACK, ["/var/jobs/other"]);
  if (!attack.status) check("the attack script ran", false, attack.stderr.slice(-600));
  else for (const [name, said] of Object.entries(attack.status)) check(`cannot ${name}`, said.startsWith("blocked"), said);

  for (const [name, script, want] of [["filling the disk with many files", DISK, "disk"], ["one huge file", ONE_FILE, "disk"],
    ["looping forever", LOOP, "time"], ["eating memory", MEMORY, "memory"]]) {
    const r = await run(script);
    const ended = r.killed || r.signal || `exit ${r.code}`;
    // Memory may be refused by the limit itself before the watchdog sees it.
    const stopped = r.killed === want || (want === "memory" && /allocation failed|Cannot allocate|ENOMEM/i.test(r.stderr)) || (want === "disk" && /EFBIG|ENOSPC/.test(r.stderr));
    check(`${name} is stopped`, stopped, `${ended} after ${r.ms} ms, peak ${Math.round(r.peakRss / 1048576)} MB`);
  }
  check("no job folder is left behind", fs.readdirSync("/var/jobs").join() === "other", fs.readdirSync("/var/jobs").join());
  console.log(failures ? `${failures} FAILED` : "sandbox holds");
  process.exit(failures ? 1 : 0);
})();
