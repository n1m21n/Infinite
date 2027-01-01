// Counters that survive a restart. One operation: transact(keys, fn). fn gets the current documents
// (or null) and returns { writes: { key: doc }, result }; the writes apply only if none of the read
// documents changed meanwhile. Documents are flat objects of integers and strings.
const fs = require("fs");
const path = require("path");
const { accessToken } = require("./gcp");

class MemoryStore {
  constructor() { this.docs = new Map(); this.lock = Promise.resolve(); }
  transact(keys, fn) {
    const run = this.lock.then(async () => {
      const out = fn(Object.fromEntries(keys.map((k) => [k, this.docs.has(k) ? { ...this.docs.get(k) } : null])));
      for (const [k, v] of Object.entries(out.writes || {})) this.docs.set(k, v);
      if (out.writes && Object.keys(out.writes).length) this.save();
      return out.result;
    });
    this.lock = run.catch(() => {});
    return run;
  }
  save() {}
}

// One JSON file, replaced atomically. For one instance only (local testing, a single VM).
class FileStore extends MemoryStore {
  constructor(dir) {
    super();
    fs.mkdirSync(dir, { recursive: true, mode: 0o700 });
    this.file = path.join(dir, "counters.json");
    // A damaged file stops the server rather than starting every counter again from zero.
    if (fs.existsSync(this.file)) this.docs = new Map(Object.entries(JSON.parse(fs.readFileSync(this.file, "utf-8"))));
  }
  save() {
    const now = Date.now();
    for (const [k, v] of this.docs) if (v.expireAt && v.expireAt * 1000 < now) this.docs.delete(k);
    const tmp = this.file + ".tmp";
    fs.writeFileSync(tmp, JSON.stringify(Object.fromEntries(this.docs)), { mode: 0o600 });
    fs.renameSync(tmp, this.file);
  }
}

// Firestore over REST, in a transaction. Survives restarts and is shared by every instance.
class FirestoreStore {
  constructor(project, collection = "infinite_mcp") {
    const emulator = process.env.FIRESTORE_EMULATOR_HOST;
    this.emulator = !!emulator;
    this.root = emulator ? `http://${emulator}/v1` : "https://firestore.googleapis.com/v1";
    this.db = `projects/${project}/databases/(default)`;
    this.collection = collection;
  }
  name(key) { return `${this.db}/documents/${this.collection}/${key}`; }
  async call(method, body) {
    const token = this.emulator ? "owner" : await accessToken();
    const res = await fetch(`${this.root}/${this.db}/documents:${method}`, {
      method: "POST",
      headers: { authorization: `Bearer ${token}`, "content-type": "application/json" },
      body: JSON.stringify(body),
      signal: AbortSignal.timeout(10000),
    });
    const text = await res.text();
    if (!res.ok) {
      const err = new Error(`firestore ${method}: ${res.status} ${text.slice(0, 300)}`);
      err.retry = res.status === 409 || res.status === 429 || res.status >= 500 || text.includes("ABORTED");
      throw err;
    }
    return text ? JSON.parse(text) : {};
  }
  async transact(keys, fn) {
    let last;
    let previous;
    for (let attempt = 0; attempt < 6; attempt++) {
      try {
        const { transaction } = await this.call("beginTransaction", { options: { readWrite: previous ? { retryTransaction: previous } : {} } });
        previous = transaction;
        const got = await this.call("batchGet", { documents: keys.map((k) => this.name(k)), transaction });
        const docs = Object.fromEntries(keys.map((k) => [k, null]));
        for (const r of got) {
          if (r.found) docs[r.found.name.split("/").pop()] = fromFields(r.found.fields || {});
        }
        const out = fn(docs);
        const writes = Object.entries(out.writes || {}).map(([k, v]) => ({ update: { name: this.name(k), fields: toFields(v) } }));
        if (writes.length) await this.call("commit", { writes, transaction });
        else await this.call("rollback", { transaction });
        return out.result;
      } catch (err) {
        if (!err.retry) throw err;
        last = err;
        await new Promise((r) => setTimeout(r, 50 * 2 ** attempt * (0.5 + Math.random())));
      }
    }
    throw last;
  }
}

function toFields(doc) {
  return Object.fromEntries(Object.entries(doc).map(([k, v]) => {
    // expireAt is a timestamp so a Firestore TTL policy can delete old documents.
    if (k === "expireAt") return [k, { timestampValue: new Date(v * 1000).toISOString() }];
    return [k, typeof v === "string" ? { stringValue: v } : { integerValue: String(Math.round(v)) }];
  }));
}
function fromFields(fields) {
  return Object.fromEntries(Object.entries(fields).map(([k, v]) => {
    if (v.timestampValue !== undefined) return [k, Math.round(Date.parse(v.timestampValue) / 1000)];
    return [k, v.stringValue !== undefined ? v.stringValue : Number(v.integerValue ?? v.doubleValue ?? 0)];
  }));
}

function makeStore(cfg) {
  if (cfg.store === "memory") return new MemoryStore();
  if (cfg.store === "firestore") return new FirestoreStore(cfg.firestoreProject);
  return new FileStore(cfg.storeDir);
}

module.exports = { MemoryStore, FileStore, FirestoreStore, makeStore };
