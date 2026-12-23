// Cyanotype Fern Photogram - Infinite Library (Sketch 2D)
param("fronds", 3, 2, 5);
param("density", 18, 10, 28);
param("sway", 0.35, 0.0, 1.0);
param("exposure", 0.72, 0.4, 1.0);

function draw(t) {
  // Deep Prussian blue cyanotype paper (#075E9C)
  background(0.027, 0.369, 0.612);
  const w = width;
  const h = height;

  // Subtle uneven hand-coated emulsion wash
  noStroke();
  for (let i = 0; i < 6; i++) {
    const rx = w * (0.2 + 0.6 * ((i * 0.37) % 1));
    const ry = h * (0.15 + 0.7 * ((i * 0.61) % 1));
    fill(0.015, 0.22, 0.42, 0.14);
    circle(rx, ry, w * (0.45 + 0.15 * sin(i * 1.7)));
  }

  // Sunlit deckle cream border (#D9CFB8)
  const pad = w * 0.036;
  noFill();
  stroke(0.851, 0.812, 0.722, 0.92);
  strokeWeight(pad * 0.9);
  rect(pad * 0.45, pad * 0.45, w - pad * 0.9, h - pad * 0.9);

  // Inner dark Prussian contact edge
  stroke(0.02, 0.20, 0.38, 0.65);
  strokeWeight(2.0);
  rect(pad * 0.95, pad * 0.95, w - pad * 1.9, h - pad * 1.9);

  // Draw overlapping botanical pinnate fronds
  const count = floor(fronds);
  const pinnaeN = floor(density);
  for (let f = 0; f < count; f++) {
    const u = f / max(1, count - 1);
    const baseX = w * (0.72 - u * 0.34);
    const baseY = h * 0.92;
    const tilt = -0.58 + u * 0.42 + sin(t * 0.6 + f * 1.3) * 0.03 * sway;
    const stemLen = h * (0.76 - u * 0.10);
    const alphaBase = (0.68 + 0.22 * (1.0 - u)) * exposure;

    push();
    translate(baseX, baseY);
    rotate(tilt);

    // Main rachis (stem)
    stroke(0.84, 0.93, 0.96, alphaBase);
    strokeWeight(3.2 - u * 0.6);
    noFill();
    beginShape();
    for (let s = 0; s <= 20; s++) {
      const st = s / 20;
      const sx = sin(st * 1.8 + f) * w * 0.035 * (1.0 - u * 0.4);
      const sy = -st * stemLen;
      vertex(sx, sy);
    }
    endShape();

    // Pinnate leaflets along stem
    for (let i = 2; i < pinnaeN; i++) {
      const p = i / pinnaeN;
      const sy = -p * stemLen;
      const sx = sin(p * 1.8 + f) * w * 0.035 * (1.0 - u * 0.4);
      const env = sin(p * PI) * pow(1.0 - p * 0.45, 0.7);
      const leafLen = w * 0.19 * env * (1.0 - u * 0.12);
      const leafW = leafLen * 0.34;

      for (let side = -1; side <= 1; side += 2) {
        push();
        translate(sx, sy);
        rotate(side * (0.92 - p * 0.28 + sin(t * 0.8 + i * 0.4) * 0.02 * sway));

        // Translucent photogram silhouette using overlapping filled lobes
        noStroke();
        fill(0.76, 0.89, 0.94, alphaBase * 0.62);
        ellipse(leafLen * 0.44, 0, leafLen * 0.86, leafW * 1.45);
        fill(0.84, 0.94, 0.97, alphaBase * 0.45);
        triangle(0, -leafW * 0.25, leafLen * 0.98, 0, 0, leafW * 0.25);

        // Serrated sub-pinnae teeth along leaflet margin
        for (let k = 1; k <= 5; k++) {
          const kx = (k / 6) * leafLen;
          const kw = leafLen * 0.16;
          const kh = leafW * 0.72 * sin((k / 6) * PI);
          fill(0.80, 0.92, 0.96, alphaBase * 0.50);
          ellipse(kx, -kh * 0.35, kw, kh * 0.9);
          ellipse(kx, kh * 0.35, kw, kh * 0.9);
        }

        // Delicate midrib vein
        stroke(0.94, 0.98, 1.0, alphaBase * 0.75);
        strokeWeight(1.2);
        line(0, 0, leafLen * 0.90, 0);
        pop();
      }
    }
    pop();
  }

  // Archival specimen plate label box (bottom right)
  const lx = w * 0.64;
  const ly = h * 0.84;
  noStroke();
  fill(0.035, 0.30, 0.52, 0.72);
  rect(lx, ly, w * 0.25, h * 0.075);
  stroke(0.78, 0.90, 0.95, 0.55);
  strokeWeight(1.2);
  noFill();
  rect(lx, ly, w * 0.25, h * 0.075);
  for (let r = 0; r < 3; r++) {
    stroke(0.84, 0.93, 0.96, 0.65);
    line(lx + 18, ly + 22 + r * 16, lx + w * 0.25 - 18 - r * 24, ly + 22 + r * 16);
  }
}
