// Bauhaus Cantilever Stage 3D - Infinite Library (Sketch 3D)
param("floors", 4, 3, 6);
param("cantilever", 1.15, 0.6, 1.6);
param("sway", 0.25, 0.0, 0.8);

function draw(t) {
  const n = floor(floors);

  // Stepped dark slate base plinth
  push();
  translate(0, -0.82, 0);
  fill(0.14, 0.15, 0.19);
  box(3.1, 0.20, 2.7);
  pop();

  push();
  translate(0, -0.66, 0);
  fill(0.22, 0.24, 0.29);
  box(2.5, 0.12, 2.2);
  pop();

  // Vertical concrete core tower
  push();
  translate(-0.55, 0.28, -0.2);
  fill(0.84, 0.81, 0.76);
  box(0.56, 1.9, 0.72);
  pop();

  // Cantilevered concrete slabs with rhythmic offset
  for (let i = 0; i < n; i++) {
    const fy = -0.35 + i * 0.44;
    const reach = (1.1 + 0.35 * sin(i * 1.3)) * cantilever;
    const shift = 0.08 * sin(t * 0.9 + i * 0.8) * sway;
    push();
    translate(-0.2 + reach * 0.28 + shift, fy, (i % 2 === 0 ? 0.12 : -0.14));
    fill(0.87 - i * 0.04, 0.84 - i * 0.04, 0.78 - i * 0.03);
    box(reach, 0.10, 1.05);
    pop();
  }

  // Brushed brass vertical tension struts
  for (let s = 0; s < 3; s++) {
    push();
    translate(0.45 + s * 0.36, 0.15, -0.45 + s * 0.45);
    fill(0.78, 0.63, 0.29);
    cylinder(0.035, 1.85);
    pop();
  }

  // Primary geometric counterweights (cobalt cube, vermilion prism, ochre sphere)
  push();
  translate(0.72, -0.14 + 0.06 * sin(t * 1.1) * sway, 0.48);
  fill(0.24, 0.42, 0.61);
  box(0.42, 0.42, 0.42);
  pop();

  push();
  translate(-0.85, 0.55, 0.52);
  fill(0.72, 0.23, 0.18);
  box(0.26, 0.68, 0.26);
  pop();

  push();
  translate(0.88, 0.92 + 0.08 * cos(t * 0.8) * sway, -0.18);
  fill(0.82, 0.64, 0.24);
  sphere(0.22);
  pop();
}