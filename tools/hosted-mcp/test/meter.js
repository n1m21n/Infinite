// Repeat downloads of one link until the month's data is used, then the MCP replies too.
// The server under test runs with MONTHLY_OUT_MB=2.
const assert = require("assert");
const { Client, StreamableHTTPClientTransport } = require("@modelcontextprotocol/client");

const PATCH = "infinite-patch 1\nnode 1 Notes Random Note Generator\nend\nnode 2 Synths Wavetable\nend\nnode 3 Utility Audio Out\nend\nnote 2 0 1\naud 3 0 2\n";

(async () => {
  const client = new Client({ name: "meter", version: "1" }, { versionNegotiation: { mode: { pin: "2026-07-28" } } });
  await client.connect(new StreamableHTTPClientTransport(new URL(`${process.argv[2]}/mcp`), { requestInit: { headers: { authorization: `Bearer ${process.env.E2E_KEY}` } } }));
  const render = () => client.callTool({ name: "infinite_render_sound", arguments: { patch_text: PATCH, duration: 5 } }, { timeout: 60000 });
  const link = JSON.parse((await render()).content[0].text).download["sound.mp3"];
  let served = 0;
  let last;
  while (served < 40 && (last = await fetch(link)).status === 200) { await last.arrayBuffer(); served++; }
  assert.strictEqual(last.status, 429);
  assert.match(await last.text(), /free limit for this month is used up/);
  assert(served > 5 && served < 25, `served ${served} copies of about 120 KB under a 2 MB month`);
  console.log(`ok    the same link was served ${served} times, then refused`);
  const res = await render();
  assert(res.isError);
  assert.match(res.content[0].text, /free limit for this month is used up/);
  console.log("ok    a tool call says in plain words that the month is used up");
  await client.close();
})().catch((err) => { console.error(`FAIL  ${err.stack}`); process.exit(1); });
