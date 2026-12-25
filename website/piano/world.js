/**
 * Nocturne world: a moonlit lakeside meadow with a concert grand piano on a
 * cantilevered dark-slate water plinth, procedural PBR materials, custom GLSL
 * planar-reflection water with note-reactive ripples, moonbeam atmosphere,
 * reeds, grass, fireflies and rain.
 *
 * Public surface (used by app.js):
 *   const world = new NocturneWorld(el, { onProgress, onReady, onImmersion });
 *   world.setMode('midnight' | 'sunset')
 *   world.getMode()
 *   world.pulseNote({ midi, velocity, register })
 *   world.setWeather({ rain, wind })
 *   world.lightning(intensity)
 *   world.onInteract(cb)
 *   world.setDive(on)
 *   world.toggleDive()
 */
import * as THREE from 'three';
import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js';
import { Water } from 'three/addons/objects/Water.js';

const ASSETS = new URL('../assets/nocturne/', import.meta.url).href;

const WORLD = 400;          // terrain edge, metres
const SEG = 256;            // terrain segments per side
const EYE = 1.65;           // eye height, metres
const LAKE = { x: 0, z: -48 };
const HOME = { x: 0, z: 7.4 };
const PIANO = { x: -0.45, z: -3.6, y: 0.28, yaw: -0.56, scale: 1.24 };
const PLINTH = { x: -0.45, z: -3.6, rx: 3.1, rz: 2.6, topY: 0.28 };
const WALK_LIMIT = 120;
const MIN_H = -4;
const WADE_MAX = 0.9;
const LAYER_DETAIL = 1;     // fine detail the lake does not need to mirror

// Stepping stones curving from the mossy shore to the piano plinth
const STONES = [
  { x: 0.55, z: 1.55, rx: 0.72, rz: 0.52, rot: 0.25, y: 0.17 },
  { x: 0.28, z: 0.62, rx: 0.64, rz: 0.48, rot: -0.18, y: 0.15 },
  { x: 0.02, z: -0.25, rx: 0.68, rz: 0.50, rot: 0.12, y: 0.16 },
  { x: -0.20, z: -1.10, rx: 0.74, rz: 0.54, rot: -0.10, y: 0.18 }
];

const UNDERWATER = {
  midnight: { fog: 0x072438, density: 0.072, ceiling: 0x10445e },
  sunset: { fog: 0x1b5666, density: 0.052, ceiling: 0x3b8e9f }
};

const MODES = {
  midnight: {
    sky: 'sky_midnight.jpg', sunUV: [0.5978, 0.4141],
    background: 0.22, env: 0.78, exposure: 1.02,
    light: 0xbdd4ff, lightPower: 1.55,
    hemiSky: 0x4569ad, hemiGround: 0x0a0f18, hemiPower: 0.48,
    rimColor: 0xa6c8ff, rimPower: 1.6,
    lampColor: 0xffb35c, lampPower: 10.5,
    fog: 0x071020, fogDensity: 0.0066,
    water: 0x030b16, waterDeep: 0x02050c, glint: 1.2,
    grassAmbient: [0.07, 0.13, 0.24],
    moonVisible: 1.0, starVisible: 1.0, beamOpacity: 0.055,
    mistColor: 0x1e3357, mistOpacity: 0.13,
    fireflies: 1.0, motes: 0.85
  },
  sunset: {
    sky: 'sky_sunset.jpg', sunUV: [0.6339, 0.4545],
    background: 1.05, env: 0.92, exposure: 0.96,
    light: 0xffaa70, lightPower: 3.1,
    hemiSky: 0xffb085, hemiGround: 0x271e2b, hemiPower: 0.75,
    rimColor: 0xffcfa0, rimPower: 1.5,
    lampColor: 0xffba68, lampPower: 6.5,
    fog: 0x726074, fogDensity: 0.0052,
    water: 0x15222d, waterDeep: 0x091119, glint: 0.95,
    grassAmbient: [0.46, 0.41, 0.49],
    moonVisible: 0.0, starVisible: 0.18, beamOpacity: 0.025,
    mistColor: 0xa68392, mistOpacity: 0.11,
    fireflies: 0.35, motes: 0.45
  }
};

/* ---------- terrain maths (shared by mesh, grass, scatter and camera) ---------- */

function hash(ix, iz) {
  let h = Math.imul(ix, 374761393) ^ Math.imul(iz, 668265263);
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  return ((h ^ (h >>> 16)) >>> 0) / 4294967295;
}
function vnoise(x, z) {
  const ix = Math.floor(x), iz = Math.floor(z);
  const fx = x - ix, fz = z - iz;
  const ux = fx * fx * (3 - 2 * fx), uz = fz * fz * (3 - 2 * fz);
  const a = hash(ix, iz), b = hash(ix + 1, iz), c = hash(ix, iz + 1), d = hash(ix + 1, iz + 1);
  return a + (b - a) * ux + (c - a) * uz + (a - b - c + d) * ux * uz;
}
function fbm(x, z, octaves = 4) {
  let s = 0, a = 0.5, f = 1;
  for (let i = 0; i < octaves; i++) { s += a * vnoise(x * f, z * f); f *= 2.03; a *= 0.5; }
  return s;
}
const smooth = (a, b, v) => { const t = Math.min(1, Math.max(0, (v - a) / (b - a))); return t * t * (3 - 2 * t); };
const lerp = (a, b, t) => a + (b - a) * t;

function groundHeight(x, z) {
  const dl = Math.hypot((x - LAKE.x) / 1.35, z - LAKE.z);
  const wobble = (fbm(x * 0.045 + 7, z * 0.045 + 3) - 0.5) * 10;
  const land = smooth(38 + wobble, 52 + wobble, dl);
  const meadow = 1 - smooth(18, 42, Math.hypot(x - HOME.x, z - 12));
  const rolling = 1.4 + (fbm(x * 0.018, z * 0.018) - 0.5) * 3.4 + (fbm(x * 0.09, z * 0.09, 2) - 0.5) * 0.4;
  const hills = smooth(70, 190, Math.hypot(x, z + 30)) * (6 + fbm(x * 0.008 + 20, z * 0.008) * 26);
  const h = lerp(rolling, 1.55, meadow * 0.7) + hills;
  return lerp(-3.2, h, land);
}

function mulberry(seed) {
  return () => {
    seed |= 0; seed = (seed + 0x6D2B79F5) | 0;
    let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

/* ---------- procedural PBR texture generator ---------- */

function makeCanvas(w, h) {
  const c = document.createElement('canvas');
  c.width = w; c.height = h;
  return [c, c.getContext('2d')];
}

function finalizeTex(canvas, srgb, rx = 1, ry = 1) {
  const t = new THREE.CanvasTexture(canvas);
  t.colorSpace = srgb ? THREE.SRGBColorSpace : THREE.NoColorSpace;
  t.wrapS = t.wrapT = THREE.RepeatWrapping;
  t.repeat.set(rx, ry);
  t.anisotropy = 4;
  return t;
}

function buildProceduralTextures() {
  const rnd = mulberry(4242);

  // 1. Ebony lacquer wood grain (subtle satin streaks + pore micro-bump)
  const [ebC, ebX] = makeCanvas(256, 256);
  const [ebB, ebBX] = makeCanvas(256, 256);
  const [ebR, ebRX] = makeCanvas(256, 256);
  ebX.fillStyle = '#0c0f15'; ebX.fillRect(0, 0, 256, 256);
  ebBX.fillStyle = '#808080'; ebBX.fillRect(0, 0, 256, 256);
  ebRX.fillStyle = '#242424'; ebRX.fillRect(0, 0, 256, 256);
  for (let y = 0; y < 256; y++) {
    const wave = Math.sin(y * 0.11) * 0.5 + Math.sin(y * 0.43 + 1.2) * 0.35 + (rnd() - 0.5) * 0.4;
    const tone = Math.round(11 + wave * 4);
    ebX.fillStyle = `rgb(${tone}, ${tone + 2}, ${tone + 6})`;
    ebX.fillRect(0, y, 256, 1);
    const bv = Math.round(128 + wave * 18);
    ebBX.fillStyle = `rgb(${bv},${bv},${bv})`;
    ebBX.fillRect(0, y, 256, 1);
    const rv = Math.round(30 + Math.abs(wave) * 20);
    ebRX.fillStyle = `rgb(${rv},${rv},${rv})`;
    ebRX.fillRect(0, y, 256, 1);
  }
  for (let i = 0; i < 1200; i++) {
    const x = rnd() * 256, y = rnd() * 256, len = 6 + rnd() * 22;
    ebBX.fillStyle = rnd() > 0.5 ? 'rgba(95,95,95,0.22)' : 'rgba(155,155,155,0.18)';
    ebBX.fillRect(x, y, len, 1);
  }

  // 2. Sitka spruce soundboard grain
  const [spC, spX] = makeCanvas(256, 256);
  const [spB, spBX] = makeCanvas(256, 256);
  spX.fillStyle = '#8d6436'; spX.fillRect(0, 0, 256, 256);
  spBX.fillStyle = '#808080'; spBX.fillRect(0, 0, 256, 256);
  for (let x = 0; x < 256; x++) {
    const g = Math.sin(x * 0.85) * 0.4 + Math.sin(x * 2.1 + 0.7) * 0.35 + (rnd() - 0.5) * 0.3;
    const r = Math.round(142 + g * 20), gr = Math.round(100 + g * 15), b = Math.round(52 + g * 9);
    spX.fillStyle = `rgb(${r},${gr},${b})`;
    spX.fillRect(x, 0, 1, 256);
    const bv = Math.round(128 + g * 28);
    spBX.fillStyle = `rgb(${bv},${bv},${bv})`;
    spBX.fillRect(x, 0, 1, 256);
  }

  // 3. Ivory key grain
  const [ivC, ivX] = makeCanvas(128, 128);
  const [ivB, ivBX] = makeCanvas(128, 128);
  ivX.fillStyle = '#efe9dc'; ivX.fillRect(0, 0, 128, 128);
  ivBX.fillStyle = '#808080'; ivBX.fillRect(0, 0, 128, 128);
  for (let x = 0; x < 128; x++) {
    const g = Math.sin(x * 0.42) * 0.5 + (rnd() - 0.5) * 0.45;
    const v = Math.round(236 + g * 6);
    ivX.fillStyle = `rgb(${v},${v - 5},${v - 16})`;
    ivX.fillRect(x, 0, 1, 128);
    const bv = Math.round(128 + g * 10);
    ivBX.fillStyle = `rgb(${bv},${bv},${bv})`;
    ivBX.fillRect(x, 0, 1, 128);
  }

  // 4. Antique hammered champagne-gold cast-iron harp
  const [hpC, hpX] = makeCanvas(256, 256);
  const [hpB, hpBX] = makeCanvas(256, 256);
  const [hpR, hpRX] = makeCanvas(256, 256);
  hpX.fillStyle = '#b48f48'; hpX.fillRect(0, 0, 256, 256);
  hpBX.fillStyle = '#808080'; hpBX.fillRect(0, 0, 256, 256);
  hpRX.fillStyle = '#5c5c5c'; hpRX.fillRect(0, 0, 256, 256);
  for (let i = 0; i < 3600; i++) {
    const x = rnd() * 256, y = rnd() * 256, rad = 1 + rnd() * 2.5;
    const a = 0.08 + rnd() * 0.14;
    hpX.fillStyle = rnd() > 0.5 ? `rgba(218,185,110,${a})` : `rgba(115,86,36,${a})`;
    hpX.beginPath(); hpX.arc(x, y, rad, 0, Math.PI * 2); hpX.fill();
    const bv = Math.round(105 + rnd() * 48);
    hpBX.fillStyle = `rgba(${bv},${bv},${bv},0.35)`;
    hpBX.beginPath(); hpBX.arc(x, y, rad, 0, Math.PI * 2); hpBX.fill();
    const rv = Math.round(68 + rnd() * 46);
    hpRX.fillStyle = `rgba(${rv},${rv},${rv},0.32)`;
    hpRX.fillRect(x, y, rad * 2, rad * 2);
  }

  // 5. Brushed brass micro-roughness & bump
  const [brB, brBX] = makeCanvas(128, 128);
  const [brR, brRX] = makeCanvas(128, 128);
  brBX.fillStyle = '#808080'; brBX.fillRect(0, 0, 128, 128);
  brRX.fillStyle = '#424242'; brRX.fillRect(0, 0, 128, 128);
  for (let y = 0; y < 128; y++) {
    const g = (rnd() - 0.5) * 44;
    const bv = Math.round(128 + g);
    brBX.fillStyle = `rgb(${bv},${bv},${bv})`; brBX.fillRect(0, y, 128, 1);
    const rv = Math.round(66 + g * 0.7);
    brRX.fillStyle = `rgb(${rv},${rv},${rv})`; brRX.fillRect(0, y, 128, 1);
  }

  // 6. Crimson wool felt
  const [ftC, ftX] = makeCanvas(128, 128);
  const [ftB, ftBX] = makeCanvas(128, 128);
  ftX.fillStyle = '#6c1220'; ftX.fillRect(0, 0, 128, 128);
  ftBX.fillStyle = '#808080'; ftBX.fillRect(0, 0, 128, 128);
  for (let i = 0; i < 4200; i++) {
    const x = rnd() * 128, y = rnd() * 128;
    const t = rnd();
    ftX.fillStyle = t > 0.5 ? 'rgba(148,30,46,0.28)' : 'rgba(62,8,16,0.32)';
    ftX.fillRect(x, y, 2, 1);
    const bv = Math.round(90 + rnd() * 76);
    ftBX.fillStyle = `rgb(${bv},${bv},${bv})`; ftBX.fillRect(x, y, 1, 1);
  }

  // 7. Dark wet basalt/slate plinth stone (smooth organic layering, zero blocky squares)
  const [slC, slX] = makeCanvas(512, 512);
  const [slB, slBX] = makeCanvas(512, 512);
  const [slR, slRX] = makeCanvas(512, 512);
  slX.fillStyle = '#1b212b'; slX.fillRect(0, 0, 512, 512);
  slBX.fillStyle = '#808080'; slBX.fillRect(0, 0, 512, 512);
  slRX.fillStyle = '#686868'; slRX.fillRect(0, 0, 512, 512);
  // Smooth soft radial mineral clouds
  for (let i = 0; i < 160; i++) {
    const x = rnd() * 512, y = rnd() * 512, r = 24 + rnd() * 78;
    const shade = Math.round(18 + rnd() * 26);
    const cg = slX.createRadialGradient(x, y, 2, x, y, r);
    cg.addColorStop(0, `rgba(${shade}, ${shade + 5}, ${shade + 12}, 0.22)`);
    cg.addColorStop(1, 'rgba(20, 26, 36, 0)');
    slX.fillStyle = cg; slX.fillRect(x - r, y - r, r * 2, r * 2);

    const bv = Math.round(98 + rnd() * 58);
    const bg = slBX.createRadialGradient(x, y, 2, x, y, r * 0.85);
    bg.addColorStop(0, `rgba(${bv},${bv},${bv},0.22)`);
    bg.addColorStop(1, 'rgba(128,128,128,0)');
    slBX.fillStyle = bg; slBX.fillRect(x - r, y - r, r * 2, r * 2);

    const rv = Math.round(52 + rnd() * 96);
    const rg = slRX.createRadialGradient(x, y, 2, x, y, r);
    rg.addColorStop(0, `rgba(${rv},${rv},${rv},0.25)`);
    rg.addColorStop(1, 'rgba(104,104,104,0)');
    slRX.fillStyle = rg; slRX.fillRect(x - r, y - r, r * 2, r * 2);
  }
  // Fine basalt micro-grain speckle (authentic honed stone feel up close)
  for (let i = 0; i < 9000; i++) {
    const x = rnd() * 512, y = rnd() * 512;
    const v = Math.round(14 + rnd() * 42);
    slX.fillStyle = `rgba(${v},${v + 4},${v + 8},0.22)`;
    slX.fillRect(x, y, 1.5, 1.5);
    const bv = Math.round(112 + rnd() * 32);
    slBX.fillStyle = `rgba(${bv},${bv},${bv},0.25)`;
    slBX.fillRect(x, y, 1.5, 1.5);
  }
  // Subtle organic quartz mineral veins
  for (let i = 0; i < 36; i++) {
    slX.strokeStyle = `rgba(110, 126, 148, ${0.04 + rnd() * 0.06})`;
    slX.lineWidth = 0.8 + rnd() * 0.8;
    slX.beginPath();
    let x = rnd() * 512, y = rnd() * 512;
    slX.moveTo(x, y);
    for (let s = 0; s < 6; s++) { x += (rnd() - 0.5) * 65; y += (rnd() - 0.5) * 32; slX.lineTo(x, y); }
    slX.stroke();
  }
  // Subtle damp moss hint in crevices
  for (let i = 0; i < 320; i++) {
    const x = rnd() * 512, y = rnd() * 512, rad = 2 + rnd() * 6;
    slX.fillStyle = `rgba(30, 52, 36, ${0.06 + rnd() * 0.1})`;
    slX.beginPath(); slX.arc(x, y, rad, 0, Math.PI * 2); slX.fill();
  }

  // 8. Ivory Sheet Music (warm unbleached parchment with crisp engraved staves)
  const [smC, smX] = makeCanvas(512, 256);
  smX.fillStyle = '#d4c6ab'; smX.fillRect(0, 0, 512, 256);
  // Subtle page gutter crease
  const gut = smX.createLinearGradient(236, 0, 276, 0);
  gut.addColorStop(0, 'rgba(55,40,22,0)');
  gut.addColorStop(0.5, 'rgba(42,28,14,0.45)');
  gut.addColorStop(1, 'rgba(55,40,22,0)');
  smX.fillStyle = gut; smX.fillRect(236, 0, 40, 256);
  smX.fillStyle = '#211a13';
  smX.font = 'italic 13px Georgia, serif';
  smX.fillText('Nocturne in D Dorian', 56, 28);
  const drawPage = (ox) => {
    for (let st = 0; st < 4; st++) {
      const sy = 48 + st * 48;
      smX.strokeStyle = 'rgba(28,22,16,0.82)'; smX.lineWidth = 1.15;
      for (let ln = 0; ln < 5; ln++) {
        smX.beginPath(); smX.moveTo(ox + 22, sy + ln * 5); smX.lineTo(ox + 230, sy + ln * 5); smX.stroke();
      }
      // Barlines
      for (let b = 0; b <= 3; b++) {
        const bx = ox + 22 + b * 69;
        smX.beginPath(); smX.moveTo(bx, sy); smX.lineTo(bx, sy + 20); smX.stroke();
      }
      // Noteheads & stems
      smX.fillStyle = '#140f0a';
      for (let n = 0; n < 13; n++) {
        const nx = ox + 32 + n * 15 + rnd() * 3;
        const ny = sy + Math.floor(rnd() * 9) * 2.5;
        smX.beginPath(); smX.ellipse(nx, ny, 3.2, 2.2, -0.35, 0, Math.PI * 2); smX.fill();
        smX.beginPath(); smX.moveTo(nx + 2.8, ny); smX.lineTo(nx + 2.8, ny - 13); smX.stroke();
      }
    }
  };
  drawPage(0); drawPage(256);

  // 9. Fallboard brass gold logo plate
  const [lgC, lgX] = makeCanvas(256, 64);
  lgX.fillStyle = '#0c0f15'; lgX.fillRect(0, 0, 256, 64);
  lgX.fillStyle = '#dfb868';
  lgX.font = '600 22px Georgia, "Times New Roman", serif';
  lgX.textAlign = 'center'; lgX.textBaseline = 'middle';
  lgX.fillText('INFINITE', 128, 33);

  // 10. Soft radial contact AO disc
  const [aoC, aoX] = makeCanvas(128, 128);
  const aoG = aoX.createRadialGradient(64, 64, 4, 64, 64, 60);
  aoG.addColorStop(0, 'rgba(0,0,0,0.85)');
  aoG.addColorStop(0.55, 'rgba(0,0,0,0.36)');
  aoG.addColorStop(1, 'rgba(0,0,0,0)');
  aoX.fillStyle = aoG; aoX.fillRect(0, 0, 128, 128);

  // 11. Soft radial glow sprite (moon halo, lantern aura, mist)
  const [glC, glX] = makeCanvas(256, 256);
  const glG = glX.createRadialGradient(128, 128, 0, 128, 128, 128);
  glG.addColorStop(0, 'rgba(255,255,255,1)');
  glG.addColorStop(0.18, 'rgba(255,255,255,0.52)');
  glG.addColorStop(0.48, 'rgba(255,255,255,0.14)');
  glG.addColorStop(1, 'rgba(255,255,255,0)');
  glX.fillStyle = glG; glX.fillRect(0, 0, 256, 256);

  return {
    ebonyMap: finalizeTex(ebC, true, 2, 2),
    ebonyBump: finalizeTex(ebB, false, 2, 2),
    ebonyRough: finalizeTex(ebR, false, 2, 2),
    spruceMap: finalizeTex(spC, true, 2, 2),
    spruceBump: finalizeTex(spB, false, 2, 2),
    ivoryMap: finalizeTex(ivC, true, 1, 1),
    ivoryBump: finalizeTex(ivB, false, 1, 1),
    harpMap: finalizeTex(hpC, true, 2, 2),
    harpBump: finalizeTex(hpB, false, 2, 2),
    harpRough: finalizeTex(hpR, false, 2, 2),
    brassBump: finalizeTex(brB, false, 1, 1),
    brassRough: finalizeTex(brR, false, 1, 1),
    feltMap: finalizeTex(ftC, true, 2, 1),
    feltBump: finalizeTex(ftB, false, 2, 1),
    slateMap: finalizeTex(slC, true, 2, 2),
    slateBump: finalizeTex(slB, false, 2, 2),
    slateRough: finalizeTex(slR, false, 2, 2),
    sheetMusic: finalizeTex(smC, true, 1, 1),
    logoPlate: finalizeTex(lgC, true, 1, 1),
    aoBlob: finalizeTex(aoC, false, 1, 1),
    softGlow: finalizeTex(glC, true, 1, 1)
  };
}

/* ---------- grand piano outline shape (metres, local X=width, Y=length -> Z) ---------- */

function createGrandShape(inset = 0) {
  // Coordinates in XY plane before rotating into XZ:
  // x: bass (-0.77) to treble (+0.77)
  // y: tail (+1.18) to keyboard front (-1.02)
  // We'll place it so after rotateX(PI/2), local +y -> world +z (front faces +Z)
  // Wait: rotateX(-PI/2) maps (x, y, 0) -> (x, 0, -y). So y = +1.18 -> z = -1.18 (tail toward lake!)
  // and y = -0.95 -> z = +0.95 (keyboard toward player/shore!)
  const s = new THREE.Shape();
  const l = -0.76 + inset;      // straight bass spine
  const r = 0.76 - inset;       // treble cheek edge
  const front = -0.58 + inset;  // behind keybed cheeks
  const tail = 1.18 - inset;    // tail end

  s.moveTo(l, front);
  s.lineTo(l, tail - 0.36);
  // Rounded bass tail curve
  s.bezierCurveTo(l, tail + 0.04, -0.18, tail + 0.05, 0.02, tail - 0.24);
  // Iconic flowing S-curve bentside sweeping smoothly toward treble cheek
  s.bezierCurveTo(0.24, tail - 0.56, 0.42, 0.30, 0.64, -0.02);
  s.bezierCurveTo(r + 0.01, -0.16, r, -0.34, r, front);
  s.lineTo(l, front);
  return s;
}

export class NocturneWorld {
  constructor(container, options = {}) {
    this.container = container;
    this.options = options;
    this.mode = 'midnight';
    this.reduced = window.matchMedia('(prefers-reduced-motion: reduce)').matches;

    this.pulse = { bass: 0, mid: 0, treble: 0 };
    this.flash = 0;
    this.weather = { rain: 0, wind: 0.35 };
    this.fade = 1;
    this.fadeTarget = 1;
    this.pendingMode = null;
    this.interactCb = null;

    this.cam = { x: HOME.x, z: HOME.z, yaw: 0, pitch: -0.01, y: 0 };
    this.keys = new Set();
    this.lastInput = -1e9;
    this.goal = null;
    this.base = { x: HOME.x, z: HOME.z };
    this.ray = new THREE.Raycaster();
    this.glideT = 0;
    this.diveWant = false;
    this.dive = 0;
    this.uw = 0;
    this.under = false;
    this.immersion = { depth: 0, swim: 0, under: false, uw: 0, dive: false, moving: false, run: false };
    this._fog = new THREE.Color();
    this._uwFog = new THREE.Color();

    // 88-key state & ripple ring buffer
    this.pianoKeys = new Array(88).fill(null);
    this.keyVel = new Float32Array(88);
    this.keyPos = new Float32Array(88);
    this.ripples = Array.from({ length: 8 }, () => new THREE.Vector4(PIANO.x, PIANO.z, -100, 0));
    this.rippleIdx = 0;
    this.nextRainRipple = 0;

    this.uniforms = {
      uTime: { value: 0 },
      uWind: { value: 0.35 },
      uCam: { value: new THREE.Vector3() },
      uSunDir: { value: new THREE.Vector3(0, 1, 0) },
      uSunColor: { value: new THREE.Color() },
      uAmbient: { value: new THREE.Color() },
      uFogColor: { value: new THREE.Color() },
      uFogDensity: { value: 0.0068 },
      uPulse: { value: 0 },
      uRain: { value: 0 },
      uFireflies: { value: 1 },
      uMoonVisible: { value: 1 },
      uStarVisible: { value: 1 },
      uBeamOpacity: { value: 0.068 },
      uMistColor: { value: new THREE.Color(MODES.midnight.mistColor) },
      uMistOpacity: { value: MODES.midnight.mistOpacity },
      uMotes: { value: 0.85 }
    };

    this.restPitch = 0.0;
    this._initRenderer();
    this._resize();
    this.cam.pitch = this.restPitch;
    this._buildHeights();
    this.ptex = buildProceduralTextures();
    this._load();
    this._bind();
  }

  /* ---------- setup ---------- */

  _initRenderer() {
    const w = this.container.clientWidth || window.innerWidth;
    const h = this.container.clientHeight || window.innerHeight;
    this.renderer = new THREE.WebGLRenderer({ antialias: true, powerPreference: 'high-performance' });
    this.small = window.matchMedia('(pointer: coarse)').matches;
    this.pixelRatio = Math.min(window.devicePixelRatio || 1, this.small ? 1.25 : 1.5);
    this.slow = { time: 0, frames: 0, steps: 0 };
    this.renderer.setPixelRatio(this.pixelRatio);
    this.renderer.setSize(w, h);
    this.renderer.outputColorSpace = THREE.SRGBColorSpace;
    this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
    this.renderer.toneMappingExposure = MODES.midnight.exposure;
    this.renderer.shadowMap.enabled = true;
    this.renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    this.container.appendChild(this.renderer.domElement);

    this.scene = new THREE.Scene();
    this.scene.fog = new THREE.FogExp2(MODES.midnight.fog, MODES.midnight.fogDensity);
    this.camera = new THREE.PerspectiveCamera(50, w / h, 0.1, 1600);
    this.camera.layers.enable(LAYER_DETAIL);
    this.camera.rotation.order = 'YXZ';

    // 1. Primary moon / sun key light with soft PCF shadows
    this.light = new THREE.DirectionalLight(0xc2d8ff, 1.85);
    this.light.castShadow = true;
    const shadowSize = this.small ? 1024 : 2048;
    this.light.shadow.mapSize.set(shadowSize, shadowSize);
    const sc = this.light.shadow.camera;
    sc.left = -22; sc.right = 22; sc.top = 22; sc.bottom = -22; sc.near = 2; sc.far = 190;
    this.light.shadow.bias = -0.0005;
    this.light.shadow.normalBias = 0.03;
    this.light.shadow.radius = 3.2;
    this.scene.add(this.light, this.light.target);

    // 2. Sky-to-ground ambient hemisphere fill so shadows hold velvety indigo detail
    this.hemi = new THREE.HemisphereLight(MODES.midnight.hemiSky, MODES.midnight.hemiGround, MODES.midnight.hemiPower);
    this.scene.add(this.hemi);

    // 3. Cool grazing rim light carving the curved ebony lid silhouette against the dark treeline
    this.rimLight = new THREE.DirectionalLight(MODES.midnight.rimColor, MODES.midnight.rimPower);
    this.rimLight.position.set(16, 12, -32);
    this.rimLight.target.position.set(PIANO.x, PIANO.y + 1.1, PIANO.z);
    this.scene.add(this.rimLight, this.rimLight.target);

    this.clock = new THREE.Clock();
  }

  _buildHeights() {
    const n = SEG + 1;
    this.heights = new Float32Array(n * n);
    for (let j = 0; j < n; j++) {
      for (let i = 0; i < n; i++) {
        this.heights[j * n + i] = groundHeight((i / SEG - 0.5) * WORLD, (j / SEG - 0.5) * WORLD);
      }
    }
    this.heightTex = new THREE.DataTexture(this.heights, n, n, THREE.RedFormat, THREE.FloatType);
    this.heightTex.minFilter = THREE.LinearFilter;
    this.heightTex.magFilter = THREE.LinearFilter;
    this.heightTex.needsUpdate = true;
  }

  /** Bilinear terrain height, plus walkable plinth & stepping stones. */
  heightAt(x, z) {
    const px = (x - PLINTH.x) / PLINTH.rx;
    const pz = (z - PLINTH.z) / PLINTH.rz;
    if (px * px + pz * pz <= 1.0) return PLINTH.topY;
    for (const s of STONES) {
      const dx = (x - s.x) / s.rx, dz = (z - s.z) / s.rz;
      if (dx * dx + dz * dz <= 1.0) return s.y;
    }
    const n = SEG + 1;
    const fx = Math.min(SEG - 0.001, Math.max(0, (x / WORLD + 0.5) * SEG));
    const fz = Math.min(SEG - 0.001, Math.max(0, (z / WORLD + 0.5) * SEG));
    const ix = Math.floor(fx), iz = Math.floor(fz);
    const tx = fx - ix, tz = fz - iz;
    const h = this.heights;
    const a = h[iz * n + ix], b = h[iz * n + ix + 1], c = h[(iz + 1) * n + ix], d = h[(iz + 1) * n + ix + 1];
    return a + (b - a) * tx + (c - a) * tz + (a - b - c + d) * tx * tz;
  }

  _terrainOnlyHeight(x, z) {
    const n = SEG + 1;
    const fx = Math.min(SEG - 0.001, Math.max(0, (x / WORLD + 0.5) * SEG));
    const fz = Math.min(SEG - 0.001, Math.max(0, (z / WORLD + 0.5) * SEG));
    const ix = Math.floor(fx), iz = Math.floor(fz);
    const tx = fx - ix, tz = fz - iz;
    const h = this.heights;
    const a = h[iz * n + ix], b = h[iz * n + ix + 1], c = h[(iz + 1) * n + ix], d = h[(iz + 1) * n + ix + 1];
    return a + (b - a) * tx + (c - a) * tz + (a - b - c + d) * tx * tz;
  }

  _load() {
    const manager = new THREE.LoadingManager();
    manager.onProgress = (_url, done, total) => {
      if (this.options.onProgress) this.options.onProgress(done / total);
    };
    manager.onLoad = () => this._assemble();
    manager.onError = (url) => console.warn('Nocturne: could not load', url);

    const tl = new THREE.TextureLoader(manager);
    const gl = new GLTFLoader(manager);
    const tex = (file, srgb, repeat) => {
      const t = tl.load(ASSETS + file);
      if (srgb) t.colorSpace = THREE.SRGBColorSpace;
      if (repeat) { t.wrapS = t.wrapT = THREE.RepeatWrapping; t.anisotropy = 8; }
      return t;
    };
    this.tex = {
      sky: { midnight: tex(MODES.midnight.sky, true), sunset: tex(MODES.sunset.sky, true) },
      grassDiff: tex('ground_grass_diff.jpg', true, true),
      grassNor: tex('ground_grass_nor.jpg', false, true),
      grassRough: tex('ground_grass_rough.jpg', false, true),
      shoreDiff: tex('ground_shore_diff.jpg', true, true),
      shoreNor: tex('ground_shore_nor.jpg', false, true),
      waterNormals: tex('water_normals.jpg', false, true),
      trees: tex('trees.webp', true)
    };
    this.models = {};
    for (const name of ['rock_moss_set_01', 'fern_02', 'shrub_03']) {
      gl.load(`${ASSETS}models/${name}/${name}.gltf`, (g) => { this.models[name] = g.scene; });
    }
  }

  _assemble() {
    const pmrem = new THREE.PMREMGenerator(this.renderer);
    this.env = {};
    for (const key of Object.keys(MODES)) {
      const t = this.tex.sky[key];
      t.mapping = THREE.EquirectangularReflectionMapping;
      this.env[key] = pmrem.fromEquirectangular(t).texture;
    }
    pmrem.dispose();

    this._buildTerrain();
    this._buildWater();
    this._buildUnderside();
    this._buildSkyFeatures();
    this._buildPlinthAndPier();
    this._buildPiano();
    this._buildTrees();
    this._buildScatter();
    this._buildReeds();
    this._buildGrass();
    this._buildMistWisps();
    this._buildMoonbeam();
    this._buildFireflies();
    this._buildMotes();
    this._buildRain();

    this.marker = new THREE.Mesh(
      new THREE.RingGeometry(0.24, 0.32, 40).rotateX(-Math.PI / 2),
      new THREE.MeshBasicMaterial({ color: 0xa7b1ff, transparent: true, opacity: 0, depthWrite: false, fog: false })
    );
    this.marker.layers.set(LAYER_DETAIL);
    this.scene.add(this.marker);

    this._applyMode(this.mode);
    // Launch a delicate gentle initial ripple around the plinth so water feels alive immediately
    this._spawnRipple(PIANO.x - 0.5, PIANO.z + 0.8, 0.65);

    this.ready = true;
    this.renderer.setAnimationLoop(() => this._frame());
    if (this.options.onReady) this.options.onReady();
  }

  /* ---------- terrain ---------- */

  _buildTerrain() {
    const geo = new THREE.PlaneGeometry(WORLD, WORLD, SEG, SEG);
    geo.rotateX(-Math.PI / 2);
    const pos = geo.attributes.position;
    const shore = new Float32Array(pos.count);
    for (let i = 0; i < pos.count; i++) {
      const h = this.heights[i];
      pos.setY(i, h);
      shore[i] = 1 - smooth(0.2, 0.9, h);
    }
    geo.setAttribute('aShore', new THREE.BufferAttribute(shore, 1));
    geo.computeVertexNormals();

    const rep = 64;
    for (const t of [this.tex.grassDiff, this.tex.grassNor, this.tex.grassRough]) t.repeat.set(rep, rep);
    const mat = new THREE.MeshStandardMaterial({
      map: this.tex.grassDiff,
      normalMap: this.tex.grassNor,
      roughnessMap: this.tex.grassRough,
      roughness: 1,
      metalness: 0,
      color: 0x667262
    });
    const extra = { uShoreMap: { value: this.tex.shoreDiff }, uShoreNor: { value: this.tex.shoreNor } };
    mat.onBeforeCompile = (shader) => {
      Object.assign(shader.uniforms, extra);
      shader.vertexShader = shader.vertexShader
        .replace('#include <common>', '#include <common>\nattribute float aShore;\nvarying float vShore;')
        .replace('#include <begin_vertex>', '#include <begin_vertex>\nvShore = aShore;');
      shader.fragmentShader = shader.fragmentShader
        .replace('#include <common>', '#include <common>\nuniform sampler2D uShoreMap;\nuniform sampler2D uShoreNor;\nvarying float vShore;')
        .replace('#include <map_fragment>', [
          'vec4 gNear = texture2D( map, vMapUv );',
          'vec4 gFar = texture2D( map, vMapUv * 0.137 );',
          'vec4 sampledDiffuseColor = vec4( mix( gNear.rgb, gFar.rgb, 0.45 ), 1.0 );',
          'vec4 pebbles = texture2D( uShoreMap, vMapUv * 1.9 );',
          'sampledDiffuseColor.rgb = mix( sampledDiffuseColor.rgb, pebbles.rgb, vShore );',
          'sampledDiffuseColor.rgb *= mix( 1.0, 0.24, vShore * vShore );',
          'diffuseColor *= sampledDiffuseColor;'
        ].join('\n'))
        .replace('#include <roughnessmap_fragment>', '#include <roughnessmap_fragment>\nroughnessFactor = mix( roughnessFactor, 0.42, vShore * vShore );')
        .replace('#include <normal_fragment_maps>', [
          'vec3 mapN = texture2D( normalMap, vNormalMapUv ).xyz * 2.0 - 1.0;',
          'vec3 mapS = texture2D( uShoreNor, vNormalMapUv * 1.9 ).xyz * 2.0 - 1.0;',
          'mapN = mix( mapN, mapS, vShore );',
          'mapN.xy *= normalScale;',
          'normal = normalize( tbn * mapN );'
        ].join('\n'));
    };
    this.terrain = new THREE.Mesh(geo, mat);
    this.terrain.receiveShadow = true;
    this.scene.add(this.terrain);
  }

  /* ---------- custom GLSL planar-reflection water with ripples, foam & caustics ---------- */

  _buildUnderside() {
    this.ceiling = new THREE.Mesh(
      new THREE.PlaneGeometry(3000, 3000).rotateX(Math.PI / 2),
      new THREE.MeshBasicMaterial({ color: UNDERWATER.midnight.ceiling, transparent: true, opacity: 0.82, fog: false, depthWrite: false })
    );
    this.ceiling.position.y = 0.002;
    this.ceiling.visible = false;
    this.scene.add(this.ceiling);
    this.uwBackground = new THREE.Color(UNDERWATER.midnight.fog);
  }

  _buildWater() {
    this.water = new Water(new THREE.PlaneGeometry(3000, 3000), {
      textureWidth: this.small ? 384 : 512,
      textureHeight: this.small ? 384 : 512,
      waterNormals: this.tex.waterNormals,
      sunDirection: new THREE.Vector3(0.27, 0.25, -0.93).normalize(),
      sunColor: 0xc2d8ff,
      waterColor: MODES.midnight.water,
      distortionScale: 0.55,
      fog: true
    });
    this.water.rotation.x = -Math.PI / 2;
    this.water.position.y = 0;

    const u = this.water.material.uniforms;
    u.size.value = 5.0;
    u.uTime = this.uniforms.uTime;
    u.uWaterDeep = { value: new THREE.Color(MODES.midnight.waterDeep) };
    u.uGlint = { value: MODES.midnight.glint };
    u.uRain = this.uniforms.uRain;
    u.uFogColorCustom = this.uniforms.uFogColor;
    u.uFogDensityCustom = this.uniforms.uFogDensity;
    u.uHeight = { value: this.heightTex };
    u.uWorld = { value: WORLD };
    u.uGrid = { value: SEG };
    u.uPlinth = { value: new THREE.Vector4(PLINTH.x, PLINTH.z, PLINTH.rx, PLINTH.rz) };
    u.uRipples = { value: this.ripples };
    u.uLampPos = { value: new THREE.Vector3(PIANO.x - 1.1, 1.35, PIANO.z + 0.85) };
    u.uLampColor = { value: new THREE.Color(MODES.midnight.lampColor) };
    u.uLampStrength = { value: 1.0 };

    this.water.material.vertexShader = /* glsl */`
      uniform mat4 textureMatrix;
      varying vec4 vMirrorCoord;
      varying vec4 vWorldPos;
      void main() {
        vec4 wp = modelMatrix * vec4( position, 1.0 );
        vWorldPos = wp;
        vMirrorCoord = textureMatrix * wp;
        gl_Position = projectionMatrix * viewMatrix * wp;
      }
    `;

    this.water.material.fragmentShader = /* glsl */`
      uniform sampler2D mirrorSampler;
      uniform sampler2D normalSampler;
      uniform sampler2D uHeight;
      uniform float time;
      uniform float uTime;
      uniform float size;
      uniform float distortionScale;
      uniform float uGlint;
      uniform float uRain;
      uniform float uWorld;
      uniform float uGrid;
      uniform float uFogDensityCustom;
      uniform float uLampStrength;
      uniform vec3 sunColor;
      uniform vec3 sunDirection;
      uniform vec3 eye;
      uniform vec3 waterColor;
      uniform vec3 uWaterDeep;
      uniform vec3 uFogColorCustom;
      uniform vec3 uLampPos;
      uniform vec3 uLampColor;
      uniform vec4 uPlinth;
      uniform vec4 uRipples[8];

      varying vec4 vMirrorCoord;
      varying vec4 vWorldPos;

      mat2 rot( float a ) {
        float c = cos( a ), s = sin( a );
        return mat2( c, -s, s, c );
      }

      float groundAt( vec2 xz ) {
        vec2 uv = clamp( ( xz / uWorld + 0.5 ), 0.002, 0.998 );
        return texture2D( uHeight, uv ).r;
      }

      // Layered multi-octave rotated normal map blend (avoids parallel wave stripes)
      vec3 getWaveNormal( vec2 p ) {
        vec2 uv0 = rot( 0.25 ) * ( p * 0.055 ) + vec2( uTime * 0.014, uTime * 0.009 );
        vec2 uv1 = rot( -0.62 ) * ( p * 0.095 ) + vec2( -uTime * 0.018, uTime * 0.012 );
        vec2 uv2 = rot( 1.18 ) * ( p * 0.19 ) + vec2( uTime * 0.022, -uTime * 0.016 );
        vec2 uv3 = rot( 2.04 ) * ( p * 0.024 ) + vec2( -uTime * 0.006, -uTime * 0.008 );

        vec3 n0 = texture2D( normalSampler, uv0 ).rgb * 2.0 - 1.0;
        vec3 n1 = texture2D( normalSampler, uv1 ).rgb * 2.0 - 1.0;
        vec3 n2 = texture2D( normalSampler, uv2 ).rgb * 2.0 - 1.0;
        vec3 n3 = texture2D( normalSampler, uv3 ).rgb * 2.0 - 1.0;

        vec3 n = n0 * 0.42 + n1 * 0.30 + n2 * 0.18 + n3 * 0.26;
        // Scale horizontal tilt gently for calm reflective lake water
        n.xy *= mix( 0.24, 0.56, clamp( distortionScale * 0.4, 0.0, 1.0 ) );

        // Concentric note-reactive & rain ripples
        vec2 rGrad = vec2( 0.0 );
        for ( int i = 0; i < 8; i++ ) {
          vec4 rip = uRipples[i];
          float age = uTime - rip.z;
          if ( age > 0.0 && age < 6.5 && rip.w > 0.001 ) {
            vec2 d = p - rip.xy;
            float dist = length( d );
            float front = age * 2.35;
            float env = exp( -abs( dist - front ) * 1.15 ) * exp( -age * 0.52 ) * smoothstep( 0.0, 0.25, age );
            float wave = cos( ( dist - front ) * 9.5 ) * env * rip.w * 0.22;
            rGrad += ( d / max( dist, 0.001 ) ) * wave;
          }
        }
        return normalize( vec3( n.x + rGrad.x, 1.65, n.y + rGrad.y ) );
      }

      // Subtle Voronoi-like dual-sine interference caustics in shallow water
      float causticPattern( vec2 p ) {
        vec2 q = p * 1.45;
        float c1 = sin( q.x * 2.1 + uTime * 0.8 + sin( q.y * 1.7 - uTime * 0.5 ) );
        float c2 = sin( q.y * 2.4 - uTime * 0.7 + sin( q.x * 1.9 + uTime * 0.6 ) );
        float v = abs( c1 + c2 ) * 0.5;
        return pow( clamp( 1.0 - v, 0.0, 1.0 ), 3.2 );
      }

      void main() {
        vec2 p = vWorldPos.xz;
        vec3 n = getWaveNormal( p );
        vec3 toEye = eye - vWorldPos.xyz;
        float dist = length( toEye );
        vec3 V = toEye / max( dist, 0.001 );

        // Distance-scaled distortion keeps far shoreline reflections razor clean
        float distFade = 1.0 - smoothstep( 12.0, 120.0, dist );
        vec2 reflOff = n.xz * ( 0.018 + 0.028 * distortionScale ) * ( 0.35 + 0.65 * distFade );
        vec2 mUv = ( vMirrorCoord.xy / max( vMirrorCoord.w, 0.0001 ) ) + reflOff;
        mUv = clamp( mUv, 0.002, 0.998 );
        vec3 reflection = texture2D( mirrorSampler, mUv ).rgb;

        // Physically plausible Schlick Fresnel
        float NoV = max( dot( V, n ), 0.0 );
        float fresnel = 0.03 + 0.97 * pow( 1.0 - NoV, 4.4 );
        fresnel = clamp( fresnel, 0.05, 0.94 );

        // Depth-based water absorption + subtle shallow caustics
        float gh = groundAt( p );
        float depth = max( -gh, 0.0 );
        vec2 pd = ( p - uPlinth.xy ) / uPlinth.zw;
        float plinthDist = length( pd ) - 1.0;

        float shallow = ( 1.0 - smoothstep( 0.0, 1.4, depth ) ) * step( gh, 0.25 );
        float plinthShallow = 1.0 - smoothstep( 0.0, 0.65, max( plinthDist, 0.0 ) );
        float caustMask = clamp( shallow + plinthShallow * 0.75, 0.0, 1.0 );
        float cVal = causticPattern( p );

        vec3 body = mix( waterColor, uWaterDeep, smoothstep( 0.0, 3.0, depth ) );
        body += ( sunColor * 0.085 + uLampColor * 0.055 * uLampStrength ) * cVal * caustMask;

        // Subtle animated moon/sun sky reflection boost toward horizon
        vec3 baseCol = mix( body, reflection, fresnel );

        // Dual-lobe specular moon/sun glitter path
        vec3 L = normalize( sunDirection );
        vec3 H = normalize( L + V );
        float specTight = pow( max( dot( n, H ), 0.0 ), 320.0 ) * 2.8;
        float specMid = pow( max( dot( n, H ), 0.0 ), 54.0 ) * 0.34;
        float specPath = ( specTight + specMid ) * uGlint * ( 1.0 - uRain * 0.4 );
        baseCol += sunColor * specPath;

        // Warm piano lantern reflection sheen pooled tightly around the plinth
        vec3 toLamp = uLampPos - vWorldPos.xyz;
        float lampDist = length( toLamp );
        vec3 lDir = toLamp / max( lampDist, 0.001 );
        vec3 lH = normalize( lDir + V );
        float lampSpec = pow( max( dot( n, lH ), 0.0 ), 56.0 ) * ( 1.4 / ( 1.0 + lampDist * lampDist * 0.34 ) );
        float lampDiff = clamp( 1.0 / ( 1.0 + lampDist * lampDist * 0.38 ), 0.0, 1.0 );
        baseCol += uLampColor * ( lampSpec * 0.95 + lampDiff * 0.065 ) * uLampStrength;

        // Contact foam ring around the piano plinth & delicate shore lapping edge
        float pEdge = abs( plinthDist );
        float waveLap = sin( uTime * 1.7 + atan( pd.y, pd.x ) * 4.0 ) * 0.015;
        float pFoam = ( 1.0 - smoothstep( 0.0, 0.075 + waveLap, pEdge ) ) * step( -0.02, plinthDist );
        float sFoam = ( 1.0 - smoothstep( 0.0, 0.24, depth + sin( p.x * 1.8 + uTime ) * 0.05 ) ) * smoothstep( -0.05, 0.02, -gh );
        float foamNoise = 0.55 + 0.45 * sin( p.x * 6.3 + p.y * 5.1 + uTime * 1.1 );
        float foamAmt = clamp( ( pFoam * 0.58 + sFoam * 0.22 ) * foamNoise, 0.0, 0.72 );
        vec3 foamCol = sunColor * 0.36 + uLampColor * 0.12 * clamp( 1.0 - lampDist * 0.12, 0.0, 1.0 ) * uLampStrength;
        baseCol = mix( baseCol, foamCol, foamAmt );

        // Distance exponential fog blending seamlessly into night haze
        float fogFactor = 1.0 - exp( -uFogDensityCustom * uFogDensityCustom * dist * dist );
        vec3 col = mix( baseCol, uFogColorCustom, clamp( fogFactor, 0.0, 1.0 ) );

        gl_FragColor = vec4( col, 1.0 );
        #include <tonemapping_fragment>
        #include <colorspace_fragment>
      }
    `;

    this.scene.add(this.water);
  }

  /* ---------- crisp cratered moon, atmospheric halo & twinkling stars ---------- */

  _buildSkyFeatures() {
    // 1. Cratered Moon disc with soft limb darkening & warm-silver edge
    this.moonGroup = new THREE.Group();
    const moonGeo = new THREE.PlaneGeometry(34, 34);
    this.moonMat = new THREE.ShaderMaterial({
      transparent: true, depthWrite: false, fog: false,
      uniforms: { uVisible: this.uniforms.uMoonVisible },
      vertexShader: `
        varying vec2 vUv;
        void main() {
          vUv = uv * 2.0 - 1.0;
          gl_Position = projectionMatrix * modelViewMatrix * vec4( position, 1.0 );
        }`,
      fragmentShader: `
        uniform float uVisible;
        varying vec2 vUv;
        float h21( vec2 p ) { return fract( sin( dot( p, vec2( 127.1, 311.7 ) ) ) * 43758.5453 ); }
        float vn( vec2 p ) {
          vec2 i = floor( p ), f = fract( p );
          f = f * f * ( 3.0 - 2.0 * f );
          return mix( mix( h21( i ), h21( i + vec2( 1, 0 ) ), f.x ),
                      mix( h21( i + vec2( 0, 1 ) ), h21( i + vec2( 1, 1 ) ), f.x ), f.y );
        }
        void main() {
          float r = length( vUv );
          if ( r > 1.0 ) discard;
          float disc = 1.0 - smoothstep( 0.88, 0.99, r );
          float z = sqrt( max( 1.0 - r * r, 0.0 ) );
          vec3 n = normalize( vec3( vUv.x, vUv.y, z ) );
          float maria = vn( vUv * 2.8 + 1.4 ) * 0.55 + vn( vUv * 6.2 - 0.8 ) * 0.3 + vn( vUv * 13.0 + 3.1 ) * 0.15;
          float craters = smoothstep( 0.34, 0.72, maria );
          vec3 albedo = mix( vec3( 0.50, 0.56, 0.67 ), vec3( 0.92, 0.92, 0.89 ), craters );
          float limb = pow( max( n.z, 0.0 ), 0.42 );
          float phase = smoothstep( -0.82, 0.42, n.x * 0.35 + n.y * 0.25 + n.z * 0.9 );
          vec3 col = albedo * ( 0.72 + 0.45 * limb ) * ( 0.58 + 0.42 * phase ) * 1.12;
          gl_FragColor = vec4( col, disc * uVisible );
          #include <tonemapping_fragment>
          #include <colorspace_fragment>
        }`
    });
    this.moonMesh = new THREE.Mesh(moonGeo, this.moonMat);
    this.moonGroup.add(this.moonMesh);

    // Multi-layered soft atmospheric lunar halo
    const haloMat1 = new THREE.SpriteMaterial({
      map: this.ptex.softGlow, color: 0x8fb4ff, transparent: true, opacity: 0.32,
      depthWrite: false, blending: THREE.AdditiveBlending, fog: false
    });
    this.moonHaloInner = new THREE.Sprite(haloMat1);
    this.moonHaloInner.scale.set(110, 110, 1);
    this.moonGroup.add(this.moonHaloInner);

    const haloMat2 = new THREE.SpriteMaterial({
      map: this.ptex.softGlow, color: 0x456db0, transparent: true, opacity: 0.18,
      depthWrite: false, blending: THREE.AdditiveBlending, fog: false
    });
    this.moonHaloOuter = new THREE.Sprite(haloMat2);
    this.moonHaloOuter.scale.set(270, 270, 1);
    this.moonGroup.add(this.moonHaloOuter);

    this.scene.add(this.moonGroup);

    // 2. Twinkling celestial starfield dome (1,800 varied stars)
    const N = 1800, rnd = mulberry(777);
    const pos = new Float32Array(N * 3);
    const col = new Float32Array(N * 3);
    const seed = new Float32Array(N * 2);
    for (let i = 0; i < N; i++) {
      const th = rnd() * Math.PI * 2;
      const ph = Math.acos(Math.pow(rnd(), 0.72) * 0.94 + 0.06); // concentrate above horizon
      const rad = 520;
      pos[i * 3] = rad * Math.sin(ph) * Math.cos(th);
      pos[i * 3 + 1] = rad * Math.cos(ph);
      pos[i * 3 + 2] = rad * Math.sin(ph) * Math.sin(th);
      const temp = rnd();
      // Blue-white, crisp white, or soft warm amber star tint
      const rC = temp < 0.3 ? 0.76 : temp < 0.75 ? 0.95 : 1.0;
      const gC = temp < 0.3 ? 0.86 : temp < 0.75 ? 0.96 : 0.87;
      const bC = temp < 0.3 ? 1.0 : temp < 0.75 ? 1.0 : 0.72;
      const bright = 0.65 + Math.pow(rnd(), 2.6) * 1.65;
      col[i * 3] = rC * bright; col[i * 3 + 1] = gC * bright; col[i * 3 + 2] = bC * bright;
      seed[i * 2] = rnd() * 62.8;
      seed[i * 2 + 1] = 1.4 + Math.pow(rnd(), 2.2) * 2.4;
    }
    const sGeo = new THREE.BufferGeometry();
    sGeo.setAttribute('position', new THREE.BufferAttribute(pos, 3));
    sGeo.setAttribute('aCol', new THREE.BufferAttribute(col, 3));
    sGeo.setAttribute('aSeed', new THREE.BufferAttribute(seed, 2));
    const sMat = new THREE.ShaderMaterial({
      transparent: true, depthWrite: false, blending: THREE.AdditiveBlending, fog: false,
      uniforms: { uTime: this.uniforms.uTime, uStar: this.uniforms.uStarVisible, uScale: { value: 1.0 } },
      vertexShader: `
        attribute vec3 aCol;
        attribute vec2 aSeed;
        uniform float uTime, uStar, uScale;
        varying vec3 vCol;
        varying float vA;
        void main() {
          float tw = 0.72 + 0.28 * sin( uTime * ( 0.8 + aSeed.y * 0.5 ) + aSeed.x );
          vCol = aCol;
          vA = tw * uStar;
          vec4 mv = modelViewMatrix * vec4( position, 1.0 );
          gl_Position = projectionMatrix * mv;
          gl_PointSize = aSeed.y * uScale * ( 1.0 + 0.15 * tw );
        }`,
      fragmentShader: `
        varying vec3 vCol;
        varying float vA;
        void main() {
          float d = length( gl_PointCoord - 0.5 ) * 2.0;
          float a = pow( clamp( 1.0 - d, 0.0, 1.0 ), 2.2 ) * vA;
          gl_FragColor = vec4( vCol * a, a );
        }`
    });
    this.stars = new THREE.Points(sGeo, sMat);
    this.stars.frustumCulled = false;
    this.scene.add(this.stars);
  }

  /* ---------- Scarpa-inspired stepped basalt water plinth & stepping stones ---------- */

  _buildPlinthAndPier() {
    this.plinthGroup = new THREE.Group();
    const slateMat = new THREE.MeshStandardMaterial({
      map: this.ptex.slateMap,
      bumpMap: this.ptex.slateBump,
      bumpScale: 0.035,
      roughnessMap: this.ptex.slateRough,
      roughness: 0.62,
      metalness: 0.08,
      color: 0x5c6674
    });
    const wetSlateMat = new THREE.MeshStandardMaterial({
      map: this.ptex.slateMap,
      bumpMap: this.ptex.slateBump,
      bumpScale: 0.04,
      roughness: 0.22,
      metalness: 0.14,
      color: 0x2c3440
    });
    const bronzeMat = new THREE.MeshStandardMaterial({
      color: 0xa68449,
      metalness: 0.85,
      roughness: 0.34,
      bumpMap: this.ptex.brassBump,
      bumpScale: 0.004
    });

    // Helper for clean rounded-oval bevelled stone tiers
    const makeOval = (rx, rz, height, bevel = 0.04) => {
      const sh = new THREE.Shape();
      sh.absellipse(0, 0, rx, rz, 0, Math.PI * 2, false, 0);
      const g = new THREE.ExtrudeGeometry(sh, {
        depth: height, bevelEnabled: true, bevelThickness: bevel, bevelSize: bevel,
        bevelSegments: 3, curveSegments: 48
      });
      g.rotateX(-Math.PI / 2);
      return g;
    };

    // Submerged foundation pedestal extending down into the lakebed
    const base = new THREE.Mesh(makeOval(PLINTH.rx + 0.12, PLINTH.rz + 0.12, 3.6, 0.06), wetSlateMat);
    base.position.set(PLINTH.x, -3.55, PLINTH.z);
    base.receiveShadow = true;
    this.plinthGroup.add(base);

    // Wet water-edge lower step (just kissing the surface y=0.0..0.14)
    const tier1 = new THREE.Mesh(makeOval(PLINTH.rx, PLINTH.rz, 0.14, 0.035), wetSlateMat);
    tier1.position.set(PLINTH.x, -0.02, PLINTH.z);
    tier1.receiveShadow = true;
    tier1.castShadow = true;
    this.plinthGroup.add(tier1);

    // Subtle inlaid bronze Scarpa reveal trim around the plinth step
    const trimGeo = new THREE.TorusGeometry(1.0, 0.012, 8, 64);
    trimGeo.rotateX(Math.PI / 2);
    trimGeo.scale(PLINTH.rx - 0.18, 1, PLINTH.rz - 0.18);
    const trim = new THREE.Mesh(trimGeo, bronzeMat);
    trim.position.set(PLINTH.x, 0.17, PLINTH.z);
    this.plinthGroup.add(trim);

    // Main upper dais deck (top sits at PLINTH.topY = 0.28)
    const tier2 = new THREE.Mesh(makeOval(PLINTH.rx - 0.24, PLINTH.rz - 0.24, 0.12, 0.03), slateMat);
    tier2.position.set(PLINTH.x, 0.13, PLINTH.z);
    tier2.receiveShadow = true;
    tier2.castShadow = true;
    this.plinthGroup.add(tier2);

    // Soft radial contact shadow directly beneath the piano footprint
    const aoMat = new THREE.MeshBasicMaterial({
      map: this.ptex.aoBlob, transparent: true, opacity: 0.62, depthWrite: false
    });
    const pianoAO = new THREE.Mesh(new THREE.PlaneGeometry(4.2, 3.6).rotateX(-Math.PI / 2), aoMat);
    pianoAO.position.set(PIANO.x, PLINTH.topY + 0.004, PIANO.z);
    pianoAO.rotation.y = PIANO.yaw;
    this.plinthGroup.add(pianoAO);

    // Curved stepping stones from shore out to the plinth
    for (const st of STONES) {
      const stoneGroup = new THREE.Group();
      // Submerged support column
      const col = new THREE.Mesh(makeOval(st.rx * 0.88, st.rz * 0.88, 1.8, 0.04), wetSlateMat);
      col.position.y = st.y - 1.84;
      stoneGroup.add(col);
      // Top damp stepping slab
      const top = new THREE.Mesh(makeOval(st.rx, st.rz, 0.08, 0.025), slateMat);
      top.position.y = st.y - 0.105;
      top.receiveShadow = true; top.castShadow = true;
      stoneGroup.add(top);
      stoneGroup.position.set(st.x, 0, st.z);
      stoneGroup.rotation.y = st.rot;
      this.plinthGroup.add(stoneGroup);
    }

    this.scene.add(this.plinthGroup);
  }

  /* ---------- sculptural concert grand piano (procedural PBR + 88 animated keys) ---------- */

  _buildPiano() {
    const g = new THREE.Group();
    g.position.set(PIANO.x, PIANO.y, PIANO.z);
    g.rotation.y = PIANO.yaw;
    g.scale.setScalar(PIANO.scale);

    // Premium Steinway-grade PBR materials
    const ebonyMat = new THREE.MeshPhysicalMaterial({
      map: this.ptex.ebonyMap,
      bumpMap: this.ptex.ebonyBump,
      bumpScale: 0.0025,
      roughnessMap: this.ptex.ebonyRough,
      roughness: 0.11,
      metalness: 0.06,
      clearcoat: 1.0,
      clearcoatRoughness: 0.032,
      reflectivity: 1.0,
      envMapIntensity: 1.25,
      color: 0x090c12
    });
    const ebonySatinMat = new THREE.MeshStandardMaterial({
      map: this.ptex.ebonyMap,
      roughness: 0.36,
      metalness: 0.06,
      color: 0x0e1118
    });
    const brassMat = new THREE.MeshStandardMaterial({
      color: 0xd9b263,
      metalness: 0.92,
      roughness: 0.24,
      bumpMap: this.ptex.brassBump,
      bumpScale: 0.003,
      roughnessMap: this.ptex.brassRough
    });
    const harpMat = new THREE.MeshStandardMaterial({
      map: this.ptex.harpMap,
      bumpMap: this.ptex.harpBump,
      bumpScale: 0.008,
      roughnessMap: this.ptex.harpRough,
      roughness: 0.34,
      metalness: 0.86,
      color: 0xd6b064
    });
    const spruceMat = new THREE.MeshStandardMaterial({
      map: this.ptex.spruceMap,
      bumpMap: this.ptex.spruceBump,
      bumpScale: 0.006,
      roughness: 0.56,
      metalness: 0.02
    });
    const feltMat = new THREE.MeshStandardMaterial({
      map: this.ptex.feltMap,
      bumpMap: this.ptex.feltBump,
      bumpScale: 0.006,
      roughness: 0.95,
      metalness: 0.0
    });
    const ivoryMat = new THREE.MeshPhysicalMaterial({
      map: this.ptex.ivoryMap,
      bumpMap: this.ptex.ivoryBump,
      bumpScale: 0.0018,
      roughness: 0.22,
      metalness: 0.0,
      clearcoat: 0.55,
      clearcoatRoughness: 0.14,
      color: 0xf4eee2
    });
    const leatherMat = new THREE.MeshStandardMaterial({
      color: 0x16171d, roughness: 0.48, metalness: 0.06
    });
    const sheetMat = new THREE.MeshStandardMaterial({
      map: this.ptex.sheetMusic, roughness: 0.92, metalness: 0.0,
      color: 0xe6dac4,
      emissive: 0xffd08a, emissiveMap: this.ptex.sheetMusic, emissiveIntensity: 0.04
    });

    const BODY_Y = 0.72;   // bottom of grand rim
    const RIM_H = 0.30;    // vertical height of outer rim

    // 1. Curved outer rim wall + solid lower belly floor
    const outerShape = createGrandShape(0);
    const bodyFloorGeo = new THREE.ExtrudeGeometry(outerShape, {
      depth: 0.05, bevelEnabled: true, bevelThickness: 0.012, bevelSize: 0.012,
      bevelSegments: 2, curveSegments: 36
    });
    bodyFloorGeo.rotateX(-Math.PI / 2);
    const bodyFloor = new THREE.Mesh(bodyFloorGeo, ebonyMat);
    bodyFloor.position.y = BODY_Y;
    bodyFloor.castShadow = true; bodyFloor.receiveShadow = true;
    g.add(bodyFloor);

    // Outer hollow rim wall using shape with hole
    const rimShape = createGrandShape(0);
    const innerHole = createGrandShape(0.058);
    rimShape.holes.push(innerHole);
    const rimGeo = new THREE.ExtrudeGeometry(rimShape, {
      depth: RIM_H, bevelEnabled: true, bevelThickness: 0.016, bevelSize: 0.012,
      bevelSegments: 3, curveSegments: 36
    });
    rimGeo.rotateX(-Math.PI / 2);
    const rim = new THREE.Mesh(rimGeo, ebonyMat);
    rim.position.y = BODY_Y + 0.02;
    rim.castShadow = true; rim.receiveShadow = true;
    g.add(rim);

    // 2. Warm sitka spruce soundboard nestled inside rim
    const sbGeo = new THREE.ExtrudeGeometry(createGrandShape(0.062), {
      depth: 0.04, bevelEnabled: false, curveSegments: 28
    });
    sbGeo.rotateX(-Math.PI / 2);
    const soundboard = new THREE.Mesh(sbGeo, spruceMat);
    soundboard.position.y = BODY_Y + 0.14;
    soundboard.receiveShadow = true;
    g.add(soundboard);

    // 3. Sculpted champagne-gold cast-iron harp plate & struts (strictly inside outer rim)
    const harpShape = createGrandShape(0.145);
    const harpGeo = new THREE.ExtrudeGeometry(harpShape, {
      depth: 0.02, bevelEnabled: true, bevelThickness: 0.006, bevelSize: 0.006,
      bevelSegments: 2, curveSegments: 28
    });
    harpGeo.rotateX(-Math.PI / 2);
    const harp = new THREE.Mesh(harpGeo, harpMat);
    harp.position.y = BODY_Y + 0.205;
    harp.receiveShadow = true;
    g.add(harp);

    // Decorative raised cast-iron ribs radiating inside the harp perimeter
    for (const [x0, z0, x1, z1] of [
      [-0.48, 0.34, -0.52, -0.82],
      [-0.20, 0.36, -0.18, -0.88],
      [0.08, 0.34, 0.14, -0.62],
      [0.36, 0.32, 0.38, -0.06]
    ]) {
      const len = Math.hypot(x1 - x0, z1 - z0);
      const strut = new THREE.Mesh(new THREE.BoxGeometry(0.028, 0.032, len), harpMat);
      strut.position.set((x0 + x1) * 0.5, BODY_Y + 0.238, (z0 + z1) * 0.5);
      strut.rotation.y = Math.atan2(x1 - x0, z1 - z0);
      g.add(strut);
    }

    // Hitch-pin crimson felt braid derived directly from the inner rim contour (zero clipping!)
    const braid2D = createGrandShape(0.115).getPoints(34);
    const feltCurvePts = braid2D
      .filter((pt) => pt.y > -0.18)
      .map((pt) => new THREE.Vector3(pt.x, BODY_Y + 0.244, -pt.y));
    if (feltCurvePts.length >= 4) {
      const braidGeo = new THREE.TubeGeometry(new THREE.CatmullRomCurve3(feltCurvePts), 32, 0.013, 6, false);
      g.add(new THREE.Mesh(braidGeo, feltMat));
    }

    // Tuning pin matrix block along front interior
    const pinMat = new THREE.MeshStandardMaterial({ color: 0xc2c8d2, metalness: 0.9, roughness: 0.22 });
    const pinGeo = new THREE.CylinderGeometry(0.0045, 0.0045, 0.03, 6);
    const pins = new THREE.InstancedMesh(pinGeo, pinMat, 96);
    const pm = new THREE.Matrix4();
    for (let i = 0; i < 96; i++) {
      const col = i % 32, row = Math.floor(i / 32);
      pm.makeTranslation(-0.60 + col * 0.038, BODY_Y + 0.252, 0.30 + row * 0.028);
      pins.setMatrixAt(i, pm);
    }
    pins.layers.set(LAYER_DETAIL);
    g.add(pins);

    // Steel treble strings & overstrung wound-copper bass strings
    const steelPos = [], copperPos = [];
    for (let i = 0; i < 30; i++) {
      const t = i / 29;
      const x0 = lerp(-0.22, 0.60, t);
      const z0 = 0.28;
      const x1 = lerp(-0.34, 0.52, t);
      const z1 = lerp(-0.96, -0.12, Math.pow(t, 1.25));
      steelPos.push(x0, BODY_Y + 0.252, z0, x1, BODY_Y + 0.252, z1);
    }
    for (let i = 0; i < 14; i++) {
      const t = i / 13;
      const x0 = lerp(-0.64, -0.26, t);
      const z0 = 0.26;
      const x1 = lerp(-0.16, 0.22, t);
      const z1 = lerp(-0.98, -0.64, t);
      copperPos.push(x0, BODY_Y + 0.268, z0, x1, BODY_Y + 0.268, z1);
    }
    const steelGeo = new THREE.BufferGeometry();
    steelGeo.setAttribute('position', new THREE.Float32BufferAttribute(steelPos, 3));
    const steelLines = new THREE.LineSegments(steelGeo, new THREE.LineBasicMaterial({ color: 0xe2e8f2, transparent: true, opacity: 0.78 }));
    steelLines.layers.set(LAYER_DETAIL);
    g.add(steelLines);

    const copperGeo = new THREE.BufferGeometry();
    copperGeo.setAttribute('position', new THREE.Float32BufferAttribute(copperPos, 3));
    const copperLines = new THREE.LineSegments(copperGeo, new THREE.LineBasicMaterial({ color: 0xd48e54, transparent: true, opacity: 0.88 }));
    copperLines.layers.set(LAYER_DETAIL);
    g.add(copperLines);

    // 4. Keybed shelf, sculpted curved cheek blocks, front keyslip & gold logo fallboard
    const keybed = new THREE.Mesh(new THREE.BoxGeometry(1.52, 0.085, 0.44), ebonyMat);
    keybed.position.set(0, BODY_Y + 0.04, 0.72);
    keybed.castShadow = true; keybed.receiveShadow = true;
    g.add(keybed);

    // Cheek blocks left & right with subtle front curve
    for (const side of [-1, 1]) {
      const cheek = new THREE.Mesh(new THREE.BoxGeometry(0.115, 0.16, 0.42), ebonyMat);
      cheek.position.set(side * 0.70, BODY_Y + 0.15, 0.72);
      cheek.castShadow = true; cheek.receiveShadow = true;
      g.add(cheek);
      const cheekCap = new THREE.Mesh(new THREE.CylinderGeometry(0.056, 0.056, 0.115, 16), ebonyMat);
      cheekCap.rotation.z = Math.PI / 2;
      cheekCap.position.set(side * 0.70, BODY_Y + 0.17, 0.88);
      g.add(cheekCap);
    }

    // Front keyslip lip
    const slip = new THREE.Mesh(new THREE.BoxGeometry(1.28, 0.036, 0.025), ebonyMat);
    slip.position.set(0, BODY_Y + 0.088, 0.925);
    g.add(slip);

    // Vertical fallboard behind keys with inlaid brass "INFINITE" plate
    const fallboard = new THREE.Mesh(new THREE.BoxGeometry(1.29, 0.15, 0.03), ebonyMat);
    fallboard.position.set(0, BODY_Y + 0.185, 0.62);
    fallboard.rotation.x = -0.18;
    g.add(fallboard);

    const logoPlate = new THREE.Mesh(
      new THREE.PlaneGeometry(0.24, 0.058),
      new THREE.MeshStandardMaterial({ map: this.ptex.logoPlate, roughness: 0.25, metalness: 0.45, emissive: 0x3b2c12, emissiveIntensity: 0.35 })
    );
    logoPlate.position.set(0, BODY_Y + 0.185, 0.637);
    logoPlate.rotation.x = -0.18;
    g.add(logoPlate);

    // Warm crimson felt strip nestled right behind the 88 keys
    const keyFelt = new THREE.Mesh(new THREE.BoxGeometry(1.27, 0.012, 0.02), feltMat);
    keyFelt.position.set(0, BODY_Y + 0.118, 0.648);
    g.add(keyFelt);

    // 5. 88 individually articulated keys (52 white + 36 black)
    const IS_BLACK = [0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0];
    const WHITE_COUNT = 52;
    const kbWidth = 1.248;
    const whiteW = kbWidth / WHITE_COUNT;
    const whiteGeo = new THREE.BoxGeometry(whiteW * 0.92, 0.026, 0.26);
    whiteGeo.translate(0, -0.013, 0.13);   // pivot at back rail
    const blackGeo = new THREE.BoxGeometry(whiteW * 0.56, 0.032, 0.165);
    blackGeo.translate(0, 0.01, 0.082);

    let wIdx = 0;
    for (let i = 0; i < 88; i++) {
      const midi = 21 + i;
      const pc = midi % 12;
      const isBlack = IS_BLACK[pc] === 1;
      const pivot = new THREE.Group();
      let mat;
      if (!isBlack) {
        mat = ivoryMat.clone();
        const x = -kbWidth * 0.5 + (wIdx + 0.5) * whiteW;
        pivot.position.set(x, BODY_Y + 0.116, 0.648);
        const mesh = new THREE.Mesh(whiteGeo, mat);
        mesh.receiveShadow = true;
        pivot.add(mesh);
        wIdx++;
      } else {
        mat = ebonySatinMat.clone();
        const x = -kbWidth * 0.5 + wIdx * whiteW;
        pivot.position.set(x, BODY_Y + 0.125, 0.648);
        const mesh = new THREE.Mesh(blackGeo, mat);
        pivot.add(mesh);
      }
      g.add(pivot);
      this.pianoKeys[i] = { pivot, mat, isBlack };
    }

    // 6. Sculpted music desk & softly illuminated ivory sheet music
    const deskGroup = new THREE.Group();
    deskGroup.position.set(0, BODY_Y + 0.30, 0.48);
    deskGroup.rotation.x = -0.34;
    const deskBack = new THREE.Mesh(new THREE.BoxGeometry(0.86, 0.28, 0.018), ebonyMat);
    deskBack.position.y = 0.14;
    deskBack.castShadow = true;
    deskGroup.add(deskBack);
    const deskLip = new THREE.Mesh(new THREE.BoxGeometry(0.92, 0.02, 0.07), ebonyMat);
    deskLip.position.set(0, 0.008, 0.032);
    deskGroup.add(deskLip);
    const musicPages = new THREE.Mesh(new THREE.PlaneGeometry(0.56, 0.27), sheetMat);
    musicPages.position.set(0, 0.15, 0.012);
    deskGroup.add(musicPages);
    g.add(deskGroup);

    // 7. Hinged open concert grand lid + front flap + brass prop stick
    this.lidGroup = new THREE.Group();
    this.lidGroup.position.set(-0.76, BODY_Y + RIM_H + 0.022, 0); // hinge strictly on straight bass spine
    this.lidGroup.rotation.z = 0.56;  // graceful ~32° concert open angle
    const lidGeo = new THREE.ExtrudeGeometry(createGrandShape(-0.012), {
      depth: 0.026, bevelEnabled: true, bevelThickness: 0.009, bevelSize: 0.009,
      bevelSegments: 3, curveSegments: 36
    });
    lidGeo.rotateX(-Math.PI / 2);
    const lidMesh = new THREE.Mesh(lidGeo, ebonyMat);
    lidMesh.position.x = 0.76;
    lidMesh.castShadow = true; lidMesh.receiveShadow = true;
    this.lidGroup.add(lidMesh);
    g.add(this.lidGroup);

    // 3 Brass hinges along straight spine
    for (const hz of [-0.62, -0.08, 0.38]) {
      const hinge = new THREE.Mesh(new THREE.CylinderGeometry(0.012, 0.012, 0.085, 8), brassMat);
      hinge.rotation.x = Math.PI / 2;
      hinge.position.set(-0.762, BODY_Y + RIM_H + 0.022, hz);
      g.add(hinge);
    }

    // Tapered brass lid prop stick anchored from inner treble rim to open lid underside
    const pBase = new THREE.Vector3(0.62, BODY_Y + RIM_H, 0.14);
    const pTopLocal = new THREE.Vector3(0.62 + 0.76, 0.0, 0.14);
    const pTop = pTopLocal.clone().applyAxisAngle(new THREE.Vector3(0, 0, 1), 0.56).add(this.lidGroup.position);
    const propLen = pBase.distanceTo(pTop);
    const prop = new THREE.Mesh(new THREE.CylinderGeometry(0.008, 0.013, propLen, 10), brassMat);
    prop.position.copy(pBase).lerp(pTop, 0.5);
    prop.quaternion.setFromUnitVectors(new THREE.Vector3(0, 1, 0), pTop.clone().sub(pBase).normalize());
    g.add(prop);

    // 8. Three sculpted tapered legs with brass ferrule cups & twin-wheel casters
    const addLeg = (x, z) => {
      const leg = new THREE.Group();
      leg.position.set(x, 0, z);
      // Caster wheel assembly grounded firmly at y = 0
      const wheel = new THREE.Mesh(new THREE.CylinderGeometry(0.032, 0.032, 0.024, 14), brassMat);
      wheel.rotation.z = Math.PI / 2;
      wheel.position.set(0, 0.032, 0);
      leg.add(wheel);
      const fork = new THREE.Mesh(new THREE.CylinderGeometry(0.032, 0.022, 0.055, 12), brassMat);
      fork.position.y = 0.068;
      leg.add(fork);
      // Brass cup ferrule
      const cup = new THREE.Mesh(new THREE.CylinderGeometry(0.044, 0.032, 0.065, 12), brassMat);
      cup.position.y = 0.12;
      leg.add(cup);
      // Tapered fluted ebony column
      const shaft = new THREE.Mesh(new THREE.CylinderGeometry(0.064, 0.042, BODY_Y - 0.15, 10), ebonyMat);
      shaft.position.y = 0.15 + (BODY_Y - 0.15) * 0.5;
      shaft.castShadow = true;
      leg.add(shaft);
      // Square capital block beneath rim
      const cap = new THREE.Mesh(new THREE.BoxGeometry(0.14, 0.07, 0.14), ebonyMat);
      cap.position.y = BODY_Y - 0.015;
      leg.add(cap);
      // Soft contact shadow pad under caster
      const ao = new THREE.Mesh(new THREE.PlaneGeometry(0.32, 0.32).rotateX(-Math.PI / 2),
        new THREE.MeshBasicMaterial({ map: this.ptex.aoBlob, transparent: true, opacity: 0.72, depthWrite: false }));
      ao.position.y = 0.003;
      leg.add(ao);
      g.add(leg);
    };
    addLeg(-0.62, 0.72);
    addLeg(0.62, 0.72);
    addLeg(-0.18, -0.96);

    // 9. Pedal lyre with twin pillars, diagonal stays & 3 curved gleaming brass pedals
    const lyre = new THREE.Group();
    lyre.position.set(0, 0, 0.52);
    for (const sx of [-0.11, 0.11]) {
      const col = new THREE.Mesh(new THREE.CylinderGeometry(0.022, 0.018, BODY_Y - 0.12, 10), ebonyMat);
      col.position.set(sx, 0.14 + (BODY_Y - 0.12) * 0.5, 0);
      lyre.add(col);
      // Brass pedal rod
      const rod = new THREE.Mesh(new THREE.CylinderGeometry(0.005, 0.005, BODY_Y - 0.14, 6), brassMat);
      rod.position.set(sx * 0.65, 0.14 + (BODY_Y - 0.14) * 0.5, -0.02);
      lyre.add(rod);
      // Rear diagonal stay brace anchored cleanly between lyre box & belly underside
      const s0 = new THREE.Vector3(sx, 0.16, -0.02);
      const s1 = new THREE.Vector3(sx, BODY_Y + 0.015, -0.44);
      const stayLen = s0.distanceTo(s1);
      const stay = new THREE.Mesh(new THREE.CylinderGeometry(0.008, 0.008, stayLen, 8), ebonyMat);
      stay.position.copy(s0).lerp(s1, 0.5);
      stay.quaternion.setFromUnitVectors(new THREE.Vector3(0, 1, 0), s1.clone().sub(s0).normalize());
      lyre.add(stay);
    }
    const lyreBox = new THREE.Mesh(new THREE.BoxGeometry(0.28, 0.11, 0.10), ebonyMat);
    lyreBox.position.y = 0.11;
    lyre.add(lyreBox);
    // 3 brass pedals
    for (const px of [-0.075, 0, 0.075]) {
      const pedal = new THREE.Mesh(new THREE.BoxGeometry(0.028, 0.014, 0.15), brassMat);
      pedal.position.set(px, 0.09, 0.09);
      pedal.rotation.x = 0.12;
      lyre.add(pedal);
    }
    g.add(lyre);

    // 10. Concert piano bench tucked gracefully before the keys
    const bench = new THREE.Group();
    bench.position.set(0, 0, 1.38);
    const frame = new THREE.Mesh(new THREE.BoxGeometry(0.76, 0.065, 0.36), ebonyMat);
    frame.position.y = 0.45;
    frame.castShadow = true;
    bench.add(frame);
    const cushion = new THREE.Mesh(new THREE.BoxGeometry(0.78, 0.055, 0.38), leatherMat);
    cushion.position.y = 0.505;
    cushion.castShadow = true; cushion.receiveShadow = true;
    bench.add(cushion);
    for (const [bx, bz] of [[-0.33, -0.13], [0.33, -0.13], [-0.33, 0.13], [0.33, 0.13]]) {
      const bleg = new THREE.Mesh(new THREE.CylinderGeometry(0.024, 0.016, 0.45, 8), ebonyMat);
      bleg.position.set(bx, 0.225, bz);
      bleg.castShadow = true;
      bench.add(bleg);
      const bfoot = new THREE.Mesh(new THREE.CylinderGeometry(0.017, 0.016, 0.035, 8), brassMat);
      bfoot.position.set(bx, 0.0175, bz);
      bench.add(bfoot);
    }
    const benchAO = new THREE.Mesh(new THREE.PlaneGeometry(1.05, 0.62).rotateX(-Math.PI / 2),
      new THREE.MeshBasicMaterial({ map: this.ptex.aoBlob, transparent: true, opacity: 0.65, depthWrite: false }));
    benchAO.position.y = 0.003;
    bench.add(benchAO);
    g.add(bench);

    // 11. Warm brass hurricane lantern beside the piano left cheek casting warm amber key contrast
    const lantern = new THREE.Group();
    lantern.position.set(-1.12, 0, 0.72);
    const lBase = new THREE.Mesh(new THREE.CylinderGeometry(0.11, 0.13, 0.05, 16), brassMat);
    lBase.position.y = 0.025;
    lantern.add(lBase);
    const lStem = new THREE.Mesh(new THREE.CylinderGeometry(0.022, 0.032, 0.24, 12), brassMat);
    lStem.position.y = 0.16;
    lantern.add(lStem);
    const lCup = new THREE.Mesh(new THREE.CylinderGeometry(0.105, 0.075, 0.04, 16), brassMat);
    lCup.position.y = 0.29;
    lantern.add(lCup);
    // Glowing candle flame core + frosted glass chimney
    const glassMat = new THREE.MeshPhysicalMaterial({
      color: 0xffeed6, transparent: true, opacity: 0.26, roughness: 0.18, metalness: 0,
      transmission: 0.35, side: THREE.DoubleSide
    });
    const chimney = new THREE.Mesh(new THREE.CylinderGeometry(0.088, 0.088, 0.22, 16, 1, true), glassMat);
    chimney.position.y = 0.42;
    lantern.add(chimney);
    this.flameMat = new THREE.MeshBasicMaterial({ color: 0xffdd9c });
    const flame = new THREE.Mesh(new THREE.SphereGeometry(0.026, 10, 10), this.flameMat);
    flame.scale.set(0.8, 1.55, 0.8);
    flame.position.y = 0.40;
    lantern.add(flame);
    // Warm additive lantern halo sprite
    this.lanternGlow = new THREE.Sprite(new THREE.SpriteMaterial({
      map: this.ptex.softGlow, color: 0xffa852, transparent: true, opacity: 0.52,
      blending: THREE.AdditiveBlending, depthWrite: false
    }));
    this.lanternGlow.position.y = 0.42;
    this.lanternGlow.scale.set(1.5, 1.5, 1);
    lantern.add(this.lanternGlow);
    // Brass top cap ring
    const lTop = new THREE.Mesh(new THREE.TorusGeometry(0.088, 0.008, 8, 20), brassMat);
    lTop.rotation.x = Math.PI / 2;
    lTop.position.y = 0.53;
    lantern.add(lTop);
    // Soft radial contact shadow under the brass lantern base
    const lanternAO = new THREE.Mesh(new THREE.PlaneGeometry(0.42, 0.42).rotateX(-Math.PI / 2),
      new THREE.MeshBasicMaterial({ map: this.ptex.aoBlob, transparent: true, opacity: 0.68, depthWrite: false }));
    lanternAO.position.y = 0.003;
    lantern.add(lanternAO);
    g.add(lantern);

    // Subtle warm point light illuminating the keys, gold harp, crimson felt & wet slate
    this.lampLight = new THREE.PointLight(MODES.midnight.lampColor, MODES.midnight.lampPower, 13, 1.9);
    this.lampLight.position.set(-0.62, 1.38, 0.85);
    g.add(this.lampLight);

    // Dedicated gentle music-desk fill so ivory keys & strings shimmer without blowing out sheet music
    this.deskLight = new THREE.PointLight(0xffcb88, 1.15, 4.4, 2.2);
    this.deskLight.position.set(0.18, 1.24, 0.68);
    g.add(this.deskLight);

    this.pianoGroup = g;
    this.scene.add(g);
  }

  /* ---------- trees: scanned conifers baked to cards with atmospheric ridge rim ---------- */

  _buildTrees() {
    const cells = 6;
    const pos = [], uv = [], nor = [], idx = [];
    const addCard = (ax, az) => {
      for (const flip of [1, -1]) {
        const base = pos.length / 3;
        for (const [u, v] of [[0, 0], [1, 0], [1, 1], [0, 1]]) {
          const s = (u - 0.5);
          pos.push(ax * s, v, az * s);
          uv.push(u, v);
          const n = new THREE.Vector3(ax * s * 1.4, 0.55, az * s * 1.4).normalize();
          nor.push(n.x, n.y, n.z);
        }
        if (flip > 0) idx.push(base, base + 1, base + 2, base, base + 2, base + 3);
        else idx.push(base, base + 2, base + 1, base, base + 3, base + 2);
      }
    };
    addCard(1, 0);
    addCard(0.5, 0.866);
    addCard(-0.5, 0.866);
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
    geo.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
    geo.setAttribute('normal', new THREE.Float32BufferAttribute(nor, 3));
    geo.setIndex(idx);

    const rnd = mulberry(21);
    const spots = [];
    let guard = 0;
    while (spots.length < 3200 && guard++ < 70000) {
      const x = (rnd() - 0.5) * (WORLD - 8), z = (rnd() - 0.5) * (WORLD - 8);
      const h = this._terrainOnlyHeight(x, z);
      if (h < 0.75) continue;
      const r = Math.hypot(x - HOME.x, z - 12);
      if (r < 19 + fbm(x * 0.07, z * 0.07) * 10) continue;
      if (Math.abs(x) < 13 && z < 14 && z > -14) continue;
      let p = 0.2 + 0.8 * smooth(0.36, 0.58, fbm(x * 0.03 + 11, z * 0.03 + 5));
      if (r < 46) p *= 0.4;
      if (rnd() > p) continue;
      spots.push([x, h, z]);
    }
    guard = 0;
    let belt = 0;
    while (belt < 1300 && guard++ < 35000) {
      const a = rnd() * Math.PI * 2, r = 50 + Math.pow(rnd(), 1.6) * 34;
      const x = LAKE.x + Math.cos(a) * r * 1.35, z = LAKE.z + Math.sin(a) * r;
      const h = this._terrainOnlyHeight(x, z);
      if (h < 0.8 || z > -6) continue;
      spots.push([x, h, z]);
      belt++;
    }

    const mat = new THREE.MeshStandardMaterial({
      map: this.tex.trees,
      alphaTest: 0.3,
      roughness: 0.94,
      metalness: 0,
      envMapIntensity: 0.42,
      color: 0x5c725e
    });
    mat.alphaToCoverage = true;
    this.tex.trees.anisotropy = 4;
    const u = this.uniforms;
    mat.onBeforeCompile = (shader) => {
      shader.uniforms.uTime = u.uTime;
      shader.uniforms.uWind = u.uWind;
      shader.vertexShader = shader.vertexShader
        .replace('#include <common>', '#include <common>\nattribute float aCell;\nuniform float uTime;\nuniform float uWind;\nvarying float vTreeH;')
        .replace('#include <uv_vertex>', `#include <uv_vertex>\nvMapUv = vec2( ( clamp( uv.x, 0.01, 0.99 ) + aCell ) / ${cells}.0, uv.y );`)
        .replace('#include <begin_vertex>', [
          '#include <begin_vertex>',
          'vTreeH = uv.y;',
          'float sway = sin( uTime * 0.65 + aCell * 1.7 + instanceMatrix[3].x * 0.05 ) * 0.014 * ( 0.4 + uWind ) * uv.y * uv.y;',
          'transformed.x += sway; transformed.z += sway * 0.6;'
        ].join('\n'));
      shader.fragmentShader = shader.fragmentShader
        .replace('#include <common>', '#include <common>\nvarying float vTreeH;')
        .replace('#include <alphatest_fragment>', 'diffuseColor.a = min( 1.0, diffuseColor.a * 2.2 );\n#include <alphatest_fragment>')
        .replace('#include <color_fragment>', '#include <color_fragment>\ndiffuseColor.rgb *= mix( 0.45, 1.15, smoothstep( 0.0, 0.85, vTreeH ) );');
    };

    const mesh = new THREE.InstancedMesh(geo, mat, spots.length);
    const cell = new Float32Array(spots.length);
    const m = new THREE.Matrix4(), q = new THREE.Quaternion(), s = new THREE.Vector3(), p = new THREE.Vector3();
    const up = new THREE.Vector3(0, 1, 0), col = new THREE.Color();
    spots.forEach(([x, h, z], i) => {
      const height = 7 + Math.pow(rnd(), 1.5) * 12;
      q.setFromAxisAngle(up, rnd() * Math.PI);
      s.set(height * 0.56, height, height * 0.56);
      p.set(x, h - 0.25, z);
      mesh.setMatrixAt(i, m.compose(p, q, s));
      cell[i] = Math.floor(rnd() * cells);
      const shade = 0.68 + rnd() * 0.48;
      mesh.setColorAt(i, col.setRGB(shade, shade * (0.95 + rnd() * 0.1), shade * 0.96));
    });
    geo.setAttribute('aCell', new THREE.InstancedBufferAttribute(cell, 1));
    mesh.frustumCulled = false;
    this.scene.add(mesh);
    this.trees = mesh;
  }

  /* ---------- rocks (wet waterline band), ferns, tufts ---------- */

  _buildScatter() {
    const rnd = mulberry(7);
    const m = new THREE.Matrix4(), q = new THREE.Quaternion(), s = new THREE.Vector3(), p = new THREE.Vector3();
    const e = new THREE.Euler();

    const scatter = (root, perMesh, place, opts = {}) => {
      const meshes = [];
      root.traverse((o) => { if (o.isMesh) meshes.push(o); });
      for (const src of meshes) {
        const geo = src.geometry.clone();
        geo.computeBoundingBox();
        const minY = geo.boundingBox.min.y;
        const mat = src.material.clone();
        if (opts.wetRocks) {
          mat.onBeforeCompile = (shader) => {
            shader.vertexShader = shader.vertexShader
              .replace('#include <common>', '#include <common>\nvarying float vRockY;')
              .replace('#include <begin_vertex>', '#include <begin_vertex>\nvec4 rwp = modelMatrix * instanceMatrix * vec4( transformed, 1.0 );\nvRockY = rwp.y;');
            shader.fragmentShader = shader.fragmentShader
              .replace('#include <common>', '#include <common>\nvarying float vRockY;')
              .replace('#include <map_fragment>', '#include <map_fragment>\nfloat wetBand = 1.0 - smoothstep( 0.0, 0.42, vRockY );\ndiffuseColor.rgb *= mix( 1.0, 0.42, wetBand );')
              .replace('#include <roughnessmap_fragment>', '#include <roughnessmap_fragment>\nfloat wB = 1.0 - smoothstep( 0.0, 0.42, vRockY );\nroughnessFactor = mix( roughnessFactor, 0.18, wB );');
          };
        }
        const inst = new THREE.InstancedMesh(geo, mat, perMesh);
        let n = 0, guard = 0;
        while (n < perMesh && guard++ < perMesh * 60) {
          const spot = place();
          if (!spot) continue;
          const [x, z, scale] = spot;
          const h = this._terrainOnlyHeight(x, z);
          e.set(opts.tilt ? (rnd() - 0.5) * 0.45 : 0, rnd() * Math.PI * 2, opts.tilt ? (rnd() - 0.5) * 0.45 : 0);
          q.setFromEuler(e);
          s.setScalar(scale);
          p.set(x, h - minY * scale - (opts.sink || 0) * scale, z);
          inst.setMatrixAt(n++, m.compose(p, q, s));
        }
        inst.count = n;
        inst.castShadow = !!opts.shadow;
        inst.receiveShadow = !!opts.shadow;
        inst.frustumCulled = false;
        if (opts.detail) inst.layers.set(LAYER_DETAIL);
        this.scene.add(inst);
      }
    };

    const rocks = this.models.rock_moss_set_01;
    if (rocks) {
      scatter(rocks, 18, () => {
        const x = (rnd() - 0.5) * 140, z = -70 + rnd() * 105;
        if (Math.hypot(x - PIANO.x, z - PIANO.z) < 4.5) return null; // keep plinth clear
        if (Math.abs(x) < 2.4 && z > -2 && z < 8) return null;       // keep camera corridor open
        const h = this._terrainOnlyHeight(x, z);
        const nearShore = h > -0.45 && h < 0.95;
        const meadow = h > 0.95 && rnd() < 0.05 && Math.hypot(x - HOME.x, z - 12) < 60;
        if (!nearShore && !meadow) return null;
        return [x, z, 0.22 + Math.pow(rnd(), 2.2) * 1.15];
      }, { tilt: true, shadow: true, sink: 0.34, wetRocks: true });
    }

    const ferns = this.models.fern_02;
    if (ferns) {
      ferns.traverse((o) => { if (o.isMesh) { o.material.alphaTest = 0.5; o.material.side = THREE.DoubleSide; } });
      scatter(ferns, 64, () => {
        const a = rnd() * Math.PI * 2, r = 6 + Math.pow(rnd(), 0.8) * 48;
        const x = HOME.x + Math.cos(a) * r, z = 12 + Math.sin(a) * r;
        if (Math.abs(x) < 2.5 && z > 0 && z < 10) return null;
        if (this._terrainOnlyHeight(x, z) < 1.0) return null;
        if (fbm(x * 0.08 + 3, z * 0.08) < 0.5) return null;
        return [x, z, 0.9 + rnd() * 1.25];
      }, { detail: true });
    }

    const tufts = this.models.shrub_03;
    if (tufts) {
      tufts.traverse((o) => { if (o.isMesh) { o.material.alphaTest = 0.5; o.material.side = THREE.DoubleSide; } });
      scatter(tufts, 76, () => {
        const a = rnd() * Math.PI * 2, r = 3 + Math.pow(rnd(), 0.7) * 38;
        const x = HOME.x + Math.cos(a) * r, z = 12 + Math.sin(a) * r;
        if (Math.abs(x) < 2.5 && z > 0 && z < 10) return null;
        if (this._terrainOnlyHeight(x, z) < 0.72) return null;
        return [x, z, 1.35 + rnd() * 1.75];
      }, { detail: true });
    }
  }

  /* ---------- delicate flanking shoreline reeds framing the lake ---------- */

  _buildReeds() {
    const rnd = mulberry(314);
    const stalks = [];
    const clusters = [
      [-5.6, 0.4, 24], [-7.4, -0.6, 20], [-9.2, -1.8, 18],
      [4.6, 0.6, 24], [6.8, -0.4, 22], [8.8, -1.6, 18]
    ];
    for (const [cx, cz, cnt] of clusters) {
      for (let i = 0; i < cnt; i++) {
        const a = rnd() * Math.PI * 2, r = Math.pow(rnd(), 0.7) * 1.35;
        const x = cx + Math.cos(a) * r, z = cz + Math.sin(a) * r;
        const h = this._terrainOnlyHeight(x, z);
        if (h < -0.7 || h > 0.65) continue;
        stalks.push([x, h - 0.1, z, 1.15 + rnd() * 0.95, rnd() * Math.PI * 2, (rnd() - 0.5) * 0.25]);
      }
    }
    const geo = new THREE.CylinderGeometry(0.008, 0.018, 1.0, 5);
    geo.translate(0, 0.5, 0);
    const mat = new THREE.MeshStandardMaterial({ color: 0x3b4d32, roughness: 0.78, metalness: 0.0 });
    const mesh = new THREE.InstancedMesh(geo, mat, stalks.length);
    const headGeo = new THREE.CylinderGeometry(0.022, 0.022, 0.14, 6);
    headGeo.translate(0, 0.88, 0);
    const headMat = new THREE.MeshStandardMaterial({ color: 0x3b2416, roughness: 0.92, metalness: 0.0 });
    const heads = new THREE.InstancedMesh(headGeo, headMat, Math.floor(stalks.length * 0.45));
    const m = new THREE.Matrix4(), q = new THREE.Quaternion(), s = new THREE.Vector3(), p = new THREE.Vector3();
    const e = new THREE.Euler();
    let hCount = 0;
    stalks.forEach(([x, y, z, ht, ry, lean], i) => {
      e.set(lean, ry, lean * 0.5);
      q.setFromEuler(e);
      s.set(1, ht, 1);
      p.set(x, y, z);
      mesh.setMatrixAt(i, m.compose(p, q, s));
      if (i % 2 === 0 && hCount < heads.count) {
        heads.setMatrixAt(hCount++, m.compose(p, q, s));
      }
    });
    heads.count = hCount;
    mesh.castShadow = false;
    this.scene.add(mesh, heads);
  }

  /* ---------- tapered wind-swept grass (64k desktop / 32k mobile) ---------- */

  _buildGrass() {
    const BLADES = this.small ? 32000 : 64000, PATCH = 38, SEGS = 3;
    const base = new THREE.BufferGeometry();
    const pos = [], idx = [];
    for (let i = 0; i <= SEGS; i++) {
      const t = i / SEGS;
      if (i < SEGS) pos.push(-0.5, t, 0, 0.5, t, 0);
      else pos.push(0, t, 0);
    }
    for (let i = 0; i < SEGS - 1; i++) {
      const a = i * 2;
      idx.push(a, a + 1, a + 2, a + 1, a + 3, a + 2);
    }
    const last = (SEGS - 1) * 2;
    idx.push(last, last + 1, last + 2);
    base.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
    base.setIndex(idx);

    const geo = new THREE.InstancedBufferGeometry();
    geo.index = base.index;
    geo.attributes.position = base.attributes.position;
    geo.instanceCount = BLADES;
    const off = new Float32Array(BLADES * 2), rand = new Float32Array(BLADES * 4);
    const rnd = mulberry(3);
    for (let i = 0; i < BLADES; i++) {
      off[i * 2] = rnd() * PATCH; off[i * 2 + 1] = rnd() * PATCH;
      rand[i * 4] = rnd(); rand[i * 4 + 1] = rnd(); rand[i * 4 + 2] = rnd(); rand[i * 4 + 3] = rnd();
    }
    geo.setAttribute('aOffset', new THREE.InstancedBufferAttribute(off, 2));
    geo.setAttribute('aRand', new THREE.InstancedBufferAttribute(rand, 4));

    const u = this.uniforms;
    const mat = new THREE.ShaderMaterial({
      side: THREE.DoubleSide,
      uniforms: {
        uTime: u.uTime, uWind: u.uWind, uCam: u.uCam, uSunDir: u.uSunDir, uSunColor: u.uSunColor,
        uAmbient: u.uAmbient, uFogColor: u.uFogColor, uFogDensity: u.uFogDensity,
        uHeight: { value: this.heightTex }, uTint: { value: this.tex.grassDiff },
        uPatch: { value: PATCH }, uWorld: { value: WORLD }, uGrid: { value: SEG }
      },
      vertexShader: `
        attribute vec2 aOffset;
        attribute vec4 aRand;
        uniform float uTime, uWind, uPatch, uWorld, uGrid;
        uniform vec3 uCam;
        uniform sampler2D uHeight;
        varying float vT;
        varying vec3 vNormal;
        varying vec3 vWorld;
        varying vec2 vRand;
        float texel( vec2 ij ) { return texture2D( uHeight, ( ij + 0.5 ) / ( uGrid + 1.0 ) ).r; }
        float groundAt( vec2 xz ) {
          vec2 g = clamp( ( xz / uWorld + 0.5 ) * uGrid, 0.0, uGrid - 0.001 );
          vec2 i = floor( g ), f = g - i;
          float a = texel( i ), b = texel( i + vec2( 1.0, 0.0 ) ), c = texel( i + vec2( 0.0, 1.0 ) ), d = texel( i + vec2( 1.0 ) );
          return mix( mix( a, b, f.x ), mix( c, d, f.x ), f.y );
        }
        void main() {
          vec2 base = mod( aOffset - uCam.xz, uPatch ) - 0.5 * uPatch + uCam.xz;
          float dist = length( base - uCam.xz );
          float ground = groundAt( base );
          // Keep only the immediate shoreline step-in gently trimmed so the reflection stays clean
          float pathClear = smoothstep( 0.45, 2.0, abs( base.x - 0.25 ) ) + smoothstep( 3.6, 1.6, base.y );
          float keep = ( 1.0 - smoothstep( uPatch * 0.34, uPatch * 0.49, dist ) )
                     * smoothstep( 0.42, 0.92, ground )
                     * step( abs( base.x ), uWorld * 0.49 ) * step( abs( base.y ), uWorld * 0.49 );
          float clump = 0.55 + 0.45 * sin( base.x * 0.9 + sin( base.y * 0.7 ) * 2.0 ) * sin( base.y * 1.1 );
          float height = ( 0.16 + aRand.y * 0.36 ) * ( 0.65 + 0.52 * clump ) * mix( 0.55, 1.0, clamp( pathClear, 0.0, 1.0 ) ) * keep;
          float t = position.y;
          float ang = aRand.z * 6.2832;
          vec2 side = vec2( cos( ang ), sin( ang ) );
          vec2 lean = vec2( -side.y, side.x );
          float gust = sin( uTime * 1.25 + base.x * 0.35 + base.y * 0.27 ) * 0.5
                     + sin( uTime * 0.58 + base.x * 0.11 - base.y * 0.19 ) * 0.5;
          float bend = ( 0.28 + aRand.w * 0.52 ) * t * t;
          vec2 push = lean * bend + vec2( 0.85, 0.42 ) * gust * uWind * 0.55 * t * t;
          vec3 p = vec3( base.x, ground, base.y );
          p.xz += side * position.x * 0.028 * ( 1.0 - t * 0.78 ) * ( 0.7 + aRand.x * 0.6 );
          p.xz += push * height;
          p.y += t * height * ( 1.0 - 0.38 * length( push ) );
          vT = t;
          vRand = aRand.xy;
          vNormal = normalize( vec3( lean.x * 0.6 + side.x * position.x * 0.8, 0.78, lean.y * 0.6 + side.y * position.x * 0.8 ) );
          vWorld = p;
          gl_Position = projectionMatrix * viewMatrix * vec4( p, 1.0 );
        }`,
      fragmentShader: `
        uniform vec3 uCam, uSunDir, uSunColor, uAmbient, uFogColor;
        uniform float uFogDensity;
        uniform sampler2D uTint;
        varying float vT;
        varying vec3 vNormal;
        varying vec3 vWorld;
        varying vec2 vRand;
        void main() {
          vec3 soil = texture2D( uTint, vWorld.xz * 0.021 ).rgb;
          vec3 root = vec3( 0.014, 0.032, 0.022 );
          vec3 tip = mix( vec3( 0.075, 0.155, 0.08 ), vec3( 0.13, 0.18, 0.10 ), vRand.x * vRand.x );
          vec3 albedo = mix( root, tip, vT * vT ) * ( 0.72 + soil * 2.0 );
          vec3 n = normalize( vNormal );
          float wrap = clamp( dot( n, uSunDir ) * 0.6 + 0.4, 0.0, 1.0 );
          vec3 view = normalize( uCam - vWorld );
          float through = pow( clamp( dot( -view, uSunDir ), 0.0, 1.0 ), 4.2 ) * vT;
          vec3 col = albedo * ( uAmbient + uSunColor * ( wrap + through * 1.9 ) );
          col *= mix( 0.42, 1.0, vT );
          float d = length( vWorld - uCam );
          float fog = 1.0 - exp( -uFogDensity * uFogDensity * d * d );
          gl_FragColor = vec4( mix( col, uFogColor, fog ), 1.0 );
          #include <tonemapping_fragment>
          #include <colorspace_fragment>
        }`
    });
    this.grass = new THREE.Mesh(geo, mat);
    this.grass.frustumCulled = false;
    this.grass.layers.set(LAYER_DETAIL);
    this.scene.add(this.grass);
  }

  /* ---------- drifting lake mist wisps & volumetric moonbeam ---------- */

  _buildMistWisps() {
    this.mistSprites = [];
    const rnd = mulberry(515);
    const mat = new THREE.SpriteMaterial({
      map: this.ptex.softGlow,
      color: MODES.midnight.mistColor,
      transparent: true,
      opacity: MODES.midnight.mistOpacity,
      depthWrite: false,
      blending: THREE.NormalBlending,
      fog: true
    });
    this.mistMat = mat;
    for (let i = 0; i < 16; i++) {
      const sp = new THREE.Sprite(mat);
      const x = (rnd() - 0.5) * 90;
      const z = -12 - rnd() * 56;
      const y = 0.6 + rnd() * 2.1;
      sp.position.set(x, y, z);
      sp.scale.set(18 + rnd() * 24, 3.2 + rnd() * 2.6, 1);
      sp.userData = { baseX: x, speed: 0.25 + rnd() * 0.35, phase: rnd() * 6.28 };
      sp.layers.set(LAYER_DETAIL);
      this.scene.add(sp);
      this.mistSprites.push(sp);
    }
  }

  _buildMoonbeam() {
    // Ultra-subtle volumetric moonlight shaft slanting gently onto the piano dais
    const geo = new THREE.CylinderGeometry(1.8, 6.2, 34, 24, 1, true);
    geo.translate(0, 17, 0);
    const mat = new THREE.ShaderMaterial({
      transparent: true, depthWrite: false, side: THREE.DoubleSide,
      blending: THREE.AdditiveBlending, fog: false,
      uniforms: {
        uTime: this.uniforms.uTime,
        uOpacity: this.uniforms.uBeamOpacity,
        uColor: { value: new THREE.Color(0x9fc2ff) }
      },
      vertexShader: `
        varying vec2 vUv;
        varying vec3 vNormalV;
        varying vec3 vViewDir;
        void main() {
          vUv = uv;
          vec4 mv = modelViewMatrix * vec4( position, 1.0 );
          vNormalV = normalize( normalMatrix * normal );
          vViewDir = normalize( -mv.xyz );
          gl_Position = projectionMatrix * mv;
        }`,
      fragmentShader: `
        uniform float uTime, uOpacity;
        uniform vec3 uColor;
        varying vec2 vUv;
        varying vec3 vNormalV;
        varying vec3 vViewDir;
        void main() {
          float edge = pow( abs( dot( vNormalV, vViewDir ) ), 2.2 );
          float vFade = smoothstep( 0.0, 0.22, vUv.y ) * ( 1.0 - smoothstep( 0.45, 1.0, vUv.y ) );
          float wisp = 0.8 + 0.2 * sin( vUv.x * 12.56 + uTime * 0.22 + vUv.y * 4.0 );
          float a = edge * vFade * wisp * uOpacity;
          gl_FragColor = vec4( uColor * a, a );
        }`
    });
    this.moonbeam = new THREE.Mesh(geo, mat);
    this.moonbeam.position.set(PIANO.x, PLINTH.topY + 0.2, PIANO.z);
    this.moonbeam.layers.set(LAYER_DETAIL);
    this.scene.add(this.moonbeam);
  }

  /* ---------- fireflies, drifting moonlit motes & rain ---------- */

  _buildFireflies() {
    const N = 220, rnd = mulberry(99);
    const pos = new Float32Array(N * 3), seed = new Float32Array(N * 3);
    for (let i = 0; i < N; i++) {
      let x, z, y;
      if (i < 42) {
        // Gentle cluster hovering artistically near the piano & reeds
        const a = rnd() * Math.PI * 2, r = 1.6 + rnd() * 6.5;
        x = PIANO.x + Math.cos(a) * r; z = PIANO.z + Math.sin(a) * r;
        y = 0.5 + rnd() * 2.6;
      } else {
        const a = rnd() * Math.PI * 2, r = 4 + Math.pow(rnd(), 0.7) * 44;
        x = HOME.x + Math.cos(a) * r; z = 6 + Math.sin(a) * r;
        y = Math.max(0.35, this._terrainOnlyHeight(x, z)) + 0.35 + rnd() * 2.2;
      }
      pos[i * 3] = x; pos[i * 3 + 1] = y; pos[i * 3 + 2] = z;
      seed[i * 3] = rnd() * 100; seed[i * 3 + 1] = 0.35 + rnd() * 0.85; seed[i * 3 + 2] = rnd();
    }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.BufferAttribute(pos, 3));
    geo.setAttribute('aSeed', new THREE.BufferAttribute(seed, 3));
    const u = this.uniforms;
    const mat = new THREE.ShaderMaterial({
      transparent: true, depthWrite: false, blending: THREE.AdditiveBlending,
      uniforms: { uTime: u.uTime, uPulse: u.uPulse, uFireflies: u.uFireflies, uScale: { value: 1 } },
      vertexShader: `
        attribute vec3 aSeed;
        uniform float uTime, uPulse, uFireflies, uScale;
        varying float vGlow;
        void main() {
          vec3 p = position;
          float t = uTime * 0.22 * aSeed.y + aSeed.x;
          p.x += sin( t ) * 1.15 + sin( t * 2.1 ) * 0.35;
          p.z += cos( t * 0.8 ) * 1.15;
          p.y += sin( t * 1.6 ) * 0.32;
          float blink = smoothstep( 0.3, 1.0, sin( uTime * ( 0.55 + aSeed.z ) + aSeed.x * 6.0 ) );
          vGlow = ( blink * 0.82 + uPulse * 0.95 * aSeed.z ) * uFireflies;
          vec4 mv = viewMatrix * vec4( p, 1.0 );
          gl_Position = projectionMatrix * mv;
          gl_PointSize = uScale * ( 0.085 + 0.045 * uPulse ) / max( -mv.z, 0.5 );
        }`,
      fragmentShader: `
        varying float vGlow;
        void main() {
          float d = length( gl_PointCoord - 0.5 );
          float a = exp( -d * d * 24.0 ) * vGlow;
          gl_FragColor = vec4( vec3( 1.0, 0.82, 0.38 ) * a * 2.3, a );
          #include <tonemapping_fragment>
          #include <colorspace_fragment>
        }`
    });
    this.fireflies = new THREE.Points(geo, mat);
    this.fireflies.frustumCulled = false;
    this.fireflies.layers.set(LAYER_DETAIL);
    this.scene.add(this.fireflies);
  }

  _buildMotes() {
    const N = 160, rnd = mulberry(808);
    const pos = new Float32Array(N * 3), seed = new Float32Array(N * 2);
    for (let i = 0; i < N; i++) {
      const a = rnd() * Math.PI * 2, r = rnd() * 7.5;
      pos[i * 3] = PIANO.x + Math.cos(a) * r;
      pos[i * 3 + 1] = 0.4 + rnd() * 7.0;
      pos[i * 3 + 2] = PIANO.z + Math.sin(a) * r;
      seed[i * 2] = rnd() * 50;
      seed[i * 2 + 1] = 0.4 + rnd() * 0.8;
    }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.BufferAttribute(pos, 3));
    geo.setAttribute('aSeed', new THREE.BufferAttribute(seed, 2));
    const mat = new THREE.ShaderMaterial({
      transparent: true, depthWrite: false, blending: THREE.AdditiveBlending,
      uniforms: { uTime: this.uniforms.uTime, uMotes: this.uniforms.uMotes, uScale: { value: 1 } },
      vertexShader: `
        attribute vec2 aSeed;
        uniform float uTime, uMotes, uScale;
        varying float vA;
        void main() {
          vec3 p = position;
          p.y += sin( uTime * 0.16 * aSeed.y + aSeed.x ) * 0.65;
          p.x += cos( uTime * 0.12 + aSeed.x * 1.4 ) * 0.8;
          vA = ( 0.25 + 0.35 * sin( uTime * 0.4 + aSeed.x ) ) * uMotes;
          vec4 mv = viewMatrix * vec4( p, 1.0 );
          gl_Position = projectionMatrix * mv;
          gl_PointSize = uScale * 0.032 / max( -mv.z, 0.5 );
        }`,
      fragmentShader: `
        varying float vA;
        void main() {
          float d = length( gl_PointCoord - 0.5 );
          float a = exp( -d * d * 20.0 ) * vA;
          gl_FragColor = vec4( vec3( 0.78, 0.88, 1.0 ) * a * 1.5, a );
        }`
    });
    this.motes = new THREE.Points(geo, mat);
    this.motes.frustumCulled = false;
    this.motes.layers.set(LAYER_DETAIL);
    this.scene.add(this.motes);
  }

  _buildRain() {
    const N = 2200, BOX = 26, rnd = mulberry(5);
    const pos = new Float32Array(N * 6), end = new Float32Array(N * 2);
    for (let i = 0; i < N; i++) {
      const x = rnd() * BOX, y = rnd() * BOX, z = rnd() * BOX;
      pos.set([x, y, z, x, y, z], i * 6);
      end[i * 2] = 0; end[i * 2 + 1] = 1;
    }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.BufferAttribute(pos, 3));
    geo.setAttribute('aEnd', new THREE.BufferAttribute(end, 1));
    const u = this.uniforms;
    const mat = new THREE.ShaderMaterial({
      transparent: true, depthWrite: false,
      uniforms: { uTime: u.uTime, uCam: u.uCam, uRain: u.uRain, uFogColor: u.uFogColor, uBox: { value: BOX } },
      vertexShader: `
        attribute float aEnd;
        uniform float uTime, uBox;
        uniform vec3 uCam;
        varying float vA;
        void main() {
          vec3 p = position;
          p.y -= uTime * 17.0;
          p.x -= uTime * 1.5;
          p = mod( p - uCam, uBox ) - 0.5 * uBox + uCam;
          p.y += aEnd * 0.5; p.x += aEnd * 0.045;
          vA = 1.0 - aEnd * 0.6;
          gl_Position = projectionMatrix * viewMatrix * vec4( p, 1.0 );
        }`,
      fragmentShader: `
        uniform float uRain;
        uniform vec3 uFogColor;
        varying float vA;
        void main() {
          gl_FragColor = vec4( uFogColor * 1.6 + 0.25, vA * 0.34 * uRain );
          #include <tonemapping_fragment>
          #include <colorspace_fragment>
        }`
    });
    this.rain = new THREE.LineSegments(geo, mat);
    this.rain.frustumCulled = false;
    this.rain.layers.set(LAYER_DETAIL);
    this.rain.visible = false;
    this.scene.add(this.rain);
  }

  /* ---------- modes ---------- */

  _applyMode(mode) {
    const c = MODES[mode];
    this.mode = mode;
    const az = (c.sunUV[0] - 0.5) * Math.PI * 2;
    const el = (0.5 - c.sunUV[1]) * Math.PI;
    const want = Math.atan2(-1, 0.20);
    const rot = az - want;
    this.scene.background = this.under ? this.uwBackground : this.tex.sky[mode];
    this.scene.environment = this.env[mode];
    this.scene.backgroundRotation.set(0, rot, 0);
    this.scene.environmentRotation.set(0, rot, 0);
    this.scene.backgroundIntensity = c.background;
    this.scene.environmentIntensity = c.env;

    const dir = new THREE.Vector3(
      Math.cos(el) * Math.cos(want),
      Math.sin(Math.max(el, 0.22)),
      Math.cos(el) * Math.sin(want)
    ).normalize();
    this.sunDir = dir;

    this.light.color.set(c.light);
    this.light.intensity = c.lightPower;
    this.hemi.color.set(c.hemiSky);
    this.hemi.groundColor.set(c.hemiGround);
    this.hemi.intensity = c.hemiPower;
    this.rimLight.color.set(c.rimColor);
    this.rimLight.intensity = c.rimPower;
    if (this.lampLight) {
      this.lampLight.color.set(c.lampColor);
      this.lampLight.intensity = c.lampPower;
    }

    this.scene.fog.color.set(c.fog);
    this.scene.fog.density = c.fogDensity;

    const u = this.uniforms;
    u.uSunDir.value.copy(dir);
    u.uSunColor.value.set(c.light).multiplyScalar(c.lightPower * 0.34);
    u.uAmbient.value.setRGB(...c.grassAmbient);
    u.uFogColor.value.set(c.fog);
    u.uFogDensity.value = c.fogDensity;
    u.uFireflies.value = c.fireflies;
    u.uMoonVisible.value = c.moonVisible;
    u.uStarVisible.value = c.starVisible;
    u.uBeamOpacity.value = c.beamOpacity;
    u.uMotes.value = c.motes;

    if (this.moonGroup) {
      this.moonGroup.position.copy(dir).multiplyScalar(420);
      this.moonGroup.lookAt(0, 0, 0);
      this.moonHaloInner.material.opacity = 0.32 * c.moonVisible + 0.14 * (1 - c.moonVisible);
      this.moonHaloInner.material.color.set(mode === 'midnight' ? 0x9ac0ff : 0xffbe88);
      this.moonHaloOuter.material.opacity = 0.18 * c.moonVisible + 0.08 * (1 - c.moonVisible);
      this.moonHaloOuter.material.color.set(mode === 'midnight' ? 0x3b63a8 : 0xff8c5a);
    }
    if (this.moonbeam) {
      const q = new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0, 1, 0), dir);
      this.moonbeam.quaternion.copy(q);
      this.moonbeam.material.uniforms.uColor.value.set(mode === 'midnight' ? 0x9fc2ff : 0xffbe82);
    }
    if (this.mistMat) {
      this.mistMat.color.set(c.mistColor);
      this.mistMat.opacity = c.mistOpacity;
    }

    const w = this.water.material.uniforms;
    w.sunDirection.value.copy(dir);
    w.sunColor.value.set(c.light);
    w.waterColor.value.set(c.water);
    w.uWaterDeep.value.set(c.waterDeep);
    w.uGlint.value = c.glint;
    w.uLampColor.value.set(c.lampColor);
    w.uLampStrength.value = mode === 'midnight' ? 1.0 : 0.45;
    this.baseExposure = c.exposure;
  }

  setMode(mode) {
    if (!MODES[mode] || (mode === this.mode && !this.pendingMode)) return;
    if (!this.ready) { this.mode = mode; return; }
    this.pendingMode = mode;
    this.fadeTarget = 0;
  }

  getMode() { return this.pendingMode || this.mode; }

  /* ---------- ripples, music and weather ---------- */

  _spawnRipple(x, z, strength = 0.85) {
    const slot = this.ripples[this.rippleIdx % this.ripples.length];
    slot.set(x, z, this.uniforms.uTime.value, strength);
    this.rippleIdx++;
  }

  pulseNote(note) {
    if (!note) return;
    const v = Math.min(1, Math.max(0.1, note.velocity || 0.5));
    const reg = note.register || (note.midi < 48 ? 'bass' : note.midi < 72 ? 'mid' : 'treble');
    this.pulse[reg] = Math.min(1.2, (this.pulse[reg] || 0) + v * 0.72);

    // Trigger 3D piano key dip & subtle warm ivory hammer-glow accent
    if (typeof note.midi === 'number' && note.midi >= 21 && note.midi <= 108) {
      const idx = note.midi - 21;
      this.keyVel[idx] = Math.max(this.keyVel[idx], 0.45 + v * 0.55);
      this.keyPos[idx] = Math.max(this.keyPos[idx], 0.55 + v * 0.45);
      // Spawn concentric water ripple radiating around plinth matching note register
      const pan = ((idx / 87) - 0.5) * 3.8;
      this._spawnRipple(PIANO.x + pan * 0.65, PIANO.z + 1.45 - Math.abs(pan) * 0.2, 0.35 + v * 0.65);
    }
  }

  setWeather(w) {
    if (!w) return;
    if (typeof w.rain === 'number') this.weather.rain = w.rain;
    if (typeof w.wind === 'number') this.weather.wind = w.wind;
  }

  lightning(intensity = 0.8) { this.flash = Math.max(this.flash, intensity); }
  onInteract(cb) { this.interactCb = cb; }

  setDive(on) {
    if (on && this.immersion.swim < 0.5) return;
    this.diveWant = on;
    this.lastInput = performance.now();
  }
  toggleDive() { this.setDive(!this.diveWant); }

  /* ---------- input ---------- */

  _bind() {
    const el = this.renderer.domElement;
    el.style.touchAction = 'none';
    const pointers = new Map();
    let moved = 0, pinch = 0;

    el.addEventListener('pointerdown', (e) => {
      el.setPointerCapture(e.pointerId);
      pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
      moved = 0;
      if (pointers.size === 2) {
        const [a, b] = [...pointers.values()];
        pinch = Math.hypot(a.x - b.x, a.y - b.y);
      }
    });
    el.addEventListener('pointermove', (e) => {
      const p = pointers.get(e.pointerId);
      if (!p) return;
      const dx = e.clientX - p.x, dy = e.clientY - p.y;
      p.x = e.clientX; p.y = e.clientY;
      moved += Math.abs(dx) + Math.abs(dy);
      if (pointers.size === 1) {
        const k = 0.0032 * (this.camera.fov / 50);
        this.cam.yaw += dx * k;
        this.cam.pitch = Math.min(0.9, Math.max(-0.7, this.cam.pitch + dy * k));
      } else if (pointers.size === 2) {
        const [a, b] = [...pointers.values()];
        const d = Math.hypot(a.x - b.x, a.y - b.y);
        this._walk((d - pinch) * 0.03, 0);
        pinch = d;
      }
      this.lastInput = performance.now();
      el.classList.add('is-dragging');
    });
    const up = (e) => {
      if (!pointers.has(e.pointerId)) return;
      pointers.delete(e.pointerId);
      el.classList.remove('is-dragging');
      if (moved < 5 && e.type === 'pointerup' && pointers.size === 0) {
        const spot = this._pick(e.clientX, e.clientY);
        if (spot) {
          this.goal = spot;
          this.marker.position.set(spot.x, Math.max(this.heightAt(spot.x, spot.z), 0) + 0.06, spot.z);
          this.marker.material.opacity = 0.9;
          this.lastInput = performance.now();
        } else if (this.interactCb) {
          this.pulse.treble = 1;
          this.interactCb({ x: e.clientX / el.clientWidth, y: e.clientY / el.clientHeight });
        }
      }
    };
    el.addEventListener('pointerup', up);
    el.addEventListener('pointercancel', up);
    el.addEventListener('wheel', (e) => {
      e.preventDefault();
      this._walk(-e.deltaY * 0.012, 0);
      this.lastInput = performance.now();
    }, { passive: false });

    const WALK = { KeyW: 1, ArrowUp: 1, KeyS: 1, ArrowDown: 1, KeyA: 1, ArrowLeft: 1, KeyD: 1, ArrowRight: 1, ShiftLeft: 1, ShiftRight: 1 };
    window.addEventListener('keydown', (e) => {
      const tag = e.target && e.target.tagName;
      if (tag === 'INPUT' || tag === 'SELECT' || tag === 'TEXTAREA' || e.metaKey || e.ctrlKey) return;
      if (e.code === 'KeyQ') this.setDive(true);
      if (e.code === 'KeyE') this.setDive(false);
      if (WALK[e.code]) { this.keys.add(e.code); this.goal = null; if (e.code.startsWith('Arrow')) e.preventDefault(); }
    });
    window.addEventListener('keyup', (e) => this.keys.delete(e.code));
    window.addEventListener('blur', () => this.keys.clear());

    new ResizeObserver(() => this._resize()).observe(this.container);
  }

  _resize() {
    const w = this.container.clientWidth, h = this.container.clientHeight;
    if (!w || !h) return;
    this.renderer.setSize(w, h);
    this.camera.aspect = w / h;
    this.camera.fov = w < h ? 66 : 50;
    this.restPitch = w < h ? -0.02 : -0.01;
    if (performance.now() - this.lastInput > 9000 && this.reduced) this.cam.pitch = this.restPitch;
    this.camera.updateProjectionMatrix();
  }

  _pick(cx, cy) {
    const r = this.renderer.domElement.getBoundingClientRect();
    this.ray.setFromCamera(new THREE.Vector2(((cx - r.left) / r.width) * 2 - 1, 1 - ((cy - r.top) / r.height) * 2), this.camera);
    const o = this.ray.ray.origin, d = this.ray.ray.direction;
    if (d.y > -0.015) return null;
    for (let t = 1; t < 90; t += 0.4 + t * 0.02) {
      const x = o.x + d.x * t, z = o.z + d.z * t;
      const h = this.heightAt(x, z);
      if (o.y + d.y * t <= Math.max(h, 0)) return h > -WADE_MAX && Math.hypot(x, z) < WALK_LIMIT ? { x, z } : null;
    }
    return null;
  }

  _walk(forward, strafe) {
    const sin = Math.sin(this.cam.yaw), cos = Math.cos(this.cam.yaw);
    return this._move(sin * forward + cos * strafe, -cos * forward + sin * strafe);
  }

  _move(dx, dz) {
    const nx = this.cam.x + dx;
    const nz = this.cam.z + dz;
    const ok = (x, z) => this.heightAt(x, z) > MIN_H && Math.hypot(x, z) < WALK_LIMIT;
    if (ok(nx, nz)) { this.cam.x = nx; this.cam.z = nz; }
    else if (ok(nx, this.cam.z)) this.cam.x = nx;
    else if (ok(this.cam.x, nz)) this.cam.z = nz;
    else return false;
    return true;
  }

  /* ---------- frame ---------- */

  _adapt(raw) {
    const q = this.slow;
    if (q.steps >= 3 || raw > 0.25 || document.hidden) return;
    q.time += raw;
    if (++q.frames < 70) return;
    const avg = q.time / q.frames;
    q.time = 0; q.frames = 0;
    if (avg < 0.032) return;
    q.steps++;
    this.pixelRatio = Math.max(0.75, this.pixelRatio * 0.8);
    this.renderer.setPixelRatio(this.pixelRatio);
    this.grass.geometry.instanceCount = Math.floor(this.grass.geometry.instanceCount * 0.72);
    this._resize();
  }

  _frame() {
    const raw = this.clock.getDelta();
    this._adapt(raw);
    const dt = Math.min(0.05, raw);
    const t = this.clock.elapsedTime;
    const u = this.uniforms;

    const h0 = this.heightAt(this.cam.x, this.cam.z);
    const depth = Math.max(0, -h0);
    const swimW = smooth(0.5, 1.3, depth);
    if (swimW < 0.45) this.diveWant = false;
    this.dive += ((this.diveWant ? 1 : 0) - this.dive) * Math.min(1, dt * 2.2);
    const drag = 1 - 0.45 * smooth(0, 1.4, depth);

    let f = 0, s = 0;
    const k = this.keys;
    const run = k.has('ShiftLeft') || k.has('ShiftRight');
    if (k.has('KeyW') || k.has('ArrowUp')) f += 1;
    if (k.has('KeyS') || k.has('ArrowDown')) f -= 1;
    if (k.has('KeyD')) s += 1;
    if (k.has('KeyA')) s -= 1;
    const turn = (k.has('ArrowRight') ? 1 : 0) - (k.has('ArrowLeft') ? 1 : 0);
    if (turn) { this.cam.yaw += turn * 1.5 * dt; this.lastInput = performance.now(); }
    if (f || s) {
      const speed = (run ? 5.5 : 2.4) * drag * dt / Math.hypot(f, s);
      this._walk(f * speed, s * speed);
      this.lastInput = performance.now();
    }
    if (this.goal) {
      const gx = this.goal.x - this.cam.x, gz = this.goal.z - this.cam.z, gd = Math.hypot(gx, gz);
      const step = Math.min(gd, 3.4 * drag * dt);
      if (gd < 0.5 || !this._move(gx / gd * step, gz / gd * step)) this.goal = null;
      else { f = 1; this.lastInput = performance.now(); }
    }
    this.marker.material.opacity *= this.goal ? 1 : Math.exp(-dt * 6);
    this.marker.scale.setScalar(1 + Math.sin(t * 5) * 0.08);

    const idle = performance.now() - this.lastInput > 12000;
    if (!idle) { this.base.x = this.cam.x; this.base.z = this.cam.z; this.glideT = 0; }
    if (idle && !this.reduced) {
      this.glideT += dt;
      const ph = this.glideT * (Math.PI * 2 / 150);
      const den = 1 + Math.cos(ph) * Math.cos(ph);
      const tx = this.base.x + 6 * Math.sin(ph) / den;
      const tz = this.base.z + 3 * Math.sin(ph) * Math.cos(ph) / den;
      const ease = 1 - Math.exp(-dt * 0.35);
      if (this.heightAt(tx, tz) > 0.4) {
        this.cam.x += (tx - this.cam.x) * ease;
        this.cam.z += (tz - this.cam.z) * ease;
      }
      const wantYaw = Math.atan2(PIANO.x - this.cam.x, -(PIANO.z - this.cam.z)) + Math.sin(t * 0.05) * 0.14;
      let dy = wantYaw - this.cam.yaw;
      dy = Math.atan2(Math.sin(dy), Math.cos(dy));
      this.cam.yaw += dy * ease * 0.6;
      this.cam.pitch += (this.restPitch + Math.sin(t * 0.07) * 0.015 - this.cam.pitch) * ease * 0.6;
    }

    const wadeY = h0 + EYE;
    const diveY = Math.min(-0.3, Math.max(h0 + 0.55, -2.4));
    const surfY = lerp(wadeY, 0.3, swimW);
    const ground = lerp(surfY, diveY, this.dive * swimW);
    this.cam.y += (ground - this.cam.y) * (this.cam.y ? 1 - Math.exp(-dt * (this.dive > 0.02 ? 3 : 8)) : 1);
    const moving = !!(f || s);
    const bob = (moving ? Math.sin(t * 9) * 0.025 * (1 - swimW) : Math.sin(t * 0.8) * 0.008) + Math.sin(t * 1.3) * 0.035 * swimW * (1 - this.dive);
    this.camera.position.set(this.cam.x, this.cam.y + bob, this.cam.z);
    this.camera.rotation.set(this.cam.pitch, -this.cam.yaw, 0);

    // Underwater transition
    const under = this.camera.position.y < -0.04;
    if (under !== this.under) {
      this.under = under;
      this.water.visible = !under;
      this.ceiling.visible = under;
      this.moonGroup.visible = !under;
      this.stars.visible = !under;
      this.moonbeam.visible = !under;
      this.scene.background = under ? this.uwBackground : this.tex.sky[this.mode];
    }
    this.uw += ((under ? 1 : 0) - this.uw) * Math.min(1, dt * 7);
    const mc = MODES[this.mode], uc = UNDERWATER[this.mode];
    this._fog.set(mc.fog).lerp(this._uwFog.set(uc.fog), this.uw);
    const fogDensity = lerp(mc.fogDensity, uc.density, this.uw);
    this.scene.fog.color.copy(this._fog);
    this.scene.fog.density = fogDensity;
    this.uniforms.uFogColor.value.copy(this._fog);
    this.uniforms.uFogDensity.value = fogDensity;
    this.uwBackground.set(uc.fog);
    this.ceiling.material.color.set(uc.ceiling);

    const im = this.immersion;
    im.depth = depth; im.swim = swimW; im.under = under; im.uw = this.uw;
    im.dive = this.diveWant && swimW >= 0.45; im.moving = moving || !!this.goal; im.run = run;
    if (this.options.onImmersion) this.options.onImmersion(im);

    // Animate 88 piano keys (smooth dip + soft amber glow accent)
    const decay = Math.exp(-dt * 4.5);
    const glowDecay = Math.exp(-dt * 2.8);
    for (let i = 0; i < 88; i++) {
      const kObj = this.pianoKeys[i];
      if (!kObj) continue;
      if (this.keyPos[i] > 0.001 || this.keyVel[i] > 0.001) {
        this.keyPos[i] *= decay;
        this.keyVel[i] *= glowDecay;
        kObj.pivot.rotation.x = this.keyPos[i] * (kObj.isBlack ? 0.055 : 0.072);
        kObj.mat.emissive.setHex(kObj.isBlack ? 0xffb357 : 0xffd28a);
        kObj.mat.emissiveIntensity = this.keyVel[i] * (kObj.isBlack ? 0.55 : 0.72);
      } else if (kObj.pivot.rotation.x !== 0) {
        kObj.pivot.rotation.x = 0;
        kObj.mat.emissiveIntensity = 0;
      }
    }

    // Gentle candle flicker & music energy glow on piano lantern
    const p = this.pulse;
    const flick = 0.92 + 0.08 * Math.sin(t * 7.3) + 0.05 * Math.sin(t * 13.7);
    const noteGlow = Math.min(0.65, p.mid * 0.45 + p.bass * 0.3 + p.treble * 0.25);
    if (this.lampLight) {
      this.lampLight.intensity = mc.lampPower * flick * (1 + noteGlow * 0.45);
      this.water.material.uniforms.uLampStrength.value = (this.mode === 'midnight' ? 1.0 : 0.45) * flick * (1 + noteGlow * 0.35);
    }
    if (this.lanternGlow) {
      this.lanternGlow.material.opacity = (0.46 + noteGlow * 0.25) * flick;
      this.lanternGlow.scale.setScalar((1.45 + noteGlow * 0.55) * flick);
    }

    // Slowly drift lake mist wisps
    for (const sp of this.mistSprites) {
      sp.position.x = sp.userData.baseX + Math.sin(t * 0.06 * sp.userData.speed + sp.userData.phase) * 9.0;
    }

    // Subtle raindrop ripples on the water surface when raining
    if (this.weather.rain > 0.15 && t > this.nextRainRipple) {
      const rx = PIANO.x + (Math.random() - 0.5) * 26;
      const rz = PIANO.z + (Math.random() - 0.5) * 18;
      this._spawnRipple(rx, rz, 0.22 + this.weather.rain * 0.28);
      this.nextRainRipple = t + 0.35 + Math.random() * 0.55;
    }

    p.bass *= Math.exp(-dt * 1.6); p.mid *= Math.exp(-dt * 2.4); p.treble *= Math.exp(-dt * 3.2);
    this.flash *= Math.exp(-dt * 5);

    const fadeRate = this.reduced ? 60 : 4.5;
    this.fade += Math.sign(this.fadeTarget - this.fade) * Math.min(Math.abs(this.fadeTarget - this.fade), dt * fadeRate);
    if (this.pendingMode && this.fade <= 0.001) {
      this._applyMode(this.pendingMode);
      this.pendingMode = null;
      this.fadeTarget = 1;
    }

    const wind = 0.25 + this.weather.wind * 0.75 + this.weather.rain * 0.3;
    u.uTime.value = t;
    u.uWind.value += (wind - u.uWind.value) * Math.min(1, dt * 0.8);
    u.uCam.value.copy(this.camera.position);
    u.uPulse.value = Math.min(1, p.treble + p.mid * 0.6);
    u.uRain.value += (this.weather.rain - u.uRain.value) * Math.min(1, dt * 0.7);
    this.rain.visible = u.uRain.value > 0.02 && !under;
    this.fireflies.visible = !under;
    this.motes.visible = !under;
    const hPx = this.renderer.domElement.height;
    this.fireflies.material.uniforms.uScale.value = hPx * 1.15;
    this.motes.material.uniforms.uScale.value = hPx * 1.1;
    this.stars.material.uniforms.uScale.value = Math.max(1.0, this.pixelRatio);

    const wu = this.water.material.uniforms;
    wu.time.value = t * 0.2;
    wu.distortionScale.value = 0.48 + u.uWind.value * 0.65 + p.bass * 0.42 + u.uRain.value * 1.1;

    this.light.intensity = MODES[this.mode].lightPower + this.flash * 9;
    this.light.target.position.set(PIANO.x, PIANO.y, PIANO.z);
    this.light.position.set(PIANO.x, PIANO.y, PIANO.z).addScaledVector(this.sunDir, 95);
    this.renderer.toneMappingExposure = this.baseExposure * this.fade * (1 + this.flash * 1.4);

    this.renderer.render(this.scene, this.camera);
  }
}

window.NocturneWorld = NocturneWorld;
