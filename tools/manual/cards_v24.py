"""Chapter 29 of the Node Field Guide: the nodes added up to v2.4.0.

The words live in tools/website/data/ (new_cards.json, and app_guide.json for the cards the app itself ships),
so the website's node pages and the PDF can never say different things.
"""
import json
import os
import re

_D = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "website", "data")
_new = json.load(open(os.path.join(_D, "new_cards.json"), encoding="utf-8"))
_app = json.load(open(os.path.join(_D, "app_guide.json"), encoding="utf-8"))
_3D = ["Terrain", "Walker", "Tree", "Forest", "Wind Field", "Smoke", "Liquid", "Sand"]
_TAG = {"Logic Gate": "MODULATOR", "Screen Point": "MODULATOR", "Audio Feedback": "UTILITY", **{n: "3D" for n in _3D}}
_FX = [n for n in _new if n not in _TAG]


def _card(name):
    c = _new.get(name) or _app[name]
    chain = [x.strip() for x in re.split(r"→|->", c[3])] if isinstance(c[3], str) else list(c[3])
    return (name, _TAG.get(name, "IMAGE EFFECT"), c[1], c[2], chain)


CHAPTERS_V24 = [{
    "num": "Twenty-Nine", "n": 29, "title": "Land, Weather & the New Filter Shelf",
    "intro": "Everything added up to v2.4.0: ground that rivers carve, trees that grow on it, wind, smoke, water and sand, "
             "a second shelf of picture filters and blurs, and three small helpers for control and sound.",
    "cards": [_card(n) for n in _3D + _FX + ["Logic Gate", "Screen Point", "Audio Feedback"]],
}]
