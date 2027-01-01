// Signed, expiring values (tokens, file links) and one-way names for people.
const crypto = require("crypto");

const b64 = (buf) => Buffer.from(buf).toString("base64url");

function makeSigner(secret) {
  const mac = (purpose, data) => crypto.createHmac("sha256", secret).update(purpose + "\0" + data).digest("base64url");
  const same = (a, b) => a.length === b.length && crypto.timingSafeEqual(Buffer.from(a), Buffer.from(b));
  return {
    seal(purpose, value, ttlSec) {
      const body = b64(JSON.stringify({ ...value, exp: Math.floor(Date.now() / 1000) + ttlSec }));
      return `${body}.${mac(purpose, body)}`;
    },
    open(purpose, token) {
      if (typeof token !== "string") return null;
      const [body, sig, extra] = token.split(".");
      if (!body || !sig || extra !== undefined || !same(sig, mac(purpose, body))) return null;
      try {
        const v = JSON.parse(Buffer.from(body, "base64url").toString("utf-8"));
        return v.exp > Math.floor(Date.now() / 1000) ? v : null;
      } catch {
        return null;
      }
    },
    person: (who) => mac("person", who).slice(0, 22),
    same,
    mac,
  };
}

module.exports = { makeSigner };
