// Dieste Catenary Masonry - Infinite Library (Sketch 2D)
param("vaults", 5, 3, 8);
param("courses", 18, 10, 28);
param("undulation", 0.28, 0.08, 0.55);
param("drift", 0.18, 0.0, 0.6);

function draw(t) {
  const w = width;
  const h = height;
  // Deep twilight slate ground (#12161E)
  background(0.071, 0.086, 0.118);

  const nVaults = Math.floor(vaults);
  const nCourses = Math.floor(courses);

  // Subtle warm atmospheric sky gradient bands behind the vaults
  noStroke();
  for (let i = 0; i < 14; i++) {
    const u = i / 14;
    fill(0.16 + u * 0.10, 0.21 + u * 0.11, 0.30 + u * 0.10, 0.22);
    rect(0, h * (0.04 + u * 0.035), w, h * 0.04);
  }

  // Diagonal clerestory sunlight shafts
  for (let s = 0; s < 5; s++) {
    const sx = w * (0.14 + s * 0.18);
    fill(0.95, 0.72, 0.44, 0.055);
    beginShape();
    vertex(sx, h * 0.08);
    vertex(sx + w * 0.06, h * 0.08);
    vertex(sx - w * 0.12, h * 0.92);
    vertex(sx - w * 0.20, h * 0.92);
    endShape(CLOSE);
  }

  // Sequential Gaussian catenary brick vaults
  for (let v = 0; v < nVaults; v++) {
    const depth = v / max(1, nVaults - 1);
    const yBase = h * (0.28 + depth * 0.22);
    const archH = h * (0.14 + (1.0 - depth) * 0.09);
    const segs = 44;

    // Vault underside shadow shell
    noStroke();
    fill(0.14 + depth * 0.08, 0.06 + depth * 0.03, 0.04, 0.95);
    beginShape();
    vertex(w * 0.06, yBase + h * 0.06);
    for (let i = 0; i <= segs; i++) {
      const u = (i / segs) * 2.0 - 1.0;
      const x = w * (0.06 + (i / segs) * 0.88);
      const wave = sin(u * 3.14159 * 2.0 + t * drift + v * 0.8) * undulation * 0.12;
      const cat = (1.0 - u * u) * archH * (1.0 + wave);
      vertex(x, yBase - cat);
    }
    vertex(w * 0.94, yBase + h * 0.06);
    endShape(CLOSE);

    // Terracotta brick courses along the ruled catenary surface
    for (let c = 0; c < nCourses; c++) {
      const cu = c / nCourses;
      const bricks = 22 + (c % 2);
      for (let b = 0; b < bricks; b++) {
        const bu0 = (b + (c % 2) * 0.5) / bricks;
        const bu1 = min(1.0, (b + 0.92 + (c % 2) * 0.5) / bricks);
        if (bu0 >= 1.0) continue;
        const u0 = bu0 * 2.0 - 1.0;
        const u1 = bu1 * 2.0 - 1.0;
        const x0 = w * (0.06 + bu0 * 0.88);
        const x1 = w * (0.06 + bu1 * 0.88);
        const w0 = sin(u0 * 6.28318 + t * drift + v * 0.8) * undulation * 0.12;
        const w1 = sin(u1 * 6.28318 + t * drift + v * 0.8) * undulation * 0.12;
        const y0 = yBase - (1.0 - u0 * u0) * archH * (1.0 + w0) + cu * h * 0.065;
        const y1 = yBase - (1.0 - u1 * u1) * archH * (1.0 + w1) + cu * h * 0.065;

        const shade = 0.68 + 0.32 * cos(u0 * 1.4 - 0.5) * (1.0 - cu * 0.4);
        const tint = ((b * 7 + c * 13 + v * 5) % 5) * 0.035;
        fill((0.72 + tint) * shade, (0.29 + tint * 0.6) * shade, (0.15 + tint * 0.3) * shade, 0.96);
        strokeWeight(1.0);
        stroke(0.11, 0.05, 0.03, 0.75);
        beginShape();
        vertex(x0, y0);
        vertex(x1, y1);
        vertex(x1, y1 + h * 0.0055);
        vertex(x0, y0 + h * 0.0055);
        endShape(CLOSE);
      }
    }
  }

  // Lower undulating ruled-surface brick wall with vertical stepped fins
  const wallTop = h * 0.58;
  const wallBot = h * 0.91;
  const fins = 16;
  for (let f = 0; f < fins; f++) {
    const fu = f / fins;
    const fx = w * (0.08 + fu * 0.84);
    const fw = w * 0.044;
    const sway = sin(fu * 6.28318 + t * drift) * h * 0.025;
    // Deep cast shadow pocket
    noStroke();
    fill(0.08, 0.04, 0.03, 0.95);
    rect(fx + fw * 0.55, wallTop + sway, fw * 0.45, wallBot - wallTop - sway);

    // Lit terracotta brick fin
    for (let row = 0; row < 18; row++) {
      const ry = wallTop + sway + row * ((wallBot - wallTop - sway) / 18);
      const rh = (wallBot - wallTop - sway) / 21;
      const bShade = 0.78 + 0.22 * sin(row * 1.7 + f * 2.3);
      fill(0.76 * bShade, 0.33 * bShade, 0.17 * bShade, 0.96);
      rect(fx, ry, fw * 0.65, rh);
    }
  }

  // Framing limestone plinth at base
  noStroke();
  fill(0.88, 0.84, 0.78, 0.92);
  rect(w * 0.05, h * 0.91, w * 0.90, h * 0.026);
}
