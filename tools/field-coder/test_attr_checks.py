"""Pass and fail cases for the bench_v3 attribute checks in oracles.py (no Infinite binary needed)."""
from __future__ import annotations

import sys
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import oracles as o  # noqa: E402


def _png(arr: np.ndarray) -> str:
    f = tempfile.NamedTemporaryFile(suffix=".png", delete=False)
    Image.fromarray((np.clip(arr, 0, 1) * 255).astype(np.uint8)).save(f.name)
    return f.name


def _fails(pred, attrs=None, patch="", audio=None):
    return o._attribute_failures(patch, audio, attrs, pred)


H = W = 96
yy, xx = np.mgrid[0:H, 0:W] / (H - 1)
GRAD_TOP = np.dstack([1 - yy] * 3)                      # bright at the top row
DISC = np.zeros((H, W, 3)); DISC[((xx - .5) ** 2 + (yy - .5) ** 2) < .09] = (1.0, .45, .2)  # orange disc
BLUE = np.dstack([np.full((H, W), .1), np.full((H, W), .3), np.full((H, W), .9)])

PATCH = """infinite-patch 1
node 1 Source Shape
  id shape
  f sizeX 0.45
  i shapeType Hexagon
  c fillColor 0.9 0.4 0.3
end
node 2 Filter Bloom
  id glow
end
node 3 Utility Output
  id out
end
cable glow 0 shape
cable out 0 glow
"""
CODE = "param float drive = 3.5 [1.0, 10.0]\nout = in * drive\n"


def test_brighter_side():
    a = o.image_attrs(_png(GRAD_TOP))
    assert not _fails({"brighter_side": "top"}, a)
    assert _fails({"brighter_side": "bottom"}, a)
    assert _fails({"brighter_side": "left"}, a)


def test_center_brighter_and_coverage():
    a = o.image_attrs(_png(DISC))
    assert not _fails({"center_brighter": True, "coverage_range": [0.2, 0.4]}, a)
    g = o.image_attrs(_png(GRAD_TOP))
    assert _fails({"center_brighter": True}, g)
    assert _fails({"coverage_range": [0.5, 1.0]}, a)


def test_hue_range_and_wrap():
    disc = o.image_attrs(_png(DISC))
    assert not _fails({"hue_range": [10, 40]}, disc)
    assert _fails({"hue_range": [180, 260]}, disc)
    assert not _fails({"hue_range": [330, 40]}, disc)        # wrap through red
    blue = o.image_attrs(_png(BLUE))
    assert not _fails({"hue_range": [200, 250]}, blue)
    grey = o.image_attrs(_png(GRAD_TOP))
    assert _fails({"hue_range": [0, 360]}, grey)               # no colour at all


def test_saturation():
    blue = o.image_attrs(_png(BLUE))
    assert not _fails({"min_saturation": 0.5}, blue)
    assert _fails({"max_saturation": 0.2}, blue)


def test_max_coloured_fraction():
    grey = np.full((32, 32, 3), 0.6)
    red = np.zeros((32, 32, 3)); red[..., 0] = 0.9
    assert not _fails({"max_coloured_fraction": 0.05}, o.image_attrs(_png(grey)))
    assert _fails({"max_coloured_fraction": 0.05}, o.image_attrs(_png(red)))


def test_missing_picture_fails():
    assert _fails({"hue_range": [0, 360]}, None)


def test_param_equals():
    assert not _fails({"param_equals": {"Shape.sizeX": 0.45, "shape.shapeType": "Hexagon", "Shape.fillColor": [0.9, 0.4, 0.3]}}, patch=PATCH)
    assert _fails({"param_equals": {"Shape.sizeX": 0.6}}, patch=PATCH)
    assert _fails({"param_equals": {"Shape.sizeY": 0.45}}, patch=PATCH)


def test_param_default():
    assert not _fails({"param_default": {"drive": 3.5}}, patch=CODE)
    assert _fails({"param_default": {"drive": 2.0}}, patch=CODE)
    assert _fails({"param_default": {"mix": 1.0}}, patch=CODE)
    wrapped = o.wrap_code_as_patch(CODE, "field-effect")
    assert not _fails({"param_default": {"drive": 3.5}}, patch=wrapped)


def test_has_wire_and_node_count():
    assert not _fails({"has_wire": [["Shape", "Bloom"], ["Bloom", "Output"]], "node_count_max": 3}, patch=PATCH)
    assert _fails({"has_wire": [["Shape", "Output"]]}, patch=PATCH)
    assert _fails({"node_count_max": 2}, patch=PATCH)


def test_audio_checks():
    au = {"onset_count_estimate": 4, "rms_dbfs": [-14.0, -15.0], "bpm_estimate": 120.0}
    assert not _fails({"max_onsets": 4, "rms_range": [-20, -10], "bpm_range": [115, 125]}, audio=au)
    assert _fails({"max_onsets": 2}, audio=au)
    assert _fails({"rms_range": [-40, -25]}, audio=au)
    assert _fails({"bpm_range": [80, 100]}, audio=au)
    assert _fails({"max_onsets": 2}, audio=None)


def test_text_checks_read_code_not_wrapper():
    wrapper = "infinite-patch 1\nnode 1 Source FieldPixel\n  s code col = vec3(1)\nend\n"
    ok, f = o._evaluate_predicates(wrapper, [], None, 0.0, {"must_contain": ["FieldPixel"]}, None, "col = vec3(1)")
    assert not ok and f
    ok, _ = o._evaluate_predicates(wrapper, [], None, 0.0, {"must_contain": ["vec3"]}, None, "col = vec3(1)")
    assert ok
    ok, _ = o._evaluate_predicates(wrapper, [], None, 0.0, {"contains_any": ["abs", "vec3"]}, None, "col = vec3(1)")
    assert ok
    ok, _ = o._evaluate_predicates(wrapper, [], None, 0.0, {"contains_any": ["abs", "sign"]}, None, "col = vec3(1)")
    assert not ok


def test_propose_set_list_value():
    start = "infinite-patch 1\nnode 1 Source Shape\n  id shape\nend\n"
    out = o.apply_propose_calls(start, [{"method": "set", "params": {"node": "shape", "key": "fillColor", "value": [0.2, 0.9, 0.3]}}])
    assert "fillColor 0.2 0.9 0.3" in out, out
    assert "[" not in out


if __name__ == "__main__":
    n = 0
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn(); n += 1
    print(f"{n} attribute-check tests passed")
