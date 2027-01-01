// Infinite over MCP Streamable HTTP. One endpoint (/mcp), no sessions, so any instance can answer any
// request and the service can scale to zero. The official SDK speaks both the 2026-07-28 protocol and
// the 2025 ones.
const http = require("http");
const fs = require("fs");
const path = require("path");
const { createMcpHandler, McpServer, fromJsonSchema } = require("@modelcontextprotocol/server");
const { toNodeHandler } = require("@modelcontextprotocol/node");
const config = require("./config");
const { makeSigner } = require("./sign");
const { makeStore } = require("./store");
const { makeArtifacts } = require("./artifacts");
const { Limits, LimitError, USED_UP } = require("./limits");
const { makeAuth } = require("./auth");
const { Engine } = require("./engine");
const { loadCatalogue } = require("./policy");
const { makeTools } = require("./tools");
const { CREDIT_LINE } = require("./stdio-templates");

const VERSION = require("../package.json").version;

const instructions = (cfg) =>
  "Infinite (by Naman Soni) is a node-based audiovisual engine; this hosted server renders short sounds and still pictures. " +
  "To make or change a patch: infinite_describe_nodes for node types and parameters, write the .inf text, infinite_validate_patch, then render. " +
  "Patch format: first line 'infinite-patch 1'; 'node <n> <category> <type name>' then 'id <word>', 'f|i|b|s <key> <value>' lines, 'end'; " +
  "wires read destination first: 'cable <dst> <slot> <src>' for images, 'aud' for audio, 'note' for notes, 'geo' for 3D. " +
  "Pictures need a Utility Output node; sounds need a Utility Audio Out node. " +
  `Limits: ${cfg.max.soundSeconds} s of sound, ${cfg.max.pictureSide} px pictures, ${cfg.quota.rendersPerDay} renders a day; no video, no heavy 3D, no files, plugins or devices (use the installed app for those). ` +
  "Always give the user the download links and the .inf patch. Credit: " + CREDIT_LINE + ".";

function build(cfg) {
  const signer = makeSigner(cfg.secret);
  const limits = new Limits(makeStore(cfg), cfg);
  const artifacts = makeArtifacts(cfg);
  const engine = new Engine(cfg);
  const layers = engine.probe();
  const catalogue = loadCatalogue();
  const tools = makeTools({ cfg, engine, limits, artifacts, signer, catalogue });
  const auth = makeAuth(cfg, signer, limits);
  const privacy = fs.readFileSync(path.join(__dirname, "../PRIVACY.md"), "utf-8");

  const schemas = new Map(tools.defs.map((d) => [d.name, fromJsonSchema(d.inputSchema)]));
  const mcp = createMcpHandler((ctx) => {
    const server = new McpServer({ name: "infinite-hosted", version: VERSION }, { instructions: instructions(cfg) });
    for (const d of tools.defs) {
      server.registerTool(d.name, {
        description: d.description,
        inputSchema: schemas.get(d.name),
        annotations: { readOnlyHint: !!d.readOnly, destructiveHint: false, openWorldHint: false },
      }, (args) => tools.call(d.name, args || {}, ctx.authInfo.clientId));
    }
    return server;
  }, { onerror: (err) => console.error(`mcp: ${err.message}`), maxRequestBodySize: cfg.max.requestBytes });
  const node = toNodeHandler(mcp);

  const plain = (res, status, body, type = "text/plain; charset=utf-8", headers = {}) => {
    res.writeHead(status, { "content-type": type, "x-content-type-options": "nosniff", ...headers });
    res.end(body);
  };

  // Counts what this reply sends, then settles the reservation made for the request.
  function meter(res, done) {
    const started = Date.now();
    let sent = 600; // status line and headers
    for (const name of ["write", "end"]) {
      const real = res[name].bind(res);
      res[name] = (chunk, ...rest) => {
        if (chunk && typeof chunk !== "function") sent += Buffer.byteLength(chunk);
        return real(chunk, ...rest);
      };
    }
    res.once("close", () => {
      // A download's body was counted before it was sent.
      done(sent - (res.prepaid || 0), (Date.now() - started) / 1000).catch((err) => console.error(`meter: ${err.message}`));
    });
  }

  // Over a limit: say so in the form the caller can show. An MCP tool call gets it as the tool's reply.
  async function refuse(req, res, url, status, message) {
    let call = null;
    if (req.method === "POST" && url.pathname === "/mcp") {
      try {
        let text = "";
        for await (const c of req) if ((text += c).length > cfg.max.requestBytes) break;
        call = JSON.parse(text);
      } catch {}
    }
    if (call && call.id !== undefined) {
      const reply = call.method === "tools/call"
        ? { result: { content: [{ type: "text", text: message }], isError: true, resultType: "complete" } }
        : { error: { code: -32000, message } };
      return plain(res, 200, JSON.stringify({ jsonrpc: "2.0", id: call.id, ...reply }), "application/json");
    }
    plain(res, status, message, undefined, { connection: "close" });
  }

  async function download(res, url) {
    const m = /^\/files\/([^/]+)\/(sound\.mp3|picture\.png|patch\.inf)$/.exec(url.pathname);
    const t = m && signer.open("file", m[1]);
    if (!t || (m[2] !== "patch.inf" && m[2] !== t.n)) return plain(res, 404, "not found, or the link has expired");
    const stored = await artifacts.get(t.id);
    if (!stored) return plain(res, 404, "not found, or the link has expired");
    const data = m[2] === "patch.inf" ? stored.patch : stored.result;
    if (!(await limits.takeBytes(data.length))) return plain(res, 429, USED_UP);
    res.prepaid = data.length;
    const type = { "sound.mp3": "audio/mpeg", "picture.png": "image/png", "patch.inf": "text/plain; charset=utf-8" }[m[2]];
    plain(res, 200, data, type, { "content-length": data.length, "content-disposition": `attachment; filename="${m[2]}"`, "cache-control": "private, max-age=3600" });
  }

  const server = http.createServer(async (req, res) => {
    try {
      const url = new URL(req.url, "http://x");
      if (req.method === "GET" && url.pathname === "/health") return plain(res, 200, "ok");
      let done;
      try {
        done = await limits.admit();
      } catch (err) {
        if (err instanceof LimitError) return await refuse(req, res, url, 429, err.message);
        console.error(`limits unavailable: ${err.message}`);
        return await refuse(req, res, url, 503, "The hosted server cannot check its free limit just now, so it is not taking requests. Try again later.");
      }
      meter(res, done);
      // A browser page on another site may not talk to this server.
      const origin = req.headers.origin;
      if (origin && origin !== cfg.baseUrl && !cfg.allowedOrigins.includes(origin)) return plain(res, 403, "origin not allowed");
      if (Number(req.headers["content-length"] || 0) > cfg.max.requestBytes) return plain(res, 413, "request too large", undefined, { connection: "close" });

      if (req.method === "GET" && url.pathname === "/privacy") return plain(res, 200, privacy);
      if (req.method === "GET" && url.pathname.startsWith("/files/")) return await download(res, url);
      if (await auth.route(req, res, url)) return;
      if (url.pathname !== "/mcp") return plain(res, 404, "not found");
      const who = auth.identify(req);
      if (!who) return auth.challenge(res);
      req.auth = { token: "", clientId: who.person, scopes: [] };
      await node(req, res);
    } catch (err) {
      console.error(`request failed: ${err.stack || err}`);
      if (!res.headersSent) plain(res, 500, "internal error");
      else res.end();
    }
  });
  server.requestTimeout = 180000;
  server.headersTimeout = 20000;
  server.maxConnections = 200;
  return { server, layers, mcp };
}

if (require.main === module) {
  const cfg = config.load();
  config.check(cfg);
  const { server, layers } = build(cfg);
  server.listen(cfg.port, "0.0.0.0", () => console.log(`infinite hosted mcp on :${cfg.port}, auth=${cfg.authMode}, store=${cfg.store}, sandbox seccomp=${layers.seccomp} landlock=${layers.landlock}`));
  // Cloud Run sends SIGTERM and gives ten seconds.
  process.on("SIGTERM", () => { server.close(); setTimeout(() => process.exit(0), 9000).unref(); });
}

module.exports = { build };
