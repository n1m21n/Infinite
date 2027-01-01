// Renders until refused: node test/quota.js <url>. Prints one line per call.
const { Client, StreamableHTTPClientTransport } = require("@modelcontextprotocol/client");
const PATCH = "infinite-patch 1\nnode 1 Source Shape\nend\nnode 2 Utility Output\nend\ncable 2 0 1\n";
(async () => {
  const client = new Client({ name: "quota", version: "1" });
  await client.connect(new StreamableHTTPClientTransport(new URL(`${process.argv[2]}/mcp`), { requestInit: { headers: { authorization: `Bearer ${process.env.E2E_KEY}` } } }));
  for (let i = 1; i <= Number(process.argv[3] || 3); i++) {
    const res = await client.callTool({ name: "infinite_render_picture", arguments: { patch_text: PATCH, width: 64, height: 64 } });
    console.log(res.isError ? `refused: ${JSON.parse(res.content[0].text).error}` : "rendered");
  }
  await client.close();
})().catch((err) => { console.error(err.message); process.exit(1); });
