const test = require("node:test");
const assert = require("node:assert");
const { checkPatch, PolicyError, DENIED } = require("../src/policy");

const cfg = { max: { patchBytes: 10000, nodes: 3, codeBytes: 50 } };
const catalogue = { category: (t) => ({ Shape: "Source", Output: "Utility" })[t] };
const patch = (lines) => `infinite-patch 1\nnode 1 Source Shape\n${lines}end\nnode 2 Utility Output\nend\ncable 2 0 1\n`;
const check = (p) => checkPatch(p, cfg, catalogue);
const refused = (p, why) => assert.throws(() => check(p), (e) => e instanceof PolicyError && why.test(e.message));

test("a plain patch passes unchanged", () => assert.strictEqual(check(patch("")), patch("")));
test("screen-only lines are blanked and line numbers kept", () => {
  assert.strictEqual(check(patch("") + "viewport 1 1 320 260\n"), patch("") + "\n");
});
test("paths and addresses are refused", () => {
  for (const v of ["s path /etc/passwd\n", "s folder x\n", "s name ../a\n", "s name C:\\x\n", "s name https://x\n", 's doc {"path":"a.png"}\n'])
    refused(patch(v), /left empty|path|address/);
});
test("code may begin with a slash", () => check(patch("s code // a\n")));
test("unknown nodes, lines and wrong categories are refused", () => {
  refused(patch("").replace("Source Shape", "Source Nothing"), /unknown node/);
  refused(patch("").replace("Source Shape", "Utility Shape"), /unknown node/);
  refused(patch("") + "clip 1\n", /not accepted/);
  refused("node 1 Source Shape\nend\n", /first line/);
  refused(patch("").replace("node 1", "node\f1"), /control characters/);
});
test("every denied node type is refused with its reason", () => {
  for (const type of Object.values(DENIED).flat()) refused(patch("").replace("Source Shape", `Source ${type}`), /not available/);
});
test("sizes are capped", () => {
  refused(patch("f width 4000\n"), /2048/);
  refused(patch(`s code ${"x".repeat(60)}\n`), /too much code/);
  refused(patch("") + "node 3 Source Shape\nend\nnode 4 Source Shape\nend\n", /too many nodes/);
});
