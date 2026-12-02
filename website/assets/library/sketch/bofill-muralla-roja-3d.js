// Bofill Muralla Roja 3D - Infinite Library (Sketch 3D)
param("towers", 8, 4, 11);
param("stepHeight", 0.42, 0.18, 0.62);
param("orbit", 0.18, 0.0, 0.6);

function draw(t) {
  const n = floor(towers);
  scale(0.54);
  rotateY(0.62 + sin(t * orbit) * 0.25);
  rotateX(0.38);

  // Cobalt sunken courtyard plinth (#2B4D7E)
  push();
  translate(0, -1.15, 0);
  fill(0.169, 0.302, 0.494);
  box(3.8, 0.22, 3.8);
  pop();

  // Stepped cruciform & interlocking terracotta-rose towers (#C96E76)
  for (let i = 0; i < n; i++) {
    for (let j = 0; j < n; j++) {
      const ix = i - (n - 1) * 0.5;
      const iz = j - (n - 1) * 0.5;
      const ring = max(abs(ix), abs(iz));
      if ((i + j) % 2 === 0 || ring > 1.0) {
        const h = 0.78 + (n - ring) * stepHeight + 0.32 * sin(i * 1.7 + j * 2.3);
        const px = ix * 0.46;
        const pz = iz * 0.46;

        push();
        translate(px, h * 0.5 - 1.04, pz);
        if ((i + j) % 3 === 0) {
          fill(0.84, 0.45, 0.48); // sunlit rose terracotta
        } else if ((i + j) % 3 === 1) {
          fill(0.64, 0.29, 0.33); // shaded carmine
        } else {
          fill(0.22, 0.42, 0.68); // Mediterranean cobalt
        }
        box(0.40, h, 0.40);
        pop();

        // Crisp ivory parapet cap
        push();
        translate(px, h - 1.01, pz);
        fill(0.95, 0.91, 0.85);
        box(0.42, 0.06, 0.42);
        pop();

        // Cantilevered burnt-ochre balcony boxes (#D9783E)
        if ((i * 3 + j) % 3 === 1 && h > 0.95) {
          push();
          translate(px + 0.24, h * 0.64 - 1.04, pz);
          fill(0.90, 0.50, 0.22);
          box(0.18, 0.24, 0.26);
          pop();
        }
      }
    }
  }

  // High bridging skywalks connecting opposite battlements
  push();
  translate(0, 0.56, 0);
  fill(0.90, 0.50, 0.22);
  box(2.8, 0.12, 0.28);
  pop();

  push();
  translate(0, 0.22, 0);
  fill(0.95, 0.91, 0.85);
  box(0.28, 0.12, 2.8);
  pop();
}
