#!/usr/bin/env python3
"""Writes the scene patches in patches/ (stills, and one sound-driven strip). Edit a scene here, then run."""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
W, H, SPP = 1280, 960, 96


class Patch:
    def __init__(self):
        self.nodes, self.wires, self.n = [], [], 0

    def node(self, category, kind, ident, f=(), i=(), b=(), c=(), s=()):
        self.n += 1
        lines = [f"node {self.n} {category} {kind}", f"  id {ident}"]
        lines += [f"  f {k} {v}" for k, v in dict(f).items()]
        lines += [f"  i {k} {v}" for k, v in dict(i).items()]
        lines += [f"  b {k} {v}" for k, v in dict(b).items()]
        lines += [f"  c {k} {v[0]} {v[1]} {v[2]}" for k, v in dict(c).items()]
        lines += [f"  s {k} {v}" for k, v in dict(s).items()]
        self.nodes.append("\n".join(lines + ["end"]))
        return ident

    def wire(self, *words):
        self.wires.append(" ".join(str(w) for w in words))

    def text(self):
        return "infinite-patch 1\n" + "\n".join(self.nodes + self.wires) + "\n"


# from: 0 top 1 bottom 2 right 3 left 4 front 5 back 6 outside 7 core
def crumble(p, ident, source, **kw):
    f = dict(grain=0.011, crumble=0.55, edge=0.5, scatter=0.05, thin=1.2, fall=0.0, rough=0.001, fine=0.3,
             patchy=0.35, tint=0.0, speckle=0.3, grainRough=0.8)
    i = {"from": 2, "seed": 1}
    colour = kw.pop("colour", (0.76, 0.60, 0.40))
    for k in ("from", "seed"):
        if k in kw:
            i[k] = kw.pop(k)
    if "start" in kw:
        i["from"] = kw.pop("start")
    f.update(kw)
    p.node("3D", "Crumble", ident, f=f, i=i, c={"grainColor": colour})
    p.wire("geo", ident, "geo", source)
    return ident


def stage(p, shapes, *, camera, lights=(), sky=None, studio=None, bg=(0.02, 0.022, 0.028), floor=None,
          exposure=1.0, tonemap=1, env_intensity=1.0, ground_env=(0.2, 0.18, 0.16), sky_env=(0.45, 0.52, 0.65),
          horizon_env=(0.75, 0.72, 0.68)):
    """Render 3D (path trace) with a camera, lights, optional softbox studio or sky, and an Output."""
    if floor is not None:
        colour, y, rough = floor
        p.node("3D", "Plane", "floor", f=dict(posY=y, rotX=-1.57080, scale=200.0, roughness=rough, metallic=0.0), c={"color": colour})
        shapes = shapes + ["floor"]
    r = p.node("3D", "Render 3D", "render",
               f=dict(width=W, height=H, envIntensity=env_intensity, exposure=exposure),
               i=dict(engine=1, ptSamples=SPP, ptBounces=6, tonemap=tonemap),
               b=dict(envAsBackground=1 if sky is not None else 0),
               c=dict(bg=bg, envSky=sky_env, envHorizon=horizon_env, envGround=ground_env))
    for slot, shape in zip(("geo_a", "geo_b", "geo_c", "geo_d"), shapes):
        p.wire("geo", r, slot, shape)
    # the app's camera and lights count from +X; scenes here count from the front (+Z)
    p.node("3D", "Camera", "cam", f=dict(camera, azimuth=camera["azimuth"] + 90))
    p.wire("geo", r, "camera", "cam")
    for n, light in enumerate(lights):
        kind, f, colour = light
        name = f"light{n + 1}"
        p.node("3D", "Light", name, f=dict(f, azimuth=f["azimuth"] + 90), i=dict(type=kind), c=dict(color=colour))
        p.wire("geo", r, f"light_{n + 1}", name)
    if sky is not None:
        p.node("3D", "HDRI", "env", f=dict(skyElevation=sky[0], skyAzimuth=sky[1], turbidity=sky[2], intensity=sky[3]),
               i=dict(source=1))
        p.wire("cable", r, "env", "env")
    elif studio is not None:
        p.node("3D", "HDRI", "env", f=dict(intensity=studio), i=dict(source=2, boxes=3))
        p.wire("cable", r, "env", "env")
    p.node("Utility", "Output", "out")
    p.wire("cable", "out", 0, r)


SUN, POINT, AREA = 2, 1, 5


def gilded_knot(p):
    p.node("3D", "Torus Knot", "knot", f=dict(tube=0.3, metallic=1.0, roughness=0.22), i=dict(detail=96, knotP=2, knotQ=3),
           c=dict(color=(1.0, 0.76, 0.33)))
    crumble(p, "sand", "knot", crumble=0.42, edge=0.5, scatter=0.04, thin=1.0, start=2, grain=0.010, tint=0.45, colour=(0.80, 0.55, 0.28), fall=0.12)
    stage(p, ["sand"], camera=dict(azimuth=18, elevation=24, distance=3.9, fov=36),
          lights=[(SUN, dict(azimuth=-55, elevation=38, intensity=2.6), (1.0, 0.93, 0.82)),
                  (SUN, dict(azimuth=120, elevation=20, intensity=1.4), (0.45, 0.6, 1.0))],
          studio=0.9, floor=((0.05, 0.05, 0.06), -1.25, 0.6))


def stone_word(p):
    p.node("3D", "Text 3D", "word", s=dict(text="SAND"),
           f=dict(depth=0.45, bevel=0.03, scale=0.75, roughness=0.55, metallic=0.0), c=dict(color=(0.90, 0.88, 0.84)))
    crumble(p, "sand", "word", crumble=0.36, start=2, grain=0.009, scatter=0.04, fall=0.16, tint=0.55,
            colour=(0.70, 0.45, 0.24), edge=0.45)
    stage(p, ["sand"], camera=dict(azimuth=-10, elevation=14, distance=4.4, fov=36),
          sky=(9.0, 250.0, 3.5, 1.0),
          lights=[(SUN, dict(azimuth=-70, elevation=16, intensity=3.0), (1.0, 0.72, 0.45))],
          floor=((0.42, 0.30, 0.20), -0.62, 0.9))


def jade_drop(p):
    p.node("3D", "Metaballs", "blob", i=dict(ballCount=7, resolution=72), f=dict(radius=0.42, spread=0.75, scale=0.6, threshold=1.0,
           roughness=0.12, metallic=0.0, clearcoat=1.0, clearcoatRoughness=0.03), c=dict(color=(0.015, 0.30, 0.19)))
    crumble(p, "sand", "blob", crumble=0.5, start=2, grain=0.016, scatter=0.045, tint=0.75, speckle=0.6,
            grainRough=0.5, colour=(0.95, 0.52, 0.12), fine=0.45)
    stage(p, ["sand"], camera=dict(azimuth=30, elevation=20, distance=3.7, fov=36),
          lights=[(AREA, dict(azimuth=-60, elevation=55, distance=3.5, intensity=2.5, areaWidth=1.5, areaHeight=1.5), (1.0, 0.96, 0.9)),
                  (SUN, dict(azimuth=150, elevation=25, intensity=2.0), (0.5, 0.75, 1.0))],
          studio=1.3, bg=(0.015, 0.012, 0.02), floor=((0.55, 0.53, 0.5), -1.25, 0.25))


def blue_bottle(p):
    p.node("3D", "Klein Bottle", "klein", i=dict(detail=96), f=dict(scale=1.1, rotZ=0.20944, rotX=-1.0, roughness=0.3, metallic=0.0,
           clearcoat=1.0, clearcoatRoughness=0.04), c=dict(color=(0.03, 0.09, 0.55)))
    crumble(p, "sand", "klein", crumble=0.55, start=2, grain=0.009, scatter=0.035, tint=0.35, fine=0.6,
            colour=(0.93, 0.91, 0.86), fall=0.15, thin=1.0)
    stage(p, ["sand"], camera=dict(azimuth=38, elevation=20, distance=3.6, fov=36),
          lights=[(SUN, dict(azimuth=45, elevation=55, intensity=2.4), (1.0, 0.97, 0.92))],
          studio=1.1, bg=(0.62, 0.55, 0.50), floor=((0.80, 0.70, 0.62), -1.35, 0.85))


def monolith(p):
    p.node("3D", "Rounded Cube", "block", i=dict(detail=48), f=dict(posY=0.45, scaleY=1.35, scale=0.85, rotY=0.55851, rotZ=0.10472,
           roughness=0.35, metallic=0.0), c=dict(color=(0.06, 0.055, 0.06)))
    crumble(p, "sand", "block", crumble=0.48, start=1, grain=0.008, scatter=0.035, fall=0.42, tint=1.0, speckle=0.4,
            colour=(0.72, 0.42, 0.20), edge=0.55, thin=1.0)
    stage(p, ["sand"], camera=dict(azimuth=8, elevation=7, distance=4.5, fov=36, targetY=0.1),
          sky=(6.0, 300.0, 4.0, 1.0),
          lights=[(SUN, dict(azimuth=65, elevation=12, intensity=3.2), (1.0, 0.62, 0.34))],
          floor=((0.55, 0.33, 0.18), -1.15, 0.95))


def star_core(p):
    p.node("3D", "Dodecahedron", "gem", f=dict(scale=1.25, rotY=0.34907, rotX=0.20944, roughness=0.22, metallic=0.55),
           c=dict(color=(0.72, 0.74, 0.80)))
    p.node("3D", "Icosphere", "heart", i=dict(detail=4), f=dict(scale=0.34, emission=9.0), c=dict(emissionColor=(1.0, 0.45, 0.12)))
    crumble(p, "sand", "gem", crumble=0.48, start=2, grain=0.012, scatter=0.045, tint=0.55, speckle=0.7,
            colour=(0.16, 0.19, 0.28), grainRough=0.3, edge=0.6, thin=1.3)
    stage(p, ["sand", "heart"], camera=dict(azimuth=14, elevation=12, distance=3.9, fov=36),
          lights=[(SUN, dict(azimuth=-40, elevation=45, intensity=3.5), (0.75, 0.82, 1.0)),
                  (SUN, dict(azimuth=55, elevation=15, intensity=2.0), (0.8, 0.45, 1.0))],
          studio=3.5, bg=(0.02, 0.028, 0.05), floor=((0.03, 0.03, 0.035), -1.45, 0.18))


def porcelain(p):
    p.node("3D", "Supershape", "shell", i=dict(detail=128), f=dict(scale=1.15, rotX=0.31416, superN2=1.7, superN3=1.7,
           roughness=0.18, metallic=0.0, clearcoat=0.5), c=dict(color=(0.93, 0.90, 0.88)))
    crumble(p, "sand", "shell", crumble=0.55, start=2, grain=0.008, scatter=0.04, tint=0.6, speckle=0.8,
            colour=(0.90, 0.30, 0.34), edge=0.4, patchy=0.6, fine=0.5)
    stage(p, ["sand"], camera=dict(azimuth=25, elevation=30, distance=3.7, fov=36),
          lights=[(SUN, dict(azimuth=-30, elevation=50, intensity=2.2), (1.0, 0.95, 0.9))],
          studio=1.0, bg=(0.10, 0.20, 0.22), floor=((0.14, 0.28, 0.30), -1.35, 0.7))


def knot_strip(p):
    """The gilded knot with a sound driving how far it has crumbled and how far the grains fly."""
    gilded_knot(p)
    p.node("Modulators", "Audio File", "song", s=dict(path="knot.wav"),
           b=dict(loop=0, followTransport=1, monitor=1))
    p.node("Modulators", "Audio Analyze", "ears", f=dict(gain=1.6, attack=0.6, release=0.25))
    p.wire("aud", "ears", "audio", "song")
    # a headless movie only runs the sound when the Output carries it
    p.wire("aud", "out", 1, "song")
    p.wire("mod", "sand", "crumble", "ears", "level", 0, 1, 0.5, 0.05, 1.0)
    p.wire("mod", "sand", "scatter", "ears", "high", 0, 1, 0.5, 0.03, 0.14)


SCENES = dict(gilded_knot=gilded_knot, stone_word=stone_word, jade_drop=jade_drop, blue_bottle=blue_bottle,
              monolith=monolith, star_core=star_core, porcelain=porcelain)

if __name__ == "__main__":
    out = os.path.join(HERE, "patches")
    os.makedirs(out, exist_ok=True)
    for name, build in list(SCENES.items()) + [("knot.strip", knot_strip)]:
        p = Patch()
        build(p)
        if name == "knot.strip":
            text = p.text().replace(f"f width {W}", "f width 800").replace(f"f height {H}", "f height 600") \
                           .replace(f"i ptSamples {SPP}", "i ptSamples 64")
        else:
            text = p.text()
        with open(os.path.join(out, name + ".inf"), "w") as f:
            f.write(text)
        print(name)
