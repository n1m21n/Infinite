// Who is calling. Three modes:
//   google  each person signs in with Google through this server's small OAuth server (what Claude's
//           custom connectors speak). A person is their Google account, stored only as a keyed hash.
//   keys    the owner hands out keys (private testing). A person is a key.
//   none    testing only. A person is an IP address.
// Nothing here is kept between requests except one-use code markers: client ids, codes and tokens
// are signed values, so any instance can read what another one issued.
const crypto = require("crypto");

const CLAUDE_CALLBACKS = ["https://claude.ai/api/mcp/auth_callback", "https://claude.com/api/mcp/auth_callback"];
const ACCESS_TTL = 3600;
const REFRESH_TTL = 30 * 24 * 3600;
const CLIENT_TTL = 365 * 24 * 3600;

function allowedRedirect(uri) {
  if (CLAUDE_CALLBACKS.includes(uri)) return true;
  try {
    const u = new URL(uri);
    return u.protocol === "http:" && ["localhost", "127.0.0.1", "[::1]"].includes(u.hostname) && !u.username && !u.hash;
  } catch {
    return false;
  }
}

const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);

function send(res, status, body, headers = {}) {
  const isText = typeof body === "string";
  res.writeHead(status, {
    "content-type": isText ? "text/html; charset=utf-8" : "application/json",
    "cache-control": "no-store",
    ...headers,
  });
  res.end(isText ? body : JSON.stringify(body));
}
const oauthError = (res, error, description, status = 400) => send(res, status, { error, error_description: description });
const page = (title, inner) =>
  `<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>${esc(title)}</title><body style="font:16px system-ui;max-width:32rem;margin:4rem auto;padding:0 1rem">${inner}</body>`;

async function readForm(req, max = 16 * 1024) {
  let size = 0;
  const chunks = [];
  for await (const c of req) {
    size += c.length;
    if (size > max) throw new Error("body too large");
    chunks.push(c);
  }
  const text = Buffer.concat(chunks).toString("utf-8");
  if (String(req.headers["content-type"]).includes("json")) return JSON.parse(text);
  return Object.fromEntries(new URLSearchParams(text));
}

function makeAuth(cfg, signer, limits) {
  const base = cfg.baseUrl;
  const resource = `${base}/mcp`;
  let idp = null;

  const discover = async () => {
    if (idp) return idp;
    const res = await fetch(`${cfg.oidc.issuer}/.well-known/openid-configuration`, { signal: AbortSignal.timeout(10000) });
    if (!res.ok) throw new Error(`sign-in provider: ${res.status}`);
    idp = await res.json();
    return idp;
  };

  // Returns { person } or null (the caller then answers 401).
  function identify(req) {
    const header = req.headers.authorization || "";
    const bearer = /^Bearer\s+(.+)$/i.exec(header)?.[1];
    if (cfg.authMode === "google") {
      const t = signer.open("access", bearer);
      return t && t.aud === resource ? { person: t.sub } : null;
    }
    if (cfg.authMode === "keys") {
      const given = bearer || req.headers["x-api-key"];
      if (typeof given !== "string") return null;
      const key = cfg.apiKeys.find((k) => signer.same(signer.mac("key", k), signer.mac("key", given)));
      return key ? { person: signer.person("key:" + key) } : null;
    }
    // The platform's front end appends the address it saw, so only the last one can be trusted.
    const forwarded = String(req.headers["x-forwarded-for"] || "").split(",").pop().trim();
    return { person: signer.person("ip:" + (forwarded || req.socket.remoteAddress)) };
  }

  function challenge(res) {
    const value = cfg.authMode === "google"
      ? `Bearer resource_metadata="${base}/.well-known/oauth-protected-resource/mcp"`
      : "Bearer";
    send(res, 401, { error: "unauthorized" }, { "www-authenticate": value });
  }

  const tokens = (sub, clientId) => ({
    access_token: signer.seal("access", { sub, aud: resource }, ACCESS_TTL),
    token_type: "Bearer",
    expires_in: ACCESS_TTL,
    refresh_token: signer.seal("refresh", { sub, cid: clientId, jti: crypto.randomBytes(9).toString("base64url") }, REFRESH_TTL),
  });

  // Handles the OAuth endpoints. Returns true when the request was one of them.
  async function route(req, res, url) {
    if (cfg.authMode !== "google") return false;
    const p = url.pathname;

    if (req.method === "GET" && (p === "/.well-known/oauth-protected-resource" || p === "/.well-known/oauth-protected-resource/mcp")) {
      send(res, 200, { resource, authorization_servers: [base], bearer_methods_supported: ["header"] });
      return true;
    }
    if (req.method === "GET" && (p === "/.well-known/oauth-authorization-server" || p === "/.well-known/openid-configuration")) {
      send(res, 200, {
        issuer: base,
        authorization_endpoint: `${base}/authorize`,
        token_endpoint: `${base}/token`,
        registration_endpoint: `${base}/register`,
        response_types_supported: ["code"],
        grant_types_supported: ["authorization_code", "refresh_token"],
        code_challenge_methods_supported: ["S256"],
        token_endpoint_auth_methods_supported: ["none"],
        authorization_response_iss_parameter_supported: true,
      });
      return true;
    }

    // Dynamic client registration (RFC 7591). The client id carries its redirect addresses, signed.
    if (p === "/register" && req.method === "POST") {
      const body = await readForm(req).catch(() => null);
      const uris = body?.redirect_uris;
      if (!Array.isArray(uris) || !uris.length || uris.length > 5 || !uris.every((u) => typeof u === "string" && u.length < 300 && allowedRedirect(u)))
        return oauthError(res, "invalid_redirect_uri", "only Claude's callback addresses and loopback addresses are accepted"), true;
      send(res, 201, {
        client_id: signer.seal("client", { uris, name: String(body.client_name || "").slice(0, 60) }, CLIENT_TTL),
        redirect_uris: uris,
        token_endpoint_auth_method: "none",
        grant_types: ["authorization_code", "refresh_token"],
        response_types: ["code"],
      });
      return true;
    }

    // Step 1: say who is asking and where the answer goes, and wait for a click.
    if (p === "/authorize" && req.method === "GET") {
      const q = Object.fromEntries(url.searchParams);
      const client = signer.open("client", q.client_id);
      if (!client || !client.uris.includes(q.redirect_uri) && !(client.uris.some((u) => sameLoopback(u, q.redirect_uri))))
        return send(res, 400, page("Cannot sign in", "<p>This sign-in link is not valid. Add the connector again.</p>")), true;
      if (q.response_type !== "code" || q.code_challenge_method !== "S256" || !/^[A-Za-z0-9_-]{43,128}$/.test(q.code_challenge || ""))
        return oauthError(res, "invalid_request", "authorization code with PKCE (S256) is required"), true;
      if (q.resource && q.resource.replace(/\/+$/, "") !== resource) return oauthError(res, "invalid_target", "unknown resource"), true;
      const nonce = crypto.randomBytes(18).toString("base64url");
      const ask = signer.seal("consent", { n: nonce, cid: q.client_id, ru: q.redirect_uri, st: q.state || "", cc: q.code_challenge }, 600);
      send(res, 200, page("Connect to Infinite",
        `<h1>Connect to Infinite</h1><p><b>${esc(client.name || "An app")}</b> wants to render sounds and pictures as you. The answer goes to <b>${esc(new URL(q.redirect_uri).host)}</b>.</p>` +
        `<p>You sign in with Google so the daily limit is per person. See the <a href="/privacy">privacy note</a>.</p>` +
        `<form method="post" action="/authorize"><input type="hidden" name="ask" value="${esc(ask)}"><button style="font:inherit;padding:.6rem 1.2rem">Continue with Google</button></form>`),
        { "set-cookie": `inf_consent=${nonce}; Path=/; HttpOnly; Secure; SameSite=Lax; Max-Age=600`, "x-frame-options": "DENY", "content-security-policy": "default-src 'none'; style-src 'unsafe-inline'; form-action 'self' https:; frame-ancestors 'none'" });
      return true;
    }

    // Step 2: the click. The cookie ties it to the browser that saw the page above.
    if (p === "/authorize" && req.method === "POST") {
      const form = await readForm(req).catch(() => ({}));
      const ask = signer.open("consent", form.ask);
      const cookie = /(?:^|;\s*)inf_consent=([A-Za-z0-9_-]+)/.exec(req.headers.cookie || "")?.[1];
      if (!ask || !cookie || !signer.same(cookie, ask.n))
        return send(res, 400, page("Cannot sign in", "<p>The sign-in page expired. Start again from Claude.</p>")), true;
      const to = new URL((await discover()).authorization_endpoint);
      to.search = new URLSearchParams({
        client_id: cfg.oidc.clientId,
        redirect_uri: `${base}/oauth/callback`,
        response_type: "code",
        scope: "openid",
        state: signer.seal("state", ask, 600),
      });
      res.writeHead(302, { location: to.href, "cache-control": "no-store" });
      res.end();
      return true;
    }

    // Step 3: back from Google. Read who it is, hand Claude a short one-use code.
    if (p === "/oauth/callback" && req.method === "GET") {
      const state = signer.open("state", url.searchParams.get("state"));
      const cookie = /(?:^|;\s*)inf_consent=([A-Za-z0-9_-]+)/.exec(req.headers.cookie || "")?.[1];
      const code = url.searchParams.get("code");
      if (!state || !cookie || !signer.same(cookie, state.n) || !code)
        return send(res, 400, page("Cannot sign in", "<p>Sign-in was cancelled or expired. Start again from Claude.</p>")), true;
      const doc = await discover();
      const r = await fetch(doc.token_endpoint, {
        method: "POST",
        headers: { "content-type": "application/x-www-form-urlencoded" },
        body: new URLSearchParams({ grant_type: "authorization_code", code, redirect_uri: `${base}/oauth/callback`, client_id: cfg.oidc.clientId, client_secret: cfg.oidc.clientSecret }),
        signal: AbortSignal.timeout(10000),
      });
      const j = r.ok ? await r.json() : null;
      // The id token came straight from the provider over TLS, so its claims are read without
      // checking the signature (OpenID Connect Core 3.1.3.7), but who it is for is checked.
      let claims = null;
      try { claims = JSON.parse(Buffer.from(j.id_token.split(".")[1], "base64url").toString("utf-8")); } catch {}
      if (!claims?.sub || claims.aud !== cfg.oidc.clientId || claims.iss.replace(/\/+$/, "").replace(/^https?:\/\//, "") !== cfg.oidc.issuer.replace(/^https?:\/\//, "") || claims.exp * 1000 < Date.now())
        return send(res, 400, page("Cannot sign in", "<p>Google did not confirm the sign-in. Try again.</p>")), true;
      const ours = signer.seal("code", {
        sub: signer.person("oidc:" + claims.sub), cid: state.cid, ru: state.ru, cc: state.cc,
        jti: crypto.randomBytes(16).toString("hex"),
      }, 60);
      const back = new URL(state.ru);
      back.searchParams.set("code", ours);
      back.searchParams.set("iss", base);
      if (state.st) back.searchParams.set("state", state.st);
      res.writeHead(302, { location: back.href, "cache-control": "no-store", "set-cookie": "inf_consent=; Path=/; Max-Age=0" });
      res.end();
      return true;
    }

    if (p === "/token" && req.method === "POST") {
      const f = await readForm(req).catch(() => ({}));
      if (f.grant_type === "authorization_code") {
        const c = signer.open("code", f.code);
        const challengeOf = crypto.createHash("sha256").update(String(f.code_verifier || "")).digest("base64url");
        if (!c || c.cid !== f.client_id || c.ru !== f.redirect_uri || !signer.same(challengeOf, c.cc))
          return oauthError(res, "invalid_grant", "code is invalid or expired"), true;
        if (!(await limits.once("code_" + c.jti, 120))) return oauthError(res, "invalid_grant", "code was already used"), true;
        send(res, 200, tokens(c.sub, c.cid));
        return true;
      }
      if (f.grant_type === "refresh_token") {
        const t = signer.open("refresh", f.refresh_token);
        if (!t || t.cid !== f.client_id) return oauthError(res, "invalid_grant", "refresh token is invalid or expired"), true;
        // Rotated, and each one works once.
        if (!(await limits.once("rt_" + t.jti, REFRESH_TTL))) return oauthError(res, "invalid_grant", "refresh token was already used"), true;
        send(res, 200, tokens(t.sub, t.cid));
        return true;
      }
      return oauthError(res, "unsupported_grant_type", "authorization_code or refresh_token"), true;
    }
    return false;
  }

  return { identify, challenge, route };
}

// RFC 8252: a loopback redirect may use any port.
function sameLoopback(registered, given) {
  try {
    const a = new URL(registered);
    const b = new URL(given);
    return allowedRedirect(given) && a.protocol === "http:" && b.protocol === "http:" && a.hostname === b.hostname && a.pathname === b.pathname && a.search === b.search;
  } catch {
    return false;
  }
}

module.exports = { makeAuth, allowedRedirect };
