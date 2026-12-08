// Solari Split-Flap Matrix - Infinite Library (Sketch 2D)
param("cols", 6, 4, 10);
param("cadence", 0.6, 0.1, 2.0);
param("accent", 0.22, 0.0, 0.6);

function hash2(x, y) {
  const s = sin(x * 91.7 + y * 213.3) * 43758.5453;
  return s - floor(s);
}

function drawGlyph(cx, cy, s, kind, ink) {
  noStroke();
  fill(ink[0], ink[1], ink[2]);
  const r = s * 0.28;
  if (kind === 0) {
    // Split horizontal bars
    rect(cx - r, cy - r * 0.85, r * 2.0, r * 0.55);
    rect(cx - r, cy + r * 0.30, r * 2.0, r * 0.55);
  } else if (kind === 1) {
    // Diagonal Swiss wedge
    beginShape();
    vertex(cx - r, cy + r);
    vertex(cx - r, cy - r);
    vertex(cx + r, cy - r);
    endShape(true);
  } else if (kind === 2) {
    // Concentric target ring
    circle(cx, cy, r * 1.85);
    fill(0.145, 0.161, 0.188);
    circle(cx, cy, r * 0.92);
  } else if (kind === 3) {
    // Crosshair plus
    rect(cx - r * 0.26, cy - r, r * 0.52, r * 2.0);
    rect(cx - r, cy - r * 0.26, r * 2.0, r * 0.52);
  } else {
    // Stepped twin blocks
    rect(cx - r, cy - r, r * 0.88, r * 0.88);
    rect(cx + r * 0.12, cy + r * 0.12, r * 0.88, r * 0.88);
  }
}

function draw(t) {
  const w = width;
  const h = height;
  // Matte industrial aluminum-charcoal chassis
  background(0.078, 0.086, 0.098);

  const n = Math.floor(cols);
  const margin = min(w, h) * 0.10;
  const span = min(w, h) - margin * 2.0;
  const cell = span / n;
  const ox = (w - span) * 0.5;
  const oy = (h - span) * 0.5;

  // Chassis subtle mounting grid
  stroke(0.20, 0.22, 0.25, 0.35);
  strokeWeight(1.0);
  for (let i = 0; i <= n; i++) {
    line(ox + i * cell, oy - 12, ox + i * cell, oy + span + 12);
    line(ox - 12, oy + i * cell, ox + span + 12, oy + i * cell);
  }

  for (let gy = 0; gy < n; gy++) {
    for (let gx = 0; gx < n; gx++) {
      const hVal = hash2(gx + 1.1, gy + 3.7);
      const x = ox + gx * cell + cell * 0.07;
      const y = oy + gy * cell + cell * 0.07;
      const cw = cell * 0.86;
      const ch = cell * 0.86;
      const cx = x + cw * 0.5;
      const cy = y + ch * 0.5;

      // Rhythmic flip state
      const tick = floor(t * cadence + hVal * 4.0 + gx * 0.25 + gy * 0.15);
      const flipFrac = (t * cadence + hVal * 4.0 + gx * 0.25 + gy * 0.15) - tick;
      const isFlipping = flipFrac < 0.16;
      const isOrange = hVal < accent;

      // Flap tile backing (upper & lower halves)
      noStroke();
      if (isOrange) {
        fill(0.886, 0.345, 0.133);
      } else {
        fill(0.145, 0.161, 0.188);
      }
      rect(x, y, cw, ch * 0.485);

      if (isOrange) {
        fill(0.795, 0.295, 0.105);
      } else {
        fill(0.125, 0.139, 0.165);
      }
      rect(x, y + ch * 0.515, cw, ch * 0.485);

      // Glyph on tile
      const glyphKind = (tick + gx + gy * 2) % 5;
      const ink = isOrange ? [0.96, 0.94, 0.90] : [0.910, 0.894, 0.851];
      drawGlyph(cx, cy, cw, glyphKind, ink);

      // Mid-flip shutter bar
      if (isFlipping) {
        const flapH = ch * 0.46 * abs(cos(flipFrac * PI / 0.16));
        fill(0.10, 0.11, 0.13, 0.82);
        rect(x, cy - flapH, cw, flapH);
      }

      // Horizontal split-flap hinge gap & rivets
      fill(0.04, 0.045, 0.055);
      rect(x - 1, cy - cell * 0.018, cw + 2, cell * 0.036);
      fill(0.45, 0.48, 0.52);
      circle(x + cw * 0.08, cy, cell * 0.025);
      circle(x + cw * 0.92, cy, cell * 0.025);
    }
  }
}
