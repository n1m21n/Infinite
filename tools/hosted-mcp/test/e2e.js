// A real MCP client against a running server: node test/e2e.js [url]. E2E_KEY is an API key of that server.
const assert = require("assert");
const { Client, StreamableHTTPClientTransport } = require("@modelcontextprotocol/client");

const URL_ = process.argv[2] || "http://localhost:8080";
const KEY = process.env.E2E_KEY;

const AUDIO = `infinite-patch 1
node 1 Notes Random Note Generator
end
node 2 Synths Wavetable
end
node 3 Utility Audio Out
end
note 2 0 1
aud 3 0 2
`;
const PICTURE = `infinite-patch 1
node 1 Source Shape
end
node 2 Utility Output
end
cable 2 0 1
`;
const oneNode = (category, type, lines = "") => `infinite-patch 1\nnode 1 ${category} ${type}\n${lines}end\nnode 2 Utility Output\nend\ncable 2 0 1\n`;
const esc = (s) => s.replace(/\\/g, "\\\\").replace(/\n/g, "\\n");

let failures = 0;
async function test(name, fn) {
  const t = Date.now();
  try {
    await fn();
    console.log(`ok    ${name} (${Date.now() - t} ms)`);
  } catch (err) {
    failures++;
    console.log(`FAIL  ${name}: ${err.message}`);
  }
}

async function connect(mode, key = KEY) {
  const client = new Client({ name: "infinite-e2e", version: "1" }, mode ? { versionNegotiation: { mode } } : {});
  await client.connect(new StreamableHTTPClientTransport(new URL(`${URL_}/mcp`), { requestInit: { headers: { authorization: `Bearer ${key}` } } }));
  return client;
}

const words = (res) => res.content.filter((c) => c.type === "text").map((c) => c.text).join("\n");
const json = (res) => JSON.parse(res.content[0].text);

async function main() {
  let client;
  const call = (name, args = {}) => client.callTool({ name, arguments: args }, { timeout: 200000 });
  const good = async (name, args) => {
    const res = await call(name, args);
    assert(!res.isError, words(res).slice(0, 600));
    return res;
  };
  const refused = async (name, args, pattern) => {
    const res = await call(name, args);
    assert(res.isError, `was accepted: ${words(res).slice(0, 300)}`);
    assert.match(words(res), pattern);
    return words(res);
  };
  const fetched = async (url) => {
    const r = await fetch(url);
    assert.strictEqual(r.status, 200, `${url} -> ${r.status}`);
    return Buffer.from(await r.arrayBuffer());
  };

  await test("connects as a 2025-era client", async () => {
    const old = await connect(null);
    assert((await old.listTools()).tools.length >= 12);
    const res = await old.callTool({ name: "infinite_describe_nodes", arguments: { node_type: "Shape" } });
    assert.match(words(res), /Shape/);
    await old.close();
  });
  await test("connects with protocol 2026-07-28", async () => {
    client = await connect({ pin: "2026-07-28" });
    assert.strictEqual(client.getNegotiatedProtocolVersion(), "2026-07-28");
    const { tools } = await client.listTools();
    console.log(`      tools: ${tools.map((t) => t.name).join(" ")}`);
    assert(client.getInstructions().includes("infinite-patch 1"));
  });

  await test("lists and describes node types", async () => {
    const all = words(await good("infinite_describe_nodes"));
    assert(all.includes("Wavetable") && !all.includes('"Sampler"') && !all.includes('"OSC Send"'));
  });
  await test("validates and explains a patch", async () => {
    assert.match(words(await good("infinite_validate_patch", { patch_text: AUDIO })), /Wavetable/);
    await refused("infinite_validate_patch", { patch_text: AUDIO.replace("note 2 0 1", "note 9 0 1") }, /not valid|problems/);
  });
  await test("renders a sound, with working download links", async () => {
    const res = await good("infinite_render_sound", { patch_text: AUDIO, duration: 3 });
    const out = json(res);
    const mp3 = await fetched(out.download["sound.mp3"]);
    assert(mp3[0] === 0xff && (mp3[1] & 0xe0) === 0xe0, "an MP3 frame");
    assert(mp3.length > 60000 && mp3.length < 90000, `3 s at 192 kbps is about 72 KB, got ${mp3.length}`);
    assert.strictEqual((await fetched(out.download["patch.inf"])).toString(), AUDIO);
    assert(words(res).includes("node 2 Synths Wavetable"), "the patch is in the reply");
    assert(JSON.stringify(res).length < 150000);
    const tampered = out.download["sound.mp3"].replace(/files\/(.)/, (_, c) => `files/${c === "a" ? "b" : "a"}`);
    assert.strictEqual((await fetch(tampered)).status, 404);
  });
  await test("renders a picture with a preview", async () => {
    const res = await good("infinite_render_picture", { patch_text: PICTURE, width: 640, height: 360 });
    const image = res.content.find((c) => c.type === "image");
    assert(image && image.mimeType === "image/png", words(res).slice(0, 300));
    const png = await fetched(json(res).download["picture.png"]);
    assert.strictEqual(png.readUInt32BE(16), 640);
    assert(JSON.stringify(res).length < 150000, `reply is ${JSON.stringify(res).length} chars`);
  });

  for (const [tool, type] of [["infinite_synthesize_field_synth", "Field Synth"], ["infinite_synthesize_field_notes", "Field Notes"],
    ["infinite_process_field_effect", "Field Effect"], ["infinite_render_sketch3d", "Sketch 3D"],
    ["infinite_render_field_primitive", "Field Primitive"], ["infinite_render_field_modifier", "Field Modifier"],
    ["infinite_render_field_pixel", "FieldPixel"]]) {
    await test(`${tool} runs the node's own default code`, async () => {
      const d = json(await good("infinite_describe_nodes", { node_type: type }));
      const code = d.params.find((p) => p.line === "s code").default;
      const res = await good(tool, { code: code.replace(/\\n/g, "\n") });
      assert(json(res).download["patch.inf"]);
    });
  }
  await test("the other reused tools answer", async () => {
    await good("infinite_node_effects", { node_type: "gaussianblur" });
    assert.match(words(await good("infinite_render_video")), /installed app/);
    await refused("infinite_render_sound", { patch_text: AUDIO, duration: 600 }, /between/);
    await refused("infinite_render_picture", { patch_text: PICTURE, width: 8000, height: 8000 }, /between/);
  });

  // Hostile patches, through the front door.
  const hostile = (name, patch, pattern, tool = "infinite_render_picture") => test(`refuses ${name}`, async () => {
    const msg = await refused(tool, { patch_text: patch }, pattern);
    assert(!/root:x:|SERVER_SECRET/.test(msg));
  });
  await hostile("reading a host file", oneNode("Source", "Image Source", "s path /etc/passwd\n"), /not available/);
  await hostile("a path on an allowed node", PICTURE.replace("node 2 Utility Output\n", "node 2 Utility Output\ns exportImagePath /etc/x.png\n"), /left empty/);
  await hostile("an address in a text value", oneNode("Source", "Shape", "s note http://example.com/a\n"), /path or address/);
  await hostile("network out (OSC)", oneNode("Utility", "OSC Send"), /network/);
  await hostile("a plugin", oneNode("AudioEffects", "Plugin", "s plugin_id /usr/lib/evil.so\n"), /never loaded/);
  await hostile("code that builds nodes", oneNode("Utility", "Field Graph"), /builds other nodes/);
  await hostile("a lied-about category", oneNode("Source", "OSC Send"), /network/);
  await hostile("an unknown node", oneNode("Source", "Shell Exec"), /unknown node/);
  await hostile("an unknown line kind", PICTURE + "blob abc AAAA\n", /not accepted/);
  await hostile("control characters", PICTURE.replace("node 1", "node\v1"), /control characters/);
  await hostile("too many nodes", "infinite-patch 1\n" + Array.from({ length: 100 }, (_, i) => `node ${i + 1} Source Shape\nend\n`).join(""), /too many nodes/);
  await hostile("an oversized patch", PICTURE + `# ${"x".repeat(120000)}\n`, /too large/);
  await hostile("an 8K canvas set inside the patch", oneNode("Source", "Shape", "f width 7680\n"), /2048/);

  await test("stops a GPU program that never ends", async () => {
    const shader = "void mainImage(out vec4 c, in vec2 p){ float x = 0.; for(int i=0;i<60000;i++) for(int j=0;j<60000;j++) for(int k=0;k<60000;k++) x += sin(x + float(i+j+k) + p.x + iTime); c = vec4(x); }";
    const msg = await refused("infinite_render_picture", { patch_text: oneNode("Source", "Shadertoy", `s stImage ${esc(shader)}\n`) }, /./);
    console.log(`      said: ${msg.slice(0, 260).replace(/\s+/g, " ")}`);
  });
  await test("stops a script that never ends", async () => {
    const msg = await refused("infinite_render_sketch3d", { code: "function draw(t) { while (true) {} box(1); }" }, /./);
    console.log(`      said: ${msg.slice(0, 260).replace(/\s+/g, " ")}`);
  });
  await test("survives a script that eats memory", async () => {
    const res = await call("infinite_render_sketch3d", { code: "function draw(t) { let a = []; while (true) a.push(new Array(100000).fill(1)); }" });
    console.log(`      said: ${words(res).slice(0, 260).replace(/\s+/g, " ")}`);
    assert(res.isError);
  });
  await test("still works after all that", async () => {
    await good("infinite_render_picture", { patch_text: PICTURE });
  });

  // The HTTP front door itself.
  const raw = (headers, body = "{}") => fetch(`${URL_}/mcp`, { method: "POST", headers: { "content-type": "application/json", accept: "application/json, text/event-stream", ...headers }, body });
  await test("401 without or with a wrong key", async () => {
    assert.strictEqual((await raw({})).status, 401);
    assert.strictEqual((await raw({ authorization: "Bearer nope" })).status, 401);
  });
  await test("403 for a web page of another site", async () => {
    assert.strictEqual((await raw({ authorization: `Bearer ${KEY}`, origin: "https://evil.example" })).status, 403);
  });
  await test("413 for an oversized request", async () => {
    assert.strictEqual((await raw({ authorization: `Bearer ${KEY}` }, "x".repeat(600000))).status, 413);
  });
  await test("no way up the file tree from the download route", async () => {
    for (const p of ["/files/../../etc/passwd", "/files/x/patch.inf", "/files/%2e%2e%2f/sound.mp3"]) assert.notStrictEqual((await fetch(URL_ + p)).status, 200);
  });

  await client?.close();
  console.log(failures ? `\n${failures} FAILED` : "\nall passed");
  process.exit(failures ? 1 : 0);
}

main().catch((err) => { console.error(err); process.exit(1); });
