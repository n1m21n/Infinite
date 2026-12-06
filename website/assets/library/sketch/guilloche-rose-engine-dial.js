// Guilloche Rose Engine Dial - Infinite Library (Sketch 2D)
param("lobes", 18, 8, 32);
param("rings", 16, 8, 24);
param("eccentricity", 0.016, 0.006, 0.032);
param("sweep", 0.18, 0.0, 0.8);

function draw(t) {
  // Deep Prussian-slate dial plate (#182028)
  background(0.094, 0.125, 0.157);
  const w = width;
  const h = height;
  const cx = w * 0.5;
  const cy = h * 0.5;
  const R = min(w, h) * 0.43;

  // Recessed satin chapter ring
  noStroke();
  fill(0.125, 0.165, 0.208);
  circle(cx, cy, R * 1.98);
  fill(0.082, 0.110, 0.140);
  circle(cx, cy, R * 1.72);

  // Nested rose-engine epitrochoid guilloche rosettes
  noFill();
  const nRings = Math.floor(rings);
  const nLobes = Math.floor(lobes);
  const segs = 220;
  for (let r = 0; r < nRings; r++) {
    const u = r / max(1, nRings - 1);
    const baseR = R * (0.14 + u * 0.68);
    const amp = R * eccentricity * (0.45 + 0.55 * sin(u * PI));
    const phase = (r % 2) * (PI / nLobes) + t * sweep * (r % 2 === 0 ? 1 : -1);

    strokeWeight(1.15);
    stroke(0.78 + 0.12 * u, 0.82 + 0.10 * u, 0.86 + 0.08 * u, 0.68);
    beginShape();
    for (let i = 0; i <= segs; i++) {
      const a = (i / segs) * TAU;
      const rad = baseR + amp * sin(nLobes * a + phase) + amp * 0.35 * cos(nLobes * 2.0 * a - phase);
      vertex(cx + cos(a) * rad, cy + sin(a) * rad);
    }
    endShape();
  }

  // Outer brass-gold minute & hour chapter ticks (#C8A258)
  for (let m = 0; m < 60; m++) {
    const a = (m / 60) * TAU - PI * 0.5;
    const isHour = (m % 5) === 0;
    const r0 = R * (isHour ? 0.85 : 0.90);
    const r1 = R * 0.96;
    strokeWeight(isHour ? 3.2 : 1.1);
    stroke(0.784, 0.635, 0.345, isHour ? 0.95 : 0.65);
    line(cx + cos(a) * r0, cy + sin(a) * r0, cx + cos(a) * r1, cy + sin(a) * r1);
  }

  // Outer brushed bezel ring
  noFill();
  strokeWeight(2.4);
  stroke(0.784, 0.635, 0.345, 0.85);
  circle(cx, cy, R * 1.97);
  strokeWeight(1.2);
  stroke(0.831, 0.863, 0.890, 0.55);
  circle(cx, cy, R * 1.72);

  // Off-center sub-seconds dial at 6 o'clock
  const sx = cx;
  const sy = cy + R * 0.40;
  const sR = R * 0.26;
  fill(0.075, 0.098, 0.125, 0.95);
  stroke(0.784, 0.635, 0.345, 0.9);
  strokeWeight(1.8);
  circle(sx, sy, sR * 2.0);

  // Sub-dial fine cross-weave guilloche
  strokeWeight(0.85);
  stroke(0.65, 0.72, 0.78, 0.45);
  for (let g = -5; g <= 5; g++) {
    const off = (g / 6) * sR * 0.85;
    const span = sqrt(max(0.0, sR * sR * 0.88 - off * off));
    line(sx - span, sy + off, sx + span, sy + off);
    line(sx + off, sy - span, sx + off, sy + span);
  }

  // Brass sub-seconds hand & central Breguet moon-tip hands
  const secA = t * 0.8 - PI * 0.5;
  strokeWeight(2.0);
  stroke(0.784, 0.635, 0.345, 0.98);
  line(sx, sy, sx + cos(secA) * sR * 0.78, sy + sin(secA) * sR * 0.78);

  const minA = t * 0.14 - PI * 0.35;
  strokeWeight(4.0);
  stroke(0.90, 0.93, 0.96, 0.96);
  line(cx - cos(minA) * R * 0.12, cy - sin(minA) * R * 0.12, cx + cos(minA) * R * 0.72, cy + sin(minA) * R * 0.72);
  fill(0.784, 0.635, 0.345);
  noStroke();
  circle(cx, cy, R * 0.055);
}