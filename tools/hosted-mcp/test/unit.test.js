// Needs no engine and no container. With FIRESTORE_EMULATOR_HOST set, the counter tests also run
// against the Firestore emulator.
const test = require("node:test");
const assert = require("node:assert");
const fs = require("fs");
const os = require("os");
const path = require("path");
const zlib = require("zlib");
const { MemoryStore, FileStore, FirestoreStore } = require("../src/store");
const { Limits, LimitError } = require("../src/limits");
const { makeSigner } = require("../src/sign");
const { allowedRedirect } = require("../src/auth");
const { preview, decode } = require("../src/png");
const config = require("../src/config");

const cfg = () => {
  const c = config.load();
  c.quota = { rendersPerDay: 5, checksPerDay: 3, monthSeconds: 10000, monthRenders: 100, monthBytes: 1000, overheadSeconds: 2,
    monthRequests: 100, dayRequests: 50, requestSeconds: 1, startupSeconds: 15, replyBytes: 100 };
  c.engine.timeoutSec = 60;
  return c;
};
const dir = () => fs.mkdtempSync(path.join(os.tmpdir(), "hm-"));

const stores = { memory: () => new MemoryStore(), file: () => new FileStore(dir()) };
if (process.env.FIRESTORE_EMULATOR_HOST)
  stores.firestore = () => new FirestoreStore("demo-inf", "t" + process.hrtime.bigint());

for (const [kind, make] of Object.entries(stores)) {
  test(`${kind}: the daily limit holds when calls arrive together`, async () => {
    const limits = new Limits(make(), cfg());
    const got = await Promise.allSettled(Array.from({ length: 12 }, () => limits.reserve("alice", "render")));
    assert.equal(got.filter((g) => g.status === "fulfilled").length, 5);
    assert.deepEqual(got.filter((g) => g.status === "rejected" && !(g.reason instanceof LimitError)).map((g) => g.reason.message), []);
    await limits.reserve("bob", "render"); // another person still has theirs
  });

  test(`${kind}: the monthly stop counts reserved time, then gives back what was not used`, async () => {
    const c = cfg();
    c.quota.monthSeconds = 135; // two holds of 62 s fit, a third does not
    let now = Date.parse("2027-03-10T12:00:00Z");
    const limits = new Limits(make(), c, () => now);
    const a = await limits.reserve("a", "render");
    await limits.reserve("b", "render");
    await assert.rejects(limits.reserve("c", "render"), /this month/);
    now += 5000;
    await a.settle(); // 7 s used instead of 62
    await limits.reserve("c", "render");
    now = Date.parse("2027-04-01T07:00:01Z"); // a new month in US Pacific time
    await limits.reserve("d", "render");
  });

  test(`${kind}: a refused input costs nothing, and one-use values work once`, async () => {
    const limits = new Limits(make(), cfg());
    for (let i = 0; i < 9; i++) await (await limits.reserve("a", "render")).settle(true);
    assert.equal((await limits.left("a")).renders_left_today, 5);
    assert.equal(await limits.once("x1", 60), true);
    assert.equal(await limits.once("x1", 60), false);
    assert.equal(await limits.takeBytes(900), true);
    assert.equal(await limits.takeBytes(101), false);
  });
}

test("every request is metered, and the month closes on each of its limits", async () => {
  for (const [set, calls] of [[{ monthRequests: 2 }, 2], [{ dayRequests: 3 }, 3], [{ monthSeconds: 17 }, 2], [{ monthBytes: 350 }, 3]]) {
    const c = cfg();
    Object.assign(c.quota, set);
    const limits = new Limits(new MemoryStore(), c);
    for (let i = 0; i < calls; i++) await limits.admit(); // not settled: the reply reservation stays held
    await assert.rejects(limits.admit(), /free limit/, JSON.stringify(set));
  }
});

test("a settled request gives back the reply bytes it did not send", async () => {
  const c = cfg();
  c.quota.monthBytes = 250;
  const limits = new Limits(new MemoryStore(), c);
  for (let i = 0; i < 5; i++) await (await limits.admit())(10, 0.1);
  await (await limits.admit())(200, 0.1);
  await assert.rejects(limits.admit(), /month is used up/);
});

test("the same bytes count every time they are sent", async () => {
  const limits = new Limits(new MemoryStore(), cfg());
  assert.equal(await limits.takeBytes(400), true);
  assert.equal(await limits.takeBytes(400), true);
  assert.equal(await limits.takeBytes(400), false);
});

test("a render that could not be downloaded is not started", async () => {
  const limits = new Limits(new MemoryStore(), cfg());
  await assert.rejects(limits.reserve("a", "render", 1, 1001), /month is used up/);
});

test("when the counts cannot be read, the caller is refused", async () => {
  const limits = new Limits({ transact: async () => { throw new Error("store down"); } }, cfg());
  await assert.rejects(limits.admit(), /store down/);
  await assert.rejects(limits.reserve("a", "render"), /store down/);
  await assert.rejects(limits.takeBytes(1), /store down/);
});

test("counters survive a restart (file store)", async () => {
  const d = dir();
  const first = new Limits(new FileStore(d), cfg());
  for (let i = 0; i < 5; i++) await first.reserve("a", "render");
  const second = new Limits(new FileStore(d), cfg());
  await assert.rejects(second.reserve("a", "render"), LimitError);
});

test("signed values: purpose, tampering and expiry", () => {
  const s = makeSigner("k".repeat(32));
  const t = s.seal("access", { sub: "p" }, 60);
  assert.equal(s.open("access", t).sub, "p");
  assert.equal(s.open("refresh", t), null);
  assert.equal(s.open("access", t.slice(0, -2) + (t.endsWith("AA") ? "BB" : "AA")), null);
  assert.equal(s.open("access", s.seal("access", { sub: "p" }, -1)), null);
  assert.equal(makeSigner("j".repeat(32)).open("access", t), null);
});

test("only Claude and loopback may receive a sign-in", () => {
  assert.ok(allowedRedirect("https://claude.ai/api/mcp/auth_callback"));
  assert.ok(allowedRedirect("http://localhost:51234/callback"));
  for (const bad of ["https://evil.example/cb", "https://claude.ai.evil.example/api/mcp/auth_callback", "http://localhost.evil.example/", "https://claude.ai/other", "javascript:alert(1)"])
    assert.ok(!allowedRedirect(bad), bad);
});

test("preview shrinks a picture and keeps its colour", () => {
  const w = 900, h = 600;
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) raw.set([200, 10, 40], y * (w * 3 + 1) + 1 + x * 3);
  const chunk = (type, data) => { const o = Buffer.alloc(12 + data.length); o.writeUInt32BE(data.length, 0); o.write(type, 4); data.copy(o, 8); return o; };
  const head = Buffer.alloc(13);
  head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4); head[8] = 8; head[9] = 2;
  const png = Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk("IHDR", head), chunk("IDAT", zlib.deflateSync(raw)), chunk("IEND", Buffer.alloc(0))]);
  const small = decode(preview(png));
  assert.deepEqual([small.w, small.h], [480, 320]);
  assert.deepEqual([...small.px.subarray(0, 3)], [200, 10, 40]);
  assert.equal(preview(Buffer.from("not a png")), null);
});
