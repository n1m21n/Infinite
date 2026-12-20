#!/usr/bin/env python3
"""Translate scientific/academic patch & embed titles into plain artistic and musical language.

Never modifies IDs, slugs, file paths, or URLs — only human-facing display names/titles
in website/assets/library/index.json and website/embeds/embeds.json.

Usage:
  python3 tools/website/plain_names.py          # apply renames and print summary
  python3 tools/website/plain_names.py --check  # report any remaining jargon titles (exit 1 if found)
"""
from __future__ import annotations
import json
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
LIB_INDEX = os.path.join(ROOT, "website", "assets", "library", "index.json")
EMBEDS_INDEX = os.path.join(ROOT, "website", "embeds", "embeds.json")

# Hand-crafted plain artistic/musical names for standout pieces (by slug/id).
EXACT_NAMES: dict[str, str] = {
    # Daily generative embeds (upgraded to Creative Studio palettes)
    "ditherpunk": "Dot Print Ripple",
    "indie_psychedelic": "Warm Melt Swirls",
    "lilliputian_surreal": "Giant Moon & Tiny Horizon",
    "liminal_void": "Quiet Dusk Water",
    "riso_manga_zine": "Two-Ink Dot Print",
    "thundr_brutalist": "Stacked Poster Bars",
    "ukiyoe_cartography": "Wave Map Lines",
    # Standout recent library/embed titles
    "lichtenberg-corona-discharge": "Blue Lightning Branches",
    "cholesteric-liquid-crystal": "Oil Slick Swirls",
    "ising-spin-coarsening": "Shifting Ink Islands",
    "lissitzky-proun-construct": "Floating Poster Shapes",
    "penrose-kite-dart": "Star Tile Pattern",
    "nervi-ferrocement-vault-3d": "Ribbed Dome 3D",
    "frei-otto-tensile-net-3d": "Stretched Canopy 3D",
    "buchla-easel-wavefold-synth": "Warm Folding Synth",
    "casio-cz-phase-dist-synth": "Bright Glass Synth",
    "barberpole-dispersion-fx": "Endless Rising Swirl",
    "solari-relay-clockwork-fx": "Clicking Flip-Clock Echo",
    "ammann-beenker-quasicrystal": "Eight-Point Star Tile",
    "cherenkov-phase-cone": "Glowing Blue Wake",
    "kuba-raffia-velvet": "Woven Earth Cloth",
    "niello-silver-arabesque": "Silver Scroll Ink",
    "utzon-spherical-vault-3d": "Shell Sails 3D",
    "toyo-ito-tube-lattice-3d": "Glass Tube Tower 3D",
    "sarangi-bowed-sympathetic-synth": "Warm Bowed Strings",
    "oberheim-sem-statevar-synth": "Creamy Analog Synth",
    "quantec-qrs-room-fx": "Big Hall Reverb",
    "boss-ce1-ensemble-fx": "Wide Tape Chorus",
    "belousov-zhabotinsky-spirals": "Slow Ink Spirals",
    "belousov-turing-morphogenesis": "Growing Spot Pattern",
    "reaction-diffusion-belousov-spiral-waves": "Slow Spiral Waves",
    "reaction-diffusion-belousov-turing-coral": "Growing Coral Spots",
    "liesegang-precipitation-rings": "Layered Ink Rings",
    "rayleigh-benard-convection": "Warm Rising Currents",
    "apollonian-gasket-fold": "Nested Circle Art",
    "abalone-nacre-iridescence": "Pearl Shell Shimmer",
    "ando-concrete-light-slit": "Sunbeam Wall",
    "bessel-drumhead-interference": "Drumhead Ripples",
    "chladni-cymatics": "Sand Ring Ripples",
}

# Ordered phrase & word replacements (case-insensitive whole-word matching).
WORD_MAP: list[tuple[str, str]] = [
    # Multi-word phrases first
    (r"1-Bit Ditherpunk & Cyber-Esoteric", "Dot Print Ripple"),
    (r"Scale-Displacement Surrealism", "Dream Scale"),
    (r"StateVar Synth", "Analog Synth"),
    (r"Phase Dist Synth", "Bright Synth"),
    (r"Aperture Grille", "CRT"),
    (r"Raster Deflection", "Scan Drift"),
    (r"Wave Terrain", "Wave Landscape"),
    (r"Reaction-Diffusion", "Growing Pattern"),
    (r"Reaction Diffusion", "Growing Pattern"),
    (r"Belousov-Zhabotinsky", "Ink Spiral"),
    (r"Belousov-Turing", "Growing Spot"),
    (r"Rayleigh-B[eé]nard", "Warm Current"),
    (r"Ammann-Beenker", "Eight-Point"),
    (r"Liquid Crystal", "Oil Slick"),
    (r"Corona Discharge", "Lightning"),
    (r"Dielectric Breakdown", "Lightning"),
    (r"Phase-Lock(?:ed)?", "Synced"),
    (r"Allpass", "Swirl"),
    (r"Wavefolder", "Warm Fold"),
    (r"Wavefold", "Warm Fold"),
    (r"Barberpole", "Endless Rising"),
    (r"Dispersion", "Drift"),
    (r"Quasicrystal", "Star Tile"),
    (r"Morphogenesis", "Growth"),
    (r"Precipitation", "Layered"),
    (r"Convection", "Currents"),
    (r"Birefringence", "Rainbow Glass"),
    (r"Interference", "Ripples"),
    (r"Diffraction", "Light Split"),
    (r"Anisotropic", "Brushed"),
    (r"Subsurface", "Soft Glow"),
    (r"Ferrocement", "Curved Dome"),
    (r"Tensile", "Stretched"),
    (r"Hypar", "Saddle"),
    (r"Cantilever", "Floating Beam"),
    (r"Monolith", "Tall Block"),
    (r"Tessellation", "Tile Pattern"),
    (r"Hyperbolic", "Curved"),
    (r"Toroidal", "Donut"),
    (r"Topographic", "Map"),
    (r"Cartography", "Map Art"),
    (r"Isobar", "Wave Line"),
    (r"Phyllotaxis", "Sunflower Spiral"),
    (r"Voronoi", "Cell"),
    (r"Delaunay", "Triangle Web"),
    (r"Chladni", "Sand Ring"),
    (r"Bessel", "Drum Ring"),
    (r"Lissajous", "Loop Curve"),
    (r"Lorenz", "Butterfly Orbit"),
    (r"Attractor", "Orbit"),
    (r"Bifurcation", "Split"),
    (r"Quaternion", "Spin"),
    (r"Mandelbulb", "3D Bloom"),
    (r"Apollonian", "Nested"),
    (r"Gasket", "Circles"),
    (r"Cymatics", "Sound Ripples"),
    (r"Caustics", "Water Light"),
    (r"Caustic", "Water Light"),
    (r"Iridescent", "Pearl Glow"),
    (r"Iridescence", "Pearl Glow"),
    (r"Opalescent", "Opal Glow"),
    (r"Chromatic", "Color Split"),
    (r"Phosphor", "Glow"),
    (r"Halftone", "Dot Print"),
    (r"Ditherpunk", "Dot Print"),
    (r"Brutalist", "Bold"),
    (r"Brutalism", "Bold"),
    (r"Suprematist", "Shape"),
    (r"Constructivist", "Poster"),
    (r"Lilliputian", "Tiny World"),
    (r"Surrealism", "Dream Art"),
    (r"Surreal", "Dream"),
    (r"Liminal", "Quiet Dusk"),
    (r"Esoteric", "Mystic"),
    (r"Arabesque", "Scroll"),
    (r"Guilloche", "Engraved"),
    (r"Sashimono", "Wood Join"),
    (r"Kumiko", "Wood Lattice"),
    (r"Kanawa Tsugi", "Wood Joint"),
    (r"Jacquard", "Loom"),
    (r"Niello", "Inlaid"),
    (r"Resonator", "Ring"),
    (r"Resonant", "Warm"),
    (r"Formant", "Vowel"),
    (r"Karplus(?:-Strong)?", "Plucked"),
    (r"Spectral", "Shimmer"),
    (r"Harmonizer", "Harmony"),
    (r"Granular", "Cloud"),
    (r"Vocoder", "Voice"),
    (r"Convolution", "Room"),
    (r"Stochastic", "Drifting"),
    (r"Parametric", "Shaped"),
    (r"Procedural", "Generated"),
    (r"Algorithmic", "Pattern"),
    (r"Eigenmode", "Ring Mode"),
    (r"Laplacian", "Ripple"),
    (r"Diffusion", "Spread"),
    (r"Marangoni", "Swirl"),
    (r"Lamellar", "Layered"),
    (r"Cherenkov", "Blue Wake"),
    (r"Lichtenberg", "Lightning"),
    (r"Liesegang", "Ink Ring"),
    (r"Ising", "Spin"),
    (r"Coarsening", "Shifting"),
    (r"Cholesteric", "Oil Slick"),
    (r"Dielectric", "Electric"),
    (r"Lattice", "Weave"),
    (r"Matrix", "Grid"),
    (r"Metaball", "Liquid Blob"),
    (r"Polyrhythm", "Cross Beat"),
    (r"Euclidean", "Even Beat"),
    (r"Solari", "Flip-Clock"),
    (r"Proun", "Poster"),
    (r"Lissitzky", "Poster"),
    (r"Penrose", "Star"),
    (r"Sierpinski", "Triangle"),
    (r"Cantor", "Striped"),
    (r"Hilbert", "Maze"),
    (r"Koch", "Snowflake"),
    (r"Fibonacci", "Spiral"),
    (r"Turing", "Spot"),
    (r"Kuramoto", "Pulse"),
    (r"Percolation", "Seeping"),
    (r"Flocking", "Swarm"),
    (r"Slime", "Branching"),
    (r"Physarum", "Moss Web"),
    (r"Mycelium", "Root Web"),
    (r"Ferrofluid", "Liquid Spike"),
    (r"Boid", "Bird"),
    (r"Raymarching", "3D Light"),
    (r"Raymarch", "3D Light"),
    (r"Kerr", "Mirror"),
    (r"Faraday", "Standing Wave"),
    (r"Kelvin", "Cloud Wave"),
    (r"Helmholtz", "Air Ring"),
    (r"Moire", "Cross Wave"),
    (r"Moir[eé]", "Cross Wave"),
    (r"Parallax", "Depth"),
    (r"FX$", "Effect"),
]

JARGON_CHECK_RE = re.compile(
    r"\b(quasicrystal|dielectric|cholesteric|ising|coarsening|lilliputian|ditherpunk|"
    r"esoteric|cartography|allpass|dispersion|barberpole|ferrocement|morphogenesis|"
    r"belousov|zhabotinsky|bessel|cherenkov|lichtenberg|liesegang|precipitation|"
    r"apollonian|rayleigh|benard|convection|marangoni|lamellar|statevar|birefringence|"
    r"anisotropic|eigenmode|laplacian|phyllotaxis|quaternion|mandelbulb|bifurcation|"
    r"stochastic|proc-?gen|currying|monadic|convolution|subsurface|tessellation|"
    r"suprematist|constructivist|karplus|kuramoto|physarum)\b",
    re.I,
)


def simplify_name(slug: str, raw: str) -> str:
    if slug in EXACT_NAMES:
        return EXACT_NAMES[slug]
    out = raw.strip()
    for pat, repl in WORD_MAP:
        out = re.sub(r"\b" + pat + r"\b", repl, out, flags=re.I) if not pat.endswith("$") else re.sub(r"\b" + pat, repl, out, flags=re.I)
    # Collapse duplicate adjacent words (e.g. "Warm Warm Synth" -> "Warm Synth", "Dot Print Dot Print" -> "Dot Print")
    tokens = out.split()
    dedup: list[str] = []
    for tok in tokens:
        if dedup and dedup[-1].lower() == tok.lower():
            continue
        dedup.append(tok)
    out = " ".join(dedup)
    # Clean stray double spaces or dangling dashes
    out = re.sub(r"\s{2,}", " ", out).strip(" -–—:")
    return out or raw


def find_jargon(text: str) -> list[str]:
    return sorted({m.group(0).lower() for m in JARGON_CHECK_RE.finditer(text or "")})


def process(apply_changes: bool = True) -> int:
    lib = json.load(open(LIB_INDEX, encoding="utf-8"))
    emb = json.load(open(EMBEDS_INDEX, encoding="utf-8"))

    lib_changed = 0
    lib_jargon_left = 0
    samples = []
    for it in lib["items"]:
        old = it.get("name", "")
        new = simplify_name(it["id"], old)
        if new != old:
            if len(samples) < 20:
                samples.append((old, new))
            if apply_changes:
                it["name"] = new
            lib_changed += 1
        if find_jargon(new if apply_changes else old):
            lib_jargon_left += 1

    emb_changed = 0
    emb_jargon_left = 0
    esamples = []
    for it in emb["items"]:
        old = it.get("title", "")
        new = simplify_name(it["slug"], old)
        if new != old:
            if len(esamples) < 15:
                esamples.append((old, new))
            if apply_changes:
                it["title"] = new
            emb_changed += 1
        if find_jargon(new if apply_changes else old):
            emb_jargon_left += 1

    if apply_changes:
        with open(LIB_INDEX, "w", encoding="utf-8") as f:
            json.dump(lib, f, indent=2, ensure_ascii=False)
            f.write("\n")
        with open(EMBEDS_INDEX, "w", encoding="utf-8") as f:
            json.dump(emb, f, indent=2, ensure_ascii=False)
            f.write("\n")

    mode = "APPLIED" if apply_changes else "CHECK"
    print(f"[{mode}] Library names changed: {lib_changed} / {len(lib['items'])} | jargon left: {lib_jargon_left}")
    for o, n in samples[:12]:
        print(f"  lib: {o!r} -> {n!r}")
    print(f"[{mode}] Embed titles changed: {emb_changed} / {len(emb['items'])} | jargon left: {emb_jargon_left}")
    for o, n in esamples[:12]:
        print(f"  emb: {o!r} -> {n!r}")

    if not apply_changes and (lib_jargon_left > 0 or emb_jargon_left > 0):
        return 1
    return 0


if __name__ == "__main__":
    if "--check" in sys.argv:
        sys.exit(process(apply_changes=False))
    sys.exit(process(apply_changes=True))
