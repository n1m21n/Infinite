// What a stranger's patch may contain, checked before the engine sees it.
//
// This is the second wall. The first is the operating system sandbox (jail/jail.c), which holds even
// if something here is wrong. The job here is to turn "it silently did nothing inside the sandbox"
// into a clear refusal, and to keep heavy work out. Everything is an allow list: a node type, line
// kind or file path this file does not know is refused.
const fs = require("fs");

const APP = "https://infinitedevices.org";

class PolicyError extends Error {}

// Node types that are not offered, by the reason given to the caller.
const DENIED = {
  "it reads a file, and a hosted patch has no files": [
    "Image Source", "Slideshow", "Video", "VMPC", "Model 3D", "HDRI", "Resynthesize", "Resynthesize 3D",
    "Audio File", "Palette", "MIDI File", "Sampler", "Generate Samples", "Slicer", "PaulStretch", "Molder",
    "Grain Molder", "Granular", "Looper", "Partials", "MPC", "Drum Sequencer", "Convolution Reverb",
  ],
  "it needs a device, and a server has none": [
    "Video In", "Audio In", "MIDI CC", "MIDI Trigger", "MIDI Notes", "MIDI Out", "Keyboard", "Brain Source",
    "Hand Track", "Face Track", "Pose Track", "Projection",
  ],
  "it talks to the network or to other programs": ["Syphon In", "Syphon Out", "NDI In", "NDI Out", "OSC Receive", "OSC Send"],
  "plugins are never loaded on the server": ["Plugin"],
  "it builds other nodes from code, which the server does not allow": ["Field Graph"],
  "it is heavy 3D": ["Smoke", "Liquid", "Sand"],
};
const WHY = new Map(Object.entries(DENIED).flatMap(([why, types]) => types.map((t) => [t, why])));

// Lines the server checks and passes on.
const GRAPH_TAGS = new Set(["infinite-patch", "rev", "blendfix", "node", "uid", "id", "pos", "flags", "f", "i", "b", "c", "s", "end",
  "cable", "geo", "aud", "note", "mod", "pal", "expr", "exprcurve", "glob", "transport"]);
// Lines the app writes about its own screen. They do not change a render, so the engine never gets them.
const SCREEN_TAGS = new Set(["viewport", "arrange", "arrangeimportsync", "perfui", "perfname", "perfcolor", "perf",
  "perftarget", "perfmidi", "hostparam", "marker", "check", "studio", "fieldpage", "sessionmeta", "trackgroup"]);

// Text parameters that hold code or words, where a leading slash is ordinary.
const CODE_KEYS = /^(code|text|formula|expression|label|svg|stImage|stBuf[A-D]|stCommon|stKnobNames|rules|axiom)$/;
const PATH_KEYS = /path|file|dir|folder|url|plugin|device|host|port/i;

const PARAM_LINE = /^[fibcs]$/;

function checkValue(key, raw, node, line) {
  const refuse = (what) => {
    throw new PolicyError(`line ${line}: '${key}' of ${node} ${what}. The hosted server has no files, devices or network. Use the installed app for that: ${APP}`);
  };
  if (PATH_KEYS.test(key) && raw !== "") refuse("must be left empty");
  if (CODE_KEYS.test(key)) return;
  const v = raw.replace(/\\\\/g, "\\").trim();
  if (/^(\/|~|\.{1,2}[\/\\]|[A-Za-z]:[\/\\]|\\)/.test(v) || v.includes("://")) refuse("looks like a file path or address");
  if (/"[^"]*(path|file|url)[^"]*"\s*:\s*"[^"]/i.test(v)) refuse("holds a file path");
}

// Returns the patch the engine is given: the same lines, minus the screen-only ones (left blank, so
// line numbers in engine messages still match the caller's text).
function checkPatch(patch, cfg, catalogue) {
  if (typeof patch !== "string" || !patch.trim()) throw new PolicyError("patch_text is empty");
  if (Buffer.byteLength(patch) > cfg.max.patchBytes)
    throw new PolicyError(`the patch is too large for the hosted server (limit ${Math.round(cfg.max.patchBytes / 1024)} KB)`);
  // The engine splits words on every kind of white space; refusing the odd ones keeps both readers agreeing.
  if (/[\x00-\x08\x0B\x0C\x0E-\x1F\x7F]|\r(?!\n)/.test(patch)) throw new PolicyError("the patch holds control characters");

  const lines = patch.split("\n").map((l) => l.replace(/\r$/, ""));
  if (!/^infinite-patch 1\s*$/.test(lines[0])) throw new PolicyError("the first line must be 'infinite-patch 1'");

  let nodes = 0;
  let node = null;
  let codeBytes = 0;
  const out = lines.map((full, index) => {
    const n = index + 1;
    const line = full.replace(/^[ \t]+/, "");
    if (line === "" || line.startsWith("#") || index === 0) return full;
    const tag = /^[^ \t]*/.exec(line)[0];
    if (SCREEN_TAGS.has(tag)) return "";
    if (!GRAPH_TAGS.has(tag))
      throw new PolicyError(`line ${n}: '${tag.slice(0, 30)}' lines are not accepted on the hosted server (timeline clips and painted pixels stay in the installed app: ${APP})`);

    if (tag === "node") {
      const m = /^node[ \t]+\d{1,9}[ \t]+([A-Za-z0-9]+)[ \t]+(.*?)[ \t]*$/.exec(line);
      if (!m) throw new PolicyError(`line ${n}: a node line is 'node <number> <category> <type name>'`);
      const [, category, type] = m;
      node = type.slice(0, 60);
      if (++nodes > cfg.max.nodes) throw new PolicyError(`too many nodes for the hosted server (limit ${cfg.max.nodes})`);
      const why = WHY.get(type);
      if (why) throw new PolicyError(`line ${n}: the node '${type}' is not available on the hosted server: ${why}. The installed app runs it: ${APP}`);
      if (catalogue.category(type) !== category)
        throw new PolicyError(`line ${n}: unknown node '${category} ${node}'. Call infinite_describe_nodes for the list.`);
    } else if (PARAM_LINE.test(tag)) {
      const m = /^[fibcs][ \t]+([^ \t]+)[ \t]?(.*)$/.exec(line);
      if (!m) return full;
      const [, key, value] = m;
      if (tag === "s") {
        checkValue(key, value, node || "a node", n);
        if (CODE_KEYS.test(key) || value.length > 200) codeBytes += Buffer.byteLength(value);
        if (codeBytes > cfg.max.codeBytes)
          throw new PolicyError(`too much code for the hosted server (limit ${Math.round(cfg.max.codeBytes / 1024)} KB)`);
      } else if ((key === "width" || key === "height") && Number(value) > 2048) {
        throw new PolicyError(`line ${n}: ${key} ${value.slice(0, 12)} is above the hosted limit of 2048 pixels`);
      } else if (key === "supersample" && Number(value) > 2) {
        throw new PolicyError(`line ${n}: supersample above 2 is heavy 3D, which stays in the installed app: ${APP}`);
      }
    }
    return full;
  });
  return out.join("\n");
}

// The engine's own node list (written into the image by 'Infinite --describe --json').
function loadCatalogue(file = process.env.NODES_JSON || "/opt/infinite/nodes.json") {
  const types = JSON.parse(fs.readFileSync(file, "utf-8")).types.filter((t) => !WHY.has(t.type));
  const byName = new Map(types.map((t) => [t.type, t]));
  return {
    category: (type) => byName.get(type)?.category,
    describe(type) {
      if (!type) {
        const by = {};
        for (const t of types) (by[t.category] ||= []).push(t.type);
        return { categories: by, how: "a patch line is 'node <number> <category> <type name>'" };
      }
      const t = byName.get(type);
      if (!t) return { error: WHY.has(type) ? `'${type}' is not available on the hosted server: ${WHY.get(type)}` : `no node type '${String(type).slice(0, 60)}'` };
      const { category, params, inputs, outputs, help } = t;
      return { type: t.type, category, help, inputs, outputs, params: params.map(({ key, tag, default: def }) => ({ line: `${tag} ${key}`, default: def })) };
    },
  };
}

module.exports = { checkPatch, loadCatalogue, PolicyError, DENIED };
