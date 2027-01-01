// Ten sounds and ten pictures through the real server, timed by the client; peak memory comes from
// the server's job log. Usage: node test/bench.js <url>   (E2E_KEY set, then `docker logs`).
const { Client, StreamableHTTPClientTransport } = require("@modelcontextprotocol/client");

const sound = (synth, fx, seconds, extra = "") => {
  const fxNodes = fx.map((f, i) => `node ${4 + i} AudioEffects ${f}\nend\n`).join("");
  const chain = fx.map((_, i) => `aud ${4 + i} 0 ${i ? 3 + i : 2}\n`).join("");
  return [`infinite-patch 1\nnode 1 Notes Random Note Generator\nend\nnode 2 Synths ${synth}\n${extra}end\nnode 3 Utility Audio Out\nend\n${fxNodes}note 2 0 1\n${chain}aud 3 0 ${fx.length ? 3 + fx.length : 2}\n`, seconds];
};
const image = (nodes, cables, size, time) => [`infinite-patch 1\n${nodes.map(([c, t], i) => `node ${i + 1} ${c} ${t}\nend\n`).join("")}${cables}`, size, time];
const chain = (types, size = 720, time) => {
  const all = [...types, ["Utility", "Output"]];
  return image(all, all.slice(1).map((_, i) => `cable ${i + 2} 0 ${i + 1}\n`).join(""), size, time);
};
const solid = (geo, size = 720) => image([["3D", geo], ["3D", "Render 3D"], ["Utility", "Output"]], "geo 2 0 1\ncable 3 0 2\n", size);

const SOUNDS = {
  "wavetable, 3 s": sound("Wavetable", [], 3),
  "analog + filter, 5 s": sound("Analog", ["Audio Filter"], 5),
  "FM + delay, 5 s": sound("FM", ["Delay"], 5),
  "string + reverb, 10 s": sound("String", ["Reverb"], 10),
  "piano, 10 s": sound("Piano", [], 10),
  "wind + chorus + reverb, 10 s": sound("Wind", ["Chorus", "Reverb"], 10),
  "field synth, 10 s": sound("Field Synth", [], 10),
  "metallic + saturator, 15 s": sound("Metallic", ["Saturator"], 15),
  "wavetable + 4 effects, 30 s": sound("Wavetable", ["Drive", "Chorus", "Delay", "Reverb"], 30),
  "oscillator + reverb, 30 s": sound("Oscillator", ["Reverb"], 30),
};
const PICTURES = {
  "shape 720": chain([["Source", "Shape"]]),
  "noise + blur + bloom 720": chain([["Source", "Noise"], ["Effects", "gaussianblur"], ["Effects", "bloom"]]),
  "noise + blur at second 1": chain([["Source", "Noise"], ["Effects", "gaussianblur"]], 720, 1),
  "texture + kaleidoscope 1280": chain([["Source", "Texture"], ["Effects", "kaleidoscope"]], 1280),
  "shadertoy 1280": chain([["Source", "Shadertoy"]], 1280),
  "field pixel 1280": chain([["Source", "FieldPixel"]], 1280),
  "reaction diffusion at second 2": chain([["Compositing", "Reaction Diffusion"]], 720, 2),
  "3D sphere 720": solid("Sphere"),
  "3D torus knot 1280": solid("Torus Knot", 1280),
  "3D terrain 720": solid("Terrain"),
};

(async () => {
  const client = new Client({ name: "bench", version: "1" });
  await client.connect(new StreamableHTTPClientTransport(new URL(`${process.argv[2]}/mcp`), { requestInit: { headers: { authorization: `Bearer ${process.env.E2E_KEY}` } } }));
  const run = async (kind, name, tool, args) => {
    const t = performance.now();
    const res = await client.callTool({ name: tool, arguments: args }, { timeout: 200000 });
    const ms = Math.round(performance.now() - t);
    const out = JSON.parse(res.content[0].text);
    for (const url of Object.values(out.download || {}).slice(0, 1)) await (await fetch(url)).arrayBuffer();
    const note = res.isError ? `FAILED ${out.error} ${JSON.stringify(out.problems || "").slice(0, 200)}` : `${Math.round(out.bytes / 1024)} KB`;
    console.log(`RESULT\t${kind}\t${name}\t${ms}\t${note}`);
  };
  for (const [name, [patch, duration]] of Object.entries(SOUNDS)) await run("sound", name, "infinite_render_sound", { patch_text: patch, duration });
  for (const [name, [patch, size, time]] of Object.entries(PICTURES))
    await run("picture", name, "infinite_render_picture", { patch_text: patch, width: size, height: size, ...(time === undefined ? {} : { time }) });
  await client.close();
})().catch((err) => { console.error(err.stack); process.exit(1); });
