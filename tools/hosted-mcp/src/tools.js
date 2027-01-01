// The tools the hosted server offers, and what each one runs.
const stdio = require("./stdio-templates");
const { checkPatch, PolicyError } = require("./policy");
const { LimitError } = require("./limits");
const { JobError } = require("./engine");
const { preview } = require("./png");

const APP = "https://infinitedevices.org";
const TOO_HEAVY = {
  time: "it ran past the time limit",
  memory: "it needed more memory than a hosted render gets",
  disk: "it tried to write more data than a hosted render may",
};

const fromStdio = (name) => {
  const t = stdio.TOOLS.find((x) => x.name === name);
  if (!t) throw new Error(`the stdio package has no tool ${name}`);
  const schema = JSON.parse(JSON.stringify(t.inputSchema));
  for (const k of ["out_wav", "out_png", "patch_path", "out_mp4"]) delete schema.properties[k];
  schema.required = (schema.required || []).filter((k) => schema.properties[k]);
  return { name: t.name, description: t.description, inputSchema: schema };
};

function definitions(cfg) {
  const patchProp = { type: "string", description: "the whole .inf patch as text, starting with 'infinite-patch 1'" };
  const sound = { type: "number", description: `seconds, 0.1 to ${cfg.max.soundSeconds} (default 3)` };
  const side = (d) => ({ type: "number", description: `pixels, 16 to ${cfg.max.pictureSide} (default ${d})` });

  const field = (name, extra = {}) => {
    const t = fromStdio(name);
    t.description = t.description.replace(/\bWAV\b/g, "MP3");
    Object.assign(t.inputSchema.properties, extra);
    return t;
  };

  return [
    { name: "infinite_describe_nodes", readOnly: true,
      description: "List the node types a hosted patch may use, or give one type's inputs, outputs and parameters. Read this before writing a patch.",
      inputSchema: { type: "object", properties: { node_type: { type: "string", description: "e.g. 'Wavetable' or 'Shape'; leave out to list all types" } } } },
    { name: "infinite_validate_patch", readOnly: true,
      description: "Check a new or edited .inf patch with the engine and show the graph it builds (every node, changed parameter and wire), or the errors with line numbers. To edit a patch, change its text and run this again.",
      inputSchema: { type: "object", properties: { patch_text: patchProp }, required: ["patch_text"] } },
    { name: "infinite_render_sound",
      description: "Render a patch's sound to an MP3 file (192 kbps stereo). Returns measured loudness and peaks, a download link for the MP3, and the .inf patch file. The installed app gives lossless WAV.",
      inputSchema: { type: "object", properties: { patch_text: patchProp, duration: sound }, required: ["patch_text"] } },
    { name: "infinite_render_picture",
      description: "Render one still picture from a patch that has an Output node. Returns a small preview, a download link for the PNG, and the .inf patch file.",
      inputSchema: { type: "object", properties: { patch_text: patchProp,
        time: { type: "number", description: `second of the patch's time to show, 0 to ${cfg.max.pictureTime} (default 0; later seconds render every frame before them, so they take longer)` },
        width: side("the patch's own"), height: side("the patch's own") }, required: ["patch_text"] } },
    field("infinite_synthesize_field_synth", { duration: sound }),
    field("infinite_synthesize_field_notes", { duration: sound }),
    field("infinite_process_field_effect", { duration: sound }),
    field("infinite_render_sketch3d", { width: side(720), height: side(720) }),
    field("infinite_render_field_primitive"),
    field("infinite_render_field_modifier"),
    field("infinite_render_field_pixel"),
    { ...fromStdio("infinite_node_effects"), readOnly: true },
    { name: "infinite_render_video", readOnly: true,
      description: "Video is not rendered by the hosted server. Call this to get the way to do it with the installed Infinite app.",
      inputSchema: { type: "object", properties: {} } },
  ];
}

class InputError extends Error {}

function number(value, def, lo, hi, what) {
  if (value === undefined || value === null) return def;
  const n = Number(value);
  if (!Number.isFinite(n) || n < lo || n > hi) throw new InputError(`${what} must be between ${lo} and ${hi} on the hosted server. The installed app has no such limit: ${APP}`);
  return n;
}

// What a render is likely to send when downloaded, checked against what is left of the month.
const PICTURE_BYTES = 1500000;
const soundBytes = (seconds) => Math.min(30, Math.max(0.1, Number(seconds) || 3)) * 24000 + 50000;

const text = (s) => ({ type: "text", text: s });
const reply = (obj, extra = [], isError = false) => ({ content: [text(JSON.stringify(obj, null, 2)), ...extra], ...(isError ? { isError: true } : {}) });
const fail = (message, detail) => reply({ status: "error", error: message, ...detail }, [], true);

function makeTools({ cfg, engine, limits, artifacts, signer, catalogue }) {
  const defs = definitions(cfg);

  // The engine's own messages, without the server's folder names in them.
  const issues = (status, dir) =>
    (status?.errors || []).concat(status?.warnings || []).slice(0, 20)
      .map((i) => ({ code: i.code, message: String(i.message).split(dir + "/").join(""), line: i.line, node: i.node, hint: i.hint }));

  async function runEngine(patch, args, outputs) {
    let dir;
    const res = await engine.run((d) => {
      dir = d;
      return { files: { "patch.inf": patch }, args: args(d), outputs };
    });
    res.dir = dir;
    // Size of the work only: no patch, no names, no person.
    console.log(`job ${args(dir)[0].slice(2)} ms=${res.ms} peak_mb=${Math.round(res.peakRss / 1048576)} ${res.killed || (res.status?.ok ? "ok" : "failed")}`);
    if (res.killed) throw new JobError(`This is too heavy for the hosted server: ${TOO_HEAVY[res.killed]}. Render it with the installed Infinite app instead: ${APP}`, res.killed);
    if (!res.status) throw new JobError("The engine stopped without an answer. The patch may be too heavy or hit an engine bug.", "crash");
    return res;
  }

  const links = (id, names) =>
    Object.fromEntries(names.map((n) => [n, `${cfg.baseUrl}/files/${signer.seal("file", { id, n }, cfg.linkSeconds)}/${n}`]));

  // Downloads are the smallest free allowance, so sound leaves as MP3: about an eighth of the WAV.
  async function encode(wav) {
    const res = await engine.run((d) => ({ program: cfg.engine.encoder, files: { "in.wav": wav },
      args: ["--quiet", "-b", "192", "-q", "2", `${d}/in.wav`, `${d}/out.mp3`], outputs: ["out.mp3"] }));
    const mp3 = res.outputs["out.mp3"];
    if (res.code !== 0 || !mp3) throw new Error(`the MP3 encoder failed (${res.killed || res.code}): ${res.stderr.slice(-300)}`);
    return mp3;
  }

  async function renderSound(patch, original, args) {
    const duration = number(args.duration, 3, 0.1, cfg.max.soundSeconds, "duration");
    const res = await runEngine(patch, (d) => ["--audio-summary", `${d}/patch.inf`, `${d}/out.json`, "--wav", `${d}/out.wav`, "--duration", String(duration), "--timeout", String(cfg.engine.timeoutSec)], ["out.wav", "out.json"]);
    const wav = res.outputs["out.wav"];
    if (!res.status.ok || !wav) return fail("the patch did not render", { problems: issues(res.status, res.dir) });
    let summary = null;
    try { summary = JSON.parse(res.outputs["out.json"].toString("utf-8")); delete summary.spectrum; delete summary.loudness_per_second; } catch {}
    const mp3 = await encode(wav);
    const id = await artifacts.put(original, mp3);
    return { id, file: "sound.mp3", info: { seconds: duration, format: "MP3 192 kbps", bytes: mp3.length, measured: summary?.audio_summary || summary, warnings: issues(res.status, res.dir) } };
  }

  async function renderPicture(patch, original, args) {
    // The engine renders every frame up to the asked second, on a software GPU, so a still starts at 0.
    const time = number(args.time, 0, 0, cfg.max.pictureTime, "time");
    const w = number(args.width, 0, 16, cfg.max.pictureSide, "width");
    const h = number(args.height, 0, 16, cfg.max.pictureSide, "height");
    if (!!w !== !!h) throw new InputError("give both width and height, or neither");
    const size = w ? ["--size", `${Math.round(w)}x${Math.round(h)}`] : [];
    const res = await runEngine(patch, (d) => ["--frame", `${d}/patch.inf`, String(time), `${d}/out.png`, ...size, "--timeout", String(cfg.engine.timeoutSec)], ["out.png"]);
    const png = res.outputs["out.png"];
    if (!res.status.ok || !png) return fail("the patch did not render", { problems: issues(res.status, res.dir) });
    const small = preview(png);
    const id = await artifacts.put(original, png);
    const stats = res.status.frame_stats?.[0];
    if (stats) delete stats.luma_histogram;
    return { id, file: "picture.png", preview: small, info: { time, size: res.status.size, bytes: png.length, measured: stats, warnings: issues(res.status, res.dir) } };
  }

  // Wraps a render: limits, then the work, then the reply with links and the patch file.
  async function render(person, patch, outBytes, work) {
    const clean = checkPatch(patch, cfg, catalogue);
    const hold = await limits.reserve(person, "render", 1, outBytes);
    let refund = false;
    try {
      const out = await work(clean);
      if (out.content) return out; // an engine error reply
      const url = links(out.id, [out.file, "patch.inf"]);
      const extra = [text(`patch.inf (keep this to edit or to open in the Infinite app):\n${patch}`)];
      if (out.preview) extra.push({ type: "image", data: out.preview.toString("base64"), mimeType: "image/png" });
      return reply({ status: "success", download: url, links_expire_in_hours: Math.round(cfg.linkSeconds / 3600), ...out.info, ...(await hold.left()), attribution: stdio.ATTRIBUTION }, extra);
    } catch (err) {
      refund = err instanceof InputError || (err instanceof JobError && err.kind === "busy");
      throw err;
    } finally {
      await hold.settle(refund);
    }
  }

  async function call(name, args, person) {
    try {
      if (name === "infinite_render_video")
        return reply({ status: "not_hosted", message: `Video is left to the installed app. Install Infinite from ${APP}, save the patch as patch.inf, then run: Infinite --render patch.inf out.mp4 --duration 10 (or use the infinite-engine MCP server: npx -y infinite-engine init).` });
      if (name === "infinite_node_effects") {
        try { return reply(stdio.nodeEffects(args.node_type)); } catch (err) { throw new InputError(err.message); }
      }
      if (name === "infinite_describe_nodes") return reply(catalogue.describe(args.node_type));
      if (name === "infinite_validate_patch") {
        const clean = checkPatch(args.patch_text, cfg, catalogue);
        const hold = await limits.reserve(person, "check", 2);
        try {
          const v = await runEngine(clean, (d) => ["--validate", `${d}/patch.inf`], []);
          if (!v.status.ok) return fail("the patch is not valid", { problems: issues(v.status, v.dir) });
          const e = await runEngine(clean, (d) => ["--explain", `${d}/patch.inf`], []);
          const graph = e.stdout.trim().split("\n").slice(0, -1).join("\n").split(e.dir + "/").join("").slice(0, 20000);
          return reply({ status: "valid", warnings: issues(v.status, v.dir), attribution: stdio.ATTRIBUTION }, [text(graph)]);
        } finally {
          await hold.settle();
        }
      }
      if (name === "infinite_render_sound") return await render(person, args.patch_text, soundBytes(args.duration), (clean) => renderSound(clean, args.patch_text, args));
      if (name === "infinite_render_picture") return await render(person, args.patch_text, PICTURE_BYTES, (clean) => renderPicture(clean, args.patch_text, args));

      if (!defs.some((d) => d.name === name)) return fail(`unknown tool: ${name}`);
      // The field tools: the patch comes from the stdio package's own template.
      const isSound = /synthesize|field_effect/.test(name);
      const patch = stdio.patchFor(name, {
        ...args,
        code: String(args.code ?? ""),
        topology: number(args.topology, 0, 0, 2, "topology") | 0,
        width: Math.round(number(args.width, 720, 16, cfg.max.pictureSide, "width")),
        height: Math.round(number(args.height, 720, 16, cfg.max.pictureSide, "height")),
        duration: undefined,
      });
      return await render(person, patch, isSound ? soundBytes(args.duration) : PICTURE_BYTES, (clean) => (isSound ? renderSound(clean, patch, args) : renderPicture(clean, patch, {})));
    } catch (err) {
      if (err instanceof PolicyError || err instanceof LimitError || err instanceof InputError || err instanceof JobError) return fail(err.message);
      console.error(`tool ${name} failed: ${err.stack || err}`);
      return fail("the server could not finish this; try again");
    }
  }

  return { defs, call };
}

module.exports = { makeTools, definitions };
