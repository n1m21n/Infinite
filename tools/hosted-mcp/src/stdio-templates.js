// The stdio package (tools/npm/infinite-engine) builds a patch inside each of its field tools. To
// reuse those exact patches without changing the package, its process runner is swapped for one that
// only records what it was asked to run, and the patch it wrote is read back.
const fs = require("fs");
const path = require("path");

const dir = process.env.STDIO_PACKAGE_DIR || path.join(__dirname, "../../npm/infinite-engine");
const engine = require(path.join(dir, "lib/engine"));
let captured = null;
engine.findBinary = () => null;
engine.runCommand = (args) => {
  captured = fs.readFileSync(args[1], "utf-8");
  return { ok: true };
};
const server = require(path.join(dir, "lib/server"));
const effects = require(path.join(dir, "lib/effects"));

// Synchronous from call to read, so two requests cannot see each other's patch.
function patchFor(name, args) {
  captured = null;
  const out = server.handleToolCall(name, args);
  const tmp = out.patch_path || out.wav_path || out.frame_path;
  if (tmp) fs.rmSync(path.dirname(tmp), { recursive: true, force: true });
  if (!captured) throw new Error(`the stdio package built no patch for ${name}`);
  return captured;
}

module.exports = {
  patchFor,
  TOOLS: server.TOOLS,
  nodeEffects: effects.nodeEffects,
  ATTRIBUTION: engine.ATTRIBUTION,
  CREDIT_LINE: engine.CREDIT_LINE,
};
