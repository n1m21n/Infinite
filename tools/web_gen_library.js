// Renders the website library's generated samples through the wasm build: PER takes for every part, written to
// website/samples/data.json as recipes (style, part, seed, bars, scale) that the page renders on play; listed in website/samples/data.json (old lib- items are replaced).
// usage, from build-wasm/: node ../tools/web_gen_library.js infinite_gen_wasm.js ../website/samples
const fs = require('fs'), path = require('path');

const factory = require(path.resolve(process.argv[2]));
const site = path.resolve(process.argv[3]);
const PER = parseInt(process.argv[4] || process.env.PER || '8', 10); // takes per part: default 8 (15 parts x 8 = 120 recipes per round)
const PARTS = { synths: 1, keys: 9, piano: 18, leads: 10, strings: 16, winds: 17, pads: 2, plucks: 3, textures: 11, bass: 6, drums: 5, kicks: 12, snares: 13, hats: 14, toms: 15, percussion: 4, fx: 7, foley: 8 };
const KEYLESS = new Set(['drums', 'percussion', 'kicks', 'snares', 'hats', 'toms', 'fx', 'foley']);
const SHORT = new Set(['kicks', 'snares', 'hats', 'toms']);
factory().then(M => {
  const nStyles = M._gen_style_count(), nScales = M._gen_scale_count();
  const dataPath = path.join(site, 'data.json'), data = JSON.parse(fs.readFileSync(dataPath));
  data.samples = data.samples.filter(x => !x.id.startsWith('lib-'));
  const batch = parseInt(process.argv[5] || process.env.BATCH || Math.floor(Date.now() / (1000 * 3600 * 6)), 10);
  let made = 0;
  Object.keys(PARTS).forEach((name, pi) => {
    for (let n = 0; n < PER; n++) {
      const bars0 = nm => SHORT.has(nm) ? 1 : 2;
      const style = (pi * 7 + n * 11 + batch * 3) % nStyles, seed = 1000 + (batch % 1000) * 997 + pi * 37 + n * 101;
      const scale = KEYLESS.has(name) ? -1 : (pi * 3 + n * 5 + batch * 2) % nScales;
      let frames = M._gen_run(style, PARTS[name], seed, bars0(name), -1, scale);
      if (!frames) { console.log('FAIL', name, n); continue; }
      const pcm = new Float32Array(M.HEAPF32.buffer, M._gen_pcm(), frames * 2);
      const id = `lib-${name}-${n + 1}`, bars = SHORT.has(name) ? 1 : 2;
      const peaks = []; let mx = 0;
      for (let b = 0; b < 120; b++) { let pk = 0; for (let j = Math.floor(b * frames / 120); j < Math.floor((b + 1) * frames / 120); j++) pk = Math.max(pk, Math.abs(pcm[j * 2]), Math.abs(pcm[j * 2 + 1])); peaks.push(pk); mx = Math.max(mx, pk); }
      const label = M.UTF8ToString(M._gen_label()), comma = label.indexOf(', ');
      data.samples.push({ id, name: name + (comma < 0 ? '' : label.slice(comma)), kind: 'A', tags: ['audio'], nodes: null, family: null, peaks: peaks.map(p => Math.round(p / (mx || 1) * 1000) / 1000),
        audio: null, video: null, poster: null, download: null, patch: null, curated: false, library: null,
        recipe: { s: style, p: PARTS[name], seed, b: bars, sc: scale }, // rendered in the browser on play or download: same engine, same loop, no file to host
        part: name, style: M.UTF8ToString(M._gen_style_id(style)), key: comma < 0 ? '' : label.slice(comma + 2), bpm: Math.round(M._gen_bpm()) });
      made++;
    }
  });
  fs.writeFileSync(dataPath, JSON.stringify(data));
  console.log('LIB_DONE', made);
});
