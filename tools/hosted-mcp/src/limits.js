// The daily limit per person and the monthly stop. Everything is checked and taken BEFORE work
// starts: a request or job reserves its worst case and hands back what it did not use, so concurrent
// ones cannot overshoot, and a crash leaves the month over-counted rather than under. When the
// counts cannot be read or written, the store's error goes up and the caller is refused.
const DAY = 24 * 3600;

// Google's billing month and daily quotas turn over at midnight US Pacific time, so ours do too.
const pacificDate = new Intl.DateTimeFormat("en-CA", { timeZone: "America/Los_Angeles", year: "numeric", month: "2-digit", day: "2-digit" });
const period = (now) => {
  const day = pacificDate.format(now);
  return { day, month: day.slice(0, 7) };
};

const USED_UP = "The free limit for this month is used up. It starts again on the 1st. The Infinite app renders the same patch with no limit: https://infinitedevices.org";
const DAY_FULL = "The hosted server has reached today's free limit. It starts again at midnight US Pacific time. The Infinite app has no limit: https://infinitedevices.org";

const monthDoc = (docs, key, now) => docs[key] || { seconds: 0, renders: 0, bytes: 0, requests: 0, expireAt: Math.floor(now / 1000) + 62 * DAY };

class LimitError extends Error {}

class Limits {
  constructor(store, cfg, clock = Date.now) {
    this.store = store;
    this.q = cfg.quota;
    this.timeoutSec = cfg.engine.timeoutSec;
    this.clock = clock;
    this.closed = null;       // { key, message }: refused from memory, without asking the store again
    this.startupOwed = cfg.quota.startupSeconds;
  }

  // Every request passes here first, whatever it is: each one costs compute, a request and reply bytes.
  // Returns done(bytes sent, seconds taken), which gives back the part of the reservation not used.
  async admit() {
    const now = this.clock();
    const { day, month } = period(now);
    if (this.closed && (this.closed.key === day || this.closed.key === month)) throw new LimitError(this.closed.message);
    const mk = `m_${month}`;
    const dk = `d_${day}`;
    const q = this.q;
    const startup = this.startupOwed;
    this.startupOwed = 0;
    let refused;
    try {
      refused = await this.store.transact([mk, dk], (docs) => {
        const m = monthDoc(docs, mk, now);
        const d = docs[dk] || { requests: 0, expireAt: Math.floor(now / 1000) + 3 * DAY };
        const seconds = q.requestSeconds + startup;
        if ((m.requests || 0) >= q.monthRequests || m.seconds + seconds > q.monthSeconds || (m.bytes || 0) + q.replyBytes > q.monthBytes)
          return { result: { key: month, message: USED_UP } };
        if (d.requests >= q.dayRequests) return { result: { key: day, message: DAY_FULL } };
        m.requests = (m.requests || 0) + 1;
        m.seconds += seconds;
        m.bytes = (m.bytes || 0) + q.replyBytes;
        d.requests += 1;
        return { writes: { [mk]: m, [dk]: d }, result: null };
      });
    } catch (err) {
      this.startupOwed = startup;
      throw err;
    }
    if (refused) {
      this.closed = refused;
      this.startupOwed = startup;
      throw new LimitError(refused.message);
    }
    return async (bytes, seconds) => {
      await this.store.transact([mk], (docs) => {
        const m = docs[mk];
        if (!m) return { result: null };
        m.bytes = Math.max(0, m.bytes - q.replyBytes + Math.ceil(bytes));
        m.seconds += Math.max(0, Math.ceil(seconds - q.requestSeconds));
        return { writes: { [mk]: m }, result: null };
      });
    };
  }

  // kind: "render" or "check". runs: how many engine runs the call may make.
  async reserve(person, kind, runs = 1, outBytes = 0) {
    const now = this.clock();
    const { day, month } = period(now);
    const pk = `p_${day}_${person}`;
    const mk = `m_${month}`;
    const hold = Math.ceil(this.timeoutSec * runs + this.q.overheadSeconds);
    const dayMax = kind === "render" ? this.q.rendersPerDay : this.q.checksPerDay;
    const field = kind === "render" ? "renders" : "checks";
    const took = await this.store.transact([pk, mk], (docs) => {
      const p = docs[pk] || { renders: 0, checks: 0, expireAt: Math.floor(now / 1000) + 3 * DAY };
      const m = monthDoc(docs, mk, now);
      if ((p[field] || 0) >= dayMax)
        return { result: `You have used today's ${dayMax} hosted ${field}. The count resets at midnight US Pacific time. The Infinite app has no limit: https://infinitedevices.org` };
      // A render whose file could no longer be downloaded is not started.
      if (m.seconds + hold > this.q.monthSeconds || (m.bytes || 0) + outBytes > this.q.monthBytes || (kind === "render" && m.renders >= this.q.monthRenders))
        return { result: USED_UP };
      p[field] = (p[field] || 0) + 1;
      m.seconds += hold;
      if (kind === "render") m.renders += 1;
      return { writes: { [pk]: p, [mk]: m }, result: null };
    });
    if (took) throw new LimitError(took);
    const started = now;
    let settled = false;
    return {
      left: async () => this.left(person),
      // refund = true when the caller's request never reached the engine (bad input).
      settle: async (refund = false) => {
        if (settled) return;
        settled = true;
        const used = refund ? 0 : Math.ceil((this.clock() - started) / 1000 + this.q.overheadSeconds);
        await this.store.transact([pk, mk], (docs) => {
          const p = docs[pk];
          const m = docs[mk];
          const writes = {};
          if (m) {
            m.seconds = Math.max(0, m.seconds - hold + used);
            if (refund && kind === "render") m.renders = Math.max(0, m.renders - 1);
            writes[mk] = m;
          }
          if (refund && p) {
            p[field] = Math.max(0, p[field] - 1);
            writes[pk] = p;
          }
          return { writes, result: null };
        });
      },
    };
  }

  // Bytes of a download about to be sent, counted every time it is sent. False = over.
  async takeBytes(n) {
    const now = this.clock();
    const mk = `m_${period(now).month}`;
    return this.store.transact([mk], (docs) => {
      const m = monthDoc(docs, mk, now);
      if ((m.bytes || 0) + n > this.q.monthBytes) return { result: false };
      m.bytes = (m.bytes || 0) + n;
      return { writes: { [mk]: m }, result: true };
    });
  }

  async left(person) {
    const { day } = period(this.clock());
    const pk = `p_${day}_${person}`;
    return this.store.transact([pk], (docs) => ({
      result: { renders_left_today: Math.max(0, this.q.rendersPerDay - (docs[pk]?.renders || 0)) },
    }));
  }

  // True the first time a one-time value is seen (authorization codes).
  async once(key, ttlSec) {
    const now = Math.floor(this.clock() / 1000);
    return this.store.transact([`o_${key}`], (docs) =>
      docs[`o_${key}`] ? { result: false } : { writes: { [`o_${key}`]: { used: 1, expireAt: now + ttlSec } }, result: true });
  }
}

module.exports = { Limits, LimitError, USED_UP };
