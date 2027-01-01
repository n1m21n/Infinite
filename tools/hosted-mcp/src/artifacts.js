// One stored object per render: the patch and the result together, so a render is one storage write.
// Layout: 4 bytes patch length, patch, result. Deleted after a day (a bucket lifecycle rule for GCS,
// a sweep for local files).
const fs = require("fs");
const path = require("path");
const crypto = require("crypto");
const { accessToken } = require("./gcp");

const pack = (patch, result) => {
  const p = Buffer.from(patch, "utf-8");
  const head = Buffer.alloc(4);
  head.writeUInt32BE(p.length);
  return Buffer.concat([head, p, result]);
};
const unpack = (buf) => {
  const n = buf.readUInt32BE(0);
  return { patch: buf.subarray(4, 4 + n), result: buf.subarray(4 + n) };
};
const ID = /^[a-f0-9]{32}$/;

class LocalArtifacts {
  constructor(dir, ttlSec) {
    this.dir = dir;
    this.ttl = ttlSec;
    fs.mkdirSync(dir, { recursive: true, mode: 0o700 });
  }
  async put(patch, result) {
    this.sweep();
    const id = crypto.randomBytes(16).toString("hex");
    fs.writeFileSync(path.join(this.dir, id), pack(patch, result), { mode: 0o600 });
    return id;
  }
  async get(id) {
    if (!ID.test(id)) return null;
    try { return unpack(fs.readFileSync(path.join(this.dir, id))); } catch { return null; }
  }
  sweep() {
    for (const f of fs.readdirSync(this.dir)) {
      const p = path.join(this.dir, f);
      try { if (Date.now() - fs.statSync(p).mtimeMs > this.ttl * 1000) fs.unlinkSync(p); } catch {}
    }
  }
}

class GcsArtifacts {
  constructor(bucket) { this.bucket = encodeURIComponent(bucket); }
  async put(patch, result) {
    const id = crypto.randomBytes(16).toString("hex");
    const res = await fetch(`https://storage.googleapis.com/upload/storage/v1/b/${this.bucket}/o?uploadType=media&name=${id}`, {
      method: "POST",
      headers: { authorization: `Bearer ${await accessToken()}`, "content-type": "application/octet-stream" },
      body: pack(patch, result),
      signal: AbortSignal.timeout(20000),
    });
    if (!res.ok) throw new Error(`storage upload: ${res.status}`);
    return id;
  }
  async get(id) {
    if (!ID.test(id)) return null;
    const res = await fetch(`https://storage.googleapis.com/storage/v1/b/${this.bucket}/o/${id}?alt=media`, {
      headers: { authorization: `Bearer ${await accessToken()}` },
      signal: AbortSignal.timeout(20000),
    });
    if (res.status === 404) return null;
    if (!res.ok) throw new Error(`storage download: ${res.status}`);
    return unpack(Buffer.from(await res.arrayBuffer()));
  }
}

const makeArtifacts = (cfg) =>
  cfg.artifacts === "gcs" ? new GcsArtifacts(cfg.gcsBucket) : new LocalArtifacts(cfg.artifactsDir, cfg.linkSeconds);

module.exports = { makeArtifacts, LocalArtifacts, GcsArtifacts };
