// The sign-in path with the real MCP client's own OAuth code. A stand-in for Google runs here, and
// this script plays the browser. Needs a server in google mode pointed at it (test/e2e.sh does that).
const assert = require("assert");
const http = require("http");
const { Client, StreamableHTTPClientTransport, UnauthorizedError } = require("@modelcontextprotocol/client");

const URL_ = process.argv[2] || "http://localhost:8080";
const IDP = "http://127.0.0.1:9911";
const REDIRECT = "http://localhost:9912/callback";

const idp = http.createServer((req, res) => {
  const url = new URL(req.url, IDP);
  const json = (o) => { res.writeHead(200, { "content-type": "application/json" }); res.end(JSON.stringify(o)); };
  if (url.pathname === "/.well-known/openid-configuration") return json({ authorization_endpoint: `${IDP}/auth`, token_endpoint: `${IDP}/token` });
  if (url.pathname === "/auth") {
    const back = new URL(url.searchParams.get("redirect_uri"));
    back.search = new URLSearchParams({ code: "google-code", state: url.searchParams.get("state") });
    res.writeHead(302, { location: back.href });
    return res.end();
  }
  const claims = { iss: IDP, aud: "test-client", sub: "person-1", exp: Math.floor(Date.now() / 1000) + 600 };
  json({ id_token: `x.${Buffer.from(JSON.stringify(claims)).toString("base64url")}.x` });
});

const saved = {};
const provider = {
  redirectUrl: REDIRECT,
  clientMetadata: { client_name: "infinite-e2e", redirect_uris: [REDIRECT], token_endpoint_auth_method: "none", grant_types: ["authorization_code", "refresh_token"], response_types: ["code"] },
  clientInformation: () => saved.client,
  saveClientInformation: (c) => { saved.client = c; },
  tokens: () => saved.tokens,
  saveTokens: (t) => { saved.tokens = t; },
  saveCodeVerifier: (v) => { saved.verifier = v; },
  codeVerifier: () => saved.verifier,
  redirectToAuthorization: (u) => { saved.authorize = u; },
};

// Follows the pages a person would see and returns the address Claude would receive.
async function browser(start) {
  const page = await fetch(start);
  assert.strictEqual(page.status, 200, await page.clone().text());
  const cookie = page.headers.get("set-cookie").split(";")[0];
  const ask = /name="ask" value="([^"]+)"/.exec(await page.text())[1];
  // Without the cookie the click must not work (someone else's link).
  const forged = await fetch(`${URL_}/authorize`, { method: "POST", redirect: "manual", headers: { "content-type": "application/x-www-form-urlencoded" }, body: new URLSearchParams({ ask }) });
  assert.strictEqual(forged.status, 400);
  const toGoogle = await fetch(`${URL_}/authorize`, { method: "POST", redirect: "manual", headers: { cookie, "content-type": "application/x-www-form-urlencoded" }, body: new URLSearchParams({ ask }) });
  assert.strictEqual(toGoogle.status, 302);
  const fromGoogle = await fetch(toGoogle.headers.get("location"), { redirect: "manual" });
  const toClaude = await fetch(fromGoogle.headers.get("location"), { redirect: "manual", headers: { cookie } });
  assert.strictEqual(toClaude.status, 302, await toClaude.clone().text());
  return new URL(toClaude.headers.get("location"));
}

(async () => {
  await new Promise((r) => idp.listen(9911, "127.0.0.1", r));
  const transport = () => new StreamableHTTPClientTransport(new URL(`${URL_}/mcp`), { authProvider: provider });
  const first = transport();
  await assert.rejects(new Client({ name: "e2e", version: "1" }).connect(first), UnauthorizedError);
  assert(saved.authorize, "the client was sent to sign in");
  console.log("ok    401 leads the client to discovery, registration and the sign-in page");
  const back = await browser(saved.authorize);
  await first.finishAuth(back.searchParams);
  assert(saved.tokens.access_token && saved.tokens.refresh_token);
  console.log("ok    sign-in returns tokens (consent cookie, PKCE, issuer checked)");

  const client = new Client({ name: "e2e", version: "1" });
  await client.connect(transport());
  assert((await client.listTools()).tools.length >= 12);
  console.log("ok    the signed-in client lists tools");
  await client.close();

  const token = (body) => fetch(`${URL_}/token`, { method: "POST", headers: { "content-type": "application/x-www-form-urlencoded" }, body: new URLSearchParams(body) });
  const again = await token({ grant_type: "authorization_code", code: back.searchParams.get("code"), redirect_uri: REDIRECT, client_id: saved.client.client_id, code_verifier: saved.verifier });
  assert.strictEqual(again.status, 400);
  console.log("ok    a code works once");
  const refresh = { grant_type: "refresh_token", refresh_token: saved.tokens.refresh_token, client_id: saved.client.client_id };
  assert.strictEqual((await token(refresh)).status, 200);
  assert.strictEqual((await token(refresh)).status, 400);
  console.log("ok    a refresh token works once");
  const evil = await fetch(`${URL_}/register`, { method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify({ redirect_uris: ["https://evil.example/cb"] }) });
  assert.strictEqual(evil.status, 400);
  console.log("ok    other callback addresses cannot register");
  idp.close();
  console.log("sign-in passed");
})().catch((err) => { console.error(`FAIL  ${err.stack}`); process.exit(1); });
