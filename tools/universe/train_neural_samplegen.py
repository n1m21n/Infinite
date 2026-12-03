#!/usr/bin/env python3
"""Train the v3 Twin-Brain Neural Sample Generator on ALL local curated musical & DSP datasets:
  - 1,035 Scaler 3 Chord Sets (with real human mood tags & chord voicings) + 1,194 real-song progressions
  - 1,137 Scaler 3 Performance Patterns (real velocities, gate durations, & mood tags)
  - 2,206 Kontakt 8 MIDI files (pure-Python SMF parser: phrases, chords, arps, basslines)
  - 329 Drumazon 2 Roland TR-909 XML patterns (real shuffle, dynamics, accents & ghosts) + 911 Groove MIDI/909 grooves
  - 20,815 u-he Diva presets (diva_dsp_summary.csv) + 4,198 Vital+Diva mapped presets

Exports float32 weights to `src/app/graph/NeuralSampleGenWeights.inc` (same C++ ABI, zero runtime deps).

Run:
  /Users/namansoni/Infinite/media/.mlvenv/bin/python tools/universe/train_neural_samplegen.py
"""
import csv
import glob
import json
import math
import os
import re
import struct
import time
import xml.etree.ElementTree as ET
import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
GRAPH = os.path.join(REPO, "src", "app", "graph")
ROOT = os.path.abspath(os.path.join(REPO, ".."))
MUSICAL = os.path.join(ROOT, "musical_datasets")
SCALER3 = os.path.join(ROOT, "scaler3_data")
OUT_INC = os.path.join(GRAPH, "NeuralSampleGenWeights.inc")

SEED = 42
torch.manual_seed(SEED)
np.random.seed(SEED)
DEV = torch.device("mps" if torch.backends.mps.is_available() else "cpu")

# ---------------------------------------------------------------------------
# Emotion / Mood tag -> (Valence, Energy) mapping (grounded in FEEL-MAP.md)
# ---------------------------------------------------------------------------
POS_MOODS = {"happy", "uplifting", "joyful", "bright", "hopeful", "playful", "fun", "funky", "euphoric", "lighthearted", "triumphant", "heroic", "warm", "sweet", "optimistic"}
NEG_MOODS = {"sad", "melancholic", "dark", "sombre", "tragic", "brooding", "tense", "anxious", "scary", "sinister", "aggressive", "angry", "haunting", "mysterious", "ominous", "nostalgic"}
HI_ENERGY = {"energetic", "driving", "aggressive", "intense", "epic", "powerful", "animated", "funky", "exciting", "uplifting", "angry", "dramatic", "triumphant", "playful"}
LO_ENERGY = {"calm", "chill", "mellow", "smooth", "peaceful", "ambient", "dreamy", "soft", "gentle", "tender", "contemplative", "reflective", "sombre", "sad", "relaxed"}

def moods_to_ve(mood_list, minor_fallback=False):
    if not mood_list:
        return (-0.35 if minor_fallback else 0.35), 0.0
    v, e = 0.0, 0.0
    for m in mood_list:
        ml = m.lower()
        if ml in POS_MOODS: v += 1.0
        if ml in NEG_MOODS: v -= 1.0
        if ml in HI_ENERGY: e += 1.0
        if ml in LO_ENERGY: e -= 1.0
    vn = max(-1.0, min(1.0, v / max(1.0, abs(v)) * min(1.0, abs(v) * 0.5))) if v != 0 else (-0.3 if minor_fallback else 0.3)
    en = max(-1.0, min(1.0, e / max(1.0, abs(e)) * min(1.0, abs(e) * 0.5))) if e != 0 else 0.0
    return float(vn), float(en)

MAJOR_PC = [0, 2, 4, 5, 7, 9, 11]
MINOR_PC = [0, 2, 3, 5, 7, 8, 10]
NOTE_NAME_PC = {"C": 0, "C#": 1, "Db": 1, "D": 2, "D#": 3, "Eb": 3, "E": 4, "F": 5, "F#": 6, "Gb": 6, "G": 7, "G#": 8, "Ab": 8, "A": 9, "A#": 10, "Bb": 10, "B": 11}

def pc_to_degree(pc, minor):
    scale = MINOR_PC if minor else MAJOR_PC
    best_d, best_dist = 0, 99
    for d, spc in enumerate(scale):
        dist = min((pc - spc) % 12, (spc - pc) % 12)
        if dist < best_dist:
            best_dist = dist
            best_d = d
    return best_d

# ---------------------------------------------------------------------------
# Pure-Python Standard MIDI File (SMF) Parser for Kontakt 8 (2,206 .mid files)
# ---------------------------------------------------------------------------
def parse_midi_notes(path):
    """Returns (ppq, list of (start_tick, dur_tick, pitch, vel)) or None."""
    try:
        with open(path, "rb") as f:
            data = f.read()
        if len(data) < 14 or data[:4] != b"MThd":
            return None
        _, _, ntrks, division = struct.unpack(">IHhH", data[4:14])
        if division <= 0 or (division & 0x8000):
            return None
        ppq = division
        pos = 14
        notes = []
        for _ in range(ntrks):
            if pos + 8 > len(data) or data[pos:pos+4] != b"MTrk":
                break
            tlen = struct.unpack(">I", data[pos+4:pos+8])[0]
            pos += 8
            end = min(len(data), pos + tlen)
            tick = 0
            running = 0
            active = {}
            while pos < end:
                # VLQ delta
                delta = 0
                while pos < end:
                    b = data[pos]; pos += 1
                    delta = (delta << 7) | (b & 0x7F)
                    if not (b & 0x80):
                        break
                tick += delta
                if pos >= end:
                    break
                st = data[pos]
                if st & 0x80:
                    pos += 1
                    if st < 0xF0:
                        running = st
                else:
                    st = running
                hi = st & 0xF0
                if hi == 0x90 and pos + 1 < end:
                    pitch, vel = data[pos], data[pos+1]; pos += 2
                    if vel > 0:
                        active[pitch] = (tick, vel)
                    elif pitch in active:
                        st_t, sv = active.pop(pitch)
                        notes.append((st_t, max(1, tick - st_t), pitch, sv))
                elif hi == 0x80 and pos + 1 < end:
                    pitch = data[pos]; pos += 2
                    if pitch in active:
                        st_t, sv = active.pop(pitch)
                        notes.append((st_t, max(1, tick - st_t), pitch, sv))
                elif hi in (0xA0, 0xB0, 0xE0):
                    pos += 2
                elif hi in (0xC0, 0xD0):
                    pos += 1
                elif st == 0xFF and pos + 1 < end:
                    pos += 1  # meta type
                    mlen = 0
                    while pos < end:
                        b = data[pos]; pos += 1
                        mlen = (mlen << 7) | (b & 0x7F)
                        if not (b & 0x80):
                            break
                    pos += mlen
                elif st in (0xF0, 0xF7):
                    mlen = 0
                    while pos < end:
                        b = data[pos]; pos += 1
                        mlen = (mlen << 7) | (b & 0x7F)
                        if not (b & 0x80):
                            break
                    pos += mlen
                else:
                    break
            pos = end
        return ppq, notes
    except Exception:
        return None


# ---------------------------------------------------------------------------
# 1. Data Loaders (v3: .inc + Scaler 3 + Kontakt 8 MIDI + Drumazon 2 + 20.8k Diva)
# ---------------------------------------------------------------------------

def parse_chords_v3():
    """Returns list of (minor, mood_v, energy_e, [d0..d3], [q0..q3])."""
    rows = []
    # A. Real-song progressions from GenerateSamplesChords.inc + GenerateSamplesNotes.inc
    with open(os.path.join(GRAPH, "GenerateSamplesChords.inc")) as f:
        for m in re.finditer(r"\{\s*(\d+)\s*,\s*(\d+)\s*,\s*\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\}\s*\}", f.read()):
            minor = int(m.group(1))
            w = max(1, min(6, int(round(math.sqrt(int(m.group(2)))))))
            degs = [int(m.group(i)) % 7 for i in range(3, 7)]
            quals = [1 if (d in (4, 1, 5) and minor) else 0 for d in degs]
            for _ in range(w):
                rows.append((minor, -0.45 if minor else 0.45, 0.0, degs, quals))

    with open(os.path.join(GRAPH, "GenerateSamplesNotes.inc")) as f:
        progs_sec = f.read().split("kNoteLines")[0]
    for m in re.finditer(r"\{\s*(\d+)\s*,\s*(\d+)\s*,\s*\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\}\s*\}", progs_sec):
        minor = int(m.group(1))
        degs = [int(m.group(i)) % 7 for i in range(3, 7)]
        quals = [1 if d in (4, 1) else 0 for d in degs]
        rows.append((minor, -0.4 if minor else 0.4, 0.0, degs, quals))

    # B. Scaler 3 Chord Sets (1,035 sets with REAL human mood tags & real chord voicings!)
    sc_path = os.path.join(SCALER3, "scaler3_chord_progressions.json")
    sc_added = 0
    if os.path.exists(sc_path):
        with open(sc_path) as f:
            sc_list = json.load(f)
        for item in sc_list:
            voicings = item.get("voicings") or []
            if len(voicings) < 4:
                continue
            sm = (item.get("scale_mode") or "C major").strip()
            parts = sm.split()
            root_pc = NOTE_NAME_PC.get(parts[0], 0) if parts else 0
            minor = 1 if ("minor" in sm.lower() or "dorian" in sm.lower() or "phrygian" in sm.lower() or "aeolian" in sm.lower() or "minor" in (item.get("key_feel") or "").lower()) else 0
            mv, me = moods_to_ve(item.get("moods"), bool(minor))
            # Extract degree + voicing quality from every 4-chord window
            v_degs, v_quals = [], []
            for v in voicings:
                midis = v.get("example_root_C4_midi") or []
                if not midis:
                    continue
                bass_pc = (min(midis) - root_pc) % 12
                deg = pc_to_degree(bass_pc, bool(minor))
                span = max(midis) - min(midis)
                if len(midis) >= 4:
                    q = 1 if span <= 15 else 3  # 7th vs open voicing
                elif any(((m - min(midis)) % 12) in (2, 5) for m in midis):
                    q = 2  # sus / add9
                else:
                    q = 0  # triad
                v_degs.append(deg)
                v_quals.append(q)
            for s in range(0, len(v_degs) - 3, 2):
                rows.append((minor, mv, me, v_degs[s:s+4], v_quals[s:s+4]))
                sc_added += 1
    print(f"  [ChordNet data] {len(rows)} total 4-bar progressions ({sc_added} from Scaler 3 mood-tagged chord sets)")
    return rows


FAMILIES = [
    "house", "techno", "trance", "drum_and_bass", "bass_music", "breaks",
    "downtempo", "retro", "ambient", "experimental", "hard", "piano",
]
FAM_IDX = {f: i for i, f in enumerate(FAMILIES)}
GROOVE_GENRE_TO_FAM = {
    0: "breaks", 1: "downtempo", 2: "breaks", 3: "house", 4: "downtempo",
    5: "bass_music", 6: "house", 7: "breaks", 8: "breaks", 9: "house",
    10: "hard", 11: "downtempo", 12: "downtempo", 13: "breaks",
}

def lane_to_arrays(s):
    hit = np.zeros(16, dtype=np.float32)
    vel = np.zeros(16, dtype=np.float32)
    if not s:
        return hit, vel
    for i, ch in enumerate(s[:16]):
        if ch == 'x': hit[i] = 1.0; vel[i] = 0.85
        elif ch == 'X' or ch == 'O': hit[i] = 1.0; vel[i] = 0.96
        elif ch == 'o': hit[i] = 1.0; vel[i] = 0.45
    return hit, vel

def parse_grooves_v3():
    """Ingest style cards + 909 + Groove MIDI + ALL 329 Drumazon 2 XML .dr2seq files."""
    samples = []

    # 1. Style cards
    with open(os.path.join(GRAPH, "GenerateSamplesTables.inc")) as f:
        txt = f.read()
    style_pat = re.compile(
        r'\{\s*"[^"]+"\s*,\s*"[^"]+"\s*,\s*"([^"]+)"\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*([0-9.]+)f\s*,\s*"[^"]*"\s*,\s*\{\s*'
        r'"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*\}'
    )
    for m in style_pat.finditer(txt):
        fam = FAM_IDX.get(m.group(1), 0)
        bpm = 0.5 * (int(m.group(2)) + int(m.group(3)))
        swing = float(m.group(4))
        hits = np.zeros((8, 16), dtype=np.float32)
        vels = np.zeros((8, 16), dtype=np.float32)
        for l in range(8):
            hits[l], vels[l] = lane_to_arrays(m.group(5 + l))
        if hits.sum() >= 2:
            for _ in range(3):
                samples.append((fam, (bpm - 60.0) / 120.0, swing, hits.copy(), vels.copy()))

    # 2. GenerateSamplesGrooves909.inc
    with open(os.path.join(GRAPH, "GenerateSamplesGrooves909.inc")) as f:
        txt = f.read()
    p909 = re.compile(r'\{\s*(true|false)\s*,\s*"([^"]{16})"\s*,\s*"([^"]{16})"\s*,\s*"([^"]{16})"\s*,\s*"([^"]{16})"\s*,\s*"([^"]{16})"\s*\}')
    for m in p909.finditer(txt):
        four = (m.group(1) == "true")
        fam = FAM_IDX["house"] if four else FAM_IDX["breaks"]
        hits = np.zeros((8, 16), dtype=np.float32)
        vels = np.zeros((8, 16), dtype=np.float32)
        for l in range(5):
            hits[l], vels[l] = lane_to_arrays(m.group(2 + l))
        if hits.sum() >= 3:
            samples.append((fam, (124.0 - 60.0) / 120.0 if four else (112.0 - 60.0) / 120.0, 0.06 if four else 0.14, hits, vels))

    # 3. GenerateSamplesGrooves.inc
    with open(os.path.join(GRAPH, "GenerateSamplesGrooves.inc")) as f:
        txt = f.read()
    skels, hats_g, ghosts_g = {}, {}, {}
    s_sec = txt.split("kGrooveHats")[0]
    h_sec = txt.split("kGrooveHats")[1].split("kGrooveGhosts")[0]
    g_sec = txt.split("kGrooveGhosts")[1]
    for m in re.finditer(r'\{\s*(\d+)\s*,\s*(\d+)\s*,\s*"([^"]{16})"\s*,\s*"([^"]{16})"\s*\}', s_sec):
        skels.setdefault(int(m.group(1)), []).append((m.group(3), m.group(4)))
    for m in re.finditer(r'\{\s*(\d+)\s*,\s*(\d+)\s*,\s*"([^"]{16})"\s*,\s*"([^"]{16})"\s*\}', h_sec):
        hats_g.setdefault(int(m.group(1)), []).append((m.group(3), m.group(4)))
    for m in re.finditer(r'\{\s*(\d+)\s*,\s*(\d+)\s*,\s*"([^"]{16})"\s*\}', g_sec):
        ghosts_g.setdefault(int(m.group(1)), []).append(m.group(3))

    rng = np.random.RandomState(SEED)
    for g_id, sk_list in skels.items():
        fam = FAM_IDX[GROOVE_GENRE_TO_FAM.get(g_id, "breaks")]
        h_list = hats_g.get(g_id, [("x.x.x.x.x.x.x.x.", "................")])
        gh_list = ghosts_g.get(g_id, ["................"])
        for k_str, s_str in sk_list:
            for _ in range(4):
                ch_str, oh_str = h_list[rng.randint(len(h_list))]
                gh_str = gh_list[rng.randint(len(gh_list))]
                sn_merged = list(s_str)
                for i in range(16):
                    if sn_merged[i] == '.' and gh_str[i] != '.':
                        sn_merged[i] = 'o'
                hits = np.zeros((8, 16), dtype=np.float32)
                vels = np.zeros((8, 16), dtype=np.float32)
                hits[0], vels[0] = lane_to_arrays(k_str)
                hits[1], vels[1] = lane_to_arrays("".join(sn_merged))
                hits[2], vels[2] = lane_to_arrays(ch_str)
                hits[3], vels[3] = lane_to_arrays(oh_str)
                samples.append((fam, (96.0 + rng.uniform(-12.0, 28.0) - 60.0) / 120.0, rng.uniform(0.05, 0.25), hits, vels))

    # 4. Drumazon 2 Roland TR-909 XML patterns (329 files with REAL shuffle, accents, velocities!)
    dr_files = glob.glob(os.path.join(MUSICAL, "2_grooves_rhythm", "drumazon2_patterns", "*.dr2seq"))
    dr_added = 0
    track_map = {"BD": 0, "SD": 1, "CH": 2, "OH": 3, "CP": 4, "LT": 5, "HT": 6, "RS": 7, "MT": 5}
    for p in dr_files:
        try:
            root = ET.parse(p).getroot()
            shuf = float(root.attrib.get("shuffle", "0")) / 100.0
            tags = (root.attrib.get("tags", "") + " " + os.path.basename(p)).lower()
            bpm_m = re.search(r"(\d{2,3})\s*bpm", tags)
            bpm = float(bpm_m.group(1)) if bpm_m else 124.0
            if "techno" in tags or "acid" in tags: fam = FAM_IDX["techno"]
            elif "house" in tags: fam = FAM_IDX["house"]
            elif "dnb" in tags or "jungle" in tags or "drum" in tags: fam = FAM_IDX["drum_and_bass"]
            elif "break" in tags or "broken" in tags: fam = FAM_IDX["breaks"]
            elif "trance" in tags: fam = FAM_IDX["trance"]
            elif "hip" in tags or "down" in tags or "dub" in tags: fam = FAM_IDX["downtempo"]
            elif "hard" in tags or "gabber" in tags: fam = FAM_IDX["hard"]
            else: fam = FAM_IDX["house"] if bpm >= 118 else FAM_IDX["breaks"]

            dyn = root.find("Dynamics")
            norm_v = float(dyn.attrib.get("normalVelocity", "70")) / 127.0 if dyn is not None else 0.58
            acc_v = float(dyn.attrib.get("accentedVelocity", "118")) / 127.0 if dyn is not None else 0.94

            hits = np.zeros((8, 16), dtype=np.float32)
            vels = np.zeros((8, 16), dtype=np.float32)
            tracks = root.find("Tracks")
            if tracks is None:
                continue
            for tr in tracks:
                lane = track_map.get(tr.tag)
                if lane is None:
                    continue
                steps = tr.attrib.get("steps", "")
                for i, ch in enumerate(steps[:16]):
                    if ch in ("O", "X", "F"):
                        hits[lane, i] = 1.0
                        vels[lane, i] = max(vels[lane, i], acc_v)
                    elif ch in ("o", "x", "f"):
                        hits[lane, i] = 1.0
                        vels[lane, i] = max(vels[lane, i], norm_v)
            if hits.sum() >= 3:
                samples.append((fam, np.clip((bpm - 60.0) / 120.0, 0.0, 1.0), np.clip(shuf * 0.35, 0.0, 0.30), hits, vels))
                dr_added += 1
        except Exception:
            continue

    print(f"  [GrooveNet data] {len(samples)} total grooves ({dr_added} from Drumazon 2 TR-909 XML with dynamics/shuffle)")
    return samples


def parse_note_lines_v3():
    """Returns list of (minor, is_bass, mood_v, energy_e, toks[16], vels[16], gates[16])."""
    items = []

    # A. GenerateSamplesNotes.inc (1,436 lines)
    with open(os.path.join(GRAPH, "GenerateSamplesNotes.inc")) as f:
        lines_sec = f.read().split("kNoteLines")[1]
    pat = re.compile(r'\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*"([^"]{16})"\s*,\s*"([^"]{16})"\s*\}')
    for m in pat.finditer(lines_sec):
        minor, bass = int(m.group(1)), int(m.group(2))
        dstr, vstr = m.group(4), m.group(5)
        toks = np.zeros(16, dtype=np.int64)
        vels = np.zeros(16, dtype=np.float32)
        gates = np.full(16, 0.5, dtype=np.float32)
        for t in range(16):
            if dstr[t] != '.':
                toks[t] = int(np.clip(ord(dstr[t]) - ord('a') + 1, 1, 15))
                vels[t] = np.clip(int(vstr[t]) / 9.0 if vstr[t].isdigit() else 0.72, 0.25, 1.0)
        for t in range(16):
            if toks[t] > 0:
                gap = 1
                while t + gap < 16 and toks[t + gap] == 0 and gap < 4:
                    gap += 1
                gates[t] = np.clip(0.32 + 0.16 * gap, 0.25, 0.92)
        dens = (toks > 0).mean()
        items.append((minor, bass, -0.35 if minor else 0.35, float(np.clip((dens - 0.45) * 2.2, -1.0, 1.0)), toks, vels, gates))

    # B. Scaler 3 Performance Patterns (1,137 patterns with REAL velocities, gate durations, and mood tags!)
    sp_path = os.path.join(SCALER3, "scaler3_performance_patterns.json")
    sp_added = 0
    if os.path.exists(sp_path):
        with open(sp_path) as f:
            sp_list = json.load(f)
        for p in sp_list:
            notes = p.get("notes") or []
            if len(notes) < 4:
                continue
            folder = (p.get("folder") or "").lower()
            is_bass = 1 if ("bass" in folder or "bass" in (p.get("name") or "").lower()) else 0
            mv, me = moods_to_ve(p.get("moods"), False)
            minor = 1 if mv < 0.0 else 0
            # Quantize to 16th-note grid (Scaler 3 uses 480 ticks/quarter -> 120 ticks/16th, 1920 ticks/bar)
            step_ticks = 120.0
            max_tick = max(n["start_tick"] for n in notes)
            n_bars = min(4, max(1, int(max_tick // 1920) + 1))
            min_pitch = min(n["pitch"] for n in notes)
            base_oct = (min_pitch // 12) * 12
            for bar in range(n_bars):
                b0 = bar * 1920
                toks = np.zeros(16, dtype=np.int64)
                vels = np.zeros(16, dtype=np.float32)
                gates = np.full(16, 0.5, dtype=np.float32)
                for n in notes:
                    rel = n["start_tick"] - b0
                    if 0 <= rel < 1920:
                        step = int(round(rel / step_ticks)) % 16
                        semi = n["pitch"] - base_oct
                        oct_off = max(0, min(1, semi // 12))
                        deg = pc_to_degree(semi % 12, bool(minor)) + oct_off * 7
                        tok = int(np.clip(deg + 1, 1, 15))
                        vel = np.clip(n["velocity"] / 127.0, 0.25, 1.0)
                        gate = np.clip(n["duration_ticks"] / (step_ticks * 2.0), 0.22, 0.95)
                        if toks[step] == 0 or vel > vels[step]:
                            toks[step] = tok
                            vels[step] = vel
                            gates[step] = gate
                if (toks > 0).sum() >= 3:
                    items.append((minor, is_bass, mv, me, toks, vels, gates))
                    sp_added += 1

    # C. Kontakt 8 MIDI files (2,206 .mid files: phrases, patterns, arps)
    k8_files = glob.glob(os.path.join(MUSICAL, "1_midi_harmonics", "kontakt8_tools", "**", "*.mid"), recursive=True)
    k8_added = 0
    for mf in k8_files:
        parsed = parse_midi_notes(mf)
        if not parsed:
            continue
        ppq, notes = parsed
        if len(notes) < 4:
            continue
        low_path = mf.lower()
        minor = 1 if any(w in low_path for w in ("minor", "dorian", "phrygian", "aeolian", "locrian", "dark", "sad")) else 0
        is_bass = 1 if ("bass" in low_path or np.median([n[2] for n in notes]) < 50) else 0
        bar_ticks = ppq * 4.0
        step_ticks = ppq / 4.0
        min_p = min(n[2] for n in notes)
        base_oct = (min_p // 12) * 12
        toks = np.zeros(16, dtype=np.int64)
        vels = np.zeros(16, dtype=np.float32)
        gates = np.full(16, 0.5, dtype=np.float32)
        for st_t, dur_t, pitch, vel in notes:
            if st_t >= bar_ticks:
                continue
            step = int(round(st_t / step_ticks)) % 16
            semi = pitch - base_oct
            deg = pc_to_degree(semi % 12, bool(minor)) + max(0, min(1, semi // 12)) * 7
            tok = int(np.clip(deg + 1, 1, 15))
            v = np.clip(vel / 127.0, 0.25, 1.0)
            g = np.clip(dur_t / (step_ticks * 2.0), 0.22, 0.95)
            if toks[step] == 0 or v > vels[step]:
                toks[step] = tok
                vels[step] = v
                gates[step] = g
        if (toks > 0).sum() >= 3:
            dens = (toks > 0).mean()
            items.append((minor, is_bass, -0.35 if minor else 0.35, float(np.clip((dens - 0.45) * 2.2, -1.0, 1.0)), toks, vels, gates))
            k8_added += 1

    print(f"  [NoteSeqNet data] {len(items)} total 16-step note lines ({sp_added} Scaler 3 bars + {k8_added} Kontakt 8 MIDI phrases)")
    return items


def log_norm(x, lo, hi):
    x = max(lo, min(hi, float(x)))
    return (math.log(x) - math.log(lo)) / (math.log(hi) - math.log(lo))

def flt_val(s, default):
    try:
        return float(s) if s != "" else default
    except Exception:
        return default

def parse_voices_v3():
    """Ingest ALL 4,198 mapped Vital+Diva presets PLUS ALL 20,815 Diva presets from diva_dsp_summary.csv!"""
    rows = []

    # A. Mapped Vital + Diva presets from GenerateSamplesVoices.inc
    osc_pat = r"\{\s*(\d+)\s*,\s*(\d+)\s*,\s*([-0-9.eE]+)f\s*,\s*(\d+)\s*,\s*([-0-9.eE]+)f\s*,\s*(-?\d+)\s*,\s*([-0-9.eE]+)f\s*\}"
    row_pat = re.compile(
        r"\{\s*(\d+)\s*,\s*" + osc_pat + r"\s*,\s*" + osc_pat +
        r"\s*,\s*(\d+)\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f"
        r"\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f"
        r"\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*(\d+)\s*\}"
    )
    with open(os.path.join(GRAPH, "GenerateSamplesVoices.inc")) as f:
        for m in row_pat.finditer(f.read()):
            g = m.groups()
            style = int(g[0])
            a = (int(g[1]), int(g[2]), float(g[3]), int(g[4]), float(g[5]), int(g[6]), float(g[7]))
            b = (int(g[8]), int(g[9]), float(g[10]), int(g[11]), float(g[12]), int(g[13]), float(g[14]))
            if not a[0] and b[0]:
                a, b = b, a
            if not a[0]:
                continue
            rows.append((style, a, b, int(g[15]), float(g[16]), float(g[17]), float(g[18]),
                         float(g[19]), float(g[20]), float(g[21]), float(g[22]),
                         float(g[23]), float(g[24]), float(g[25]), float(g[26])))

    # B. ALL 20,815 u-he Diva presets from diva_dsp_summary.csv!
    diva_csv = os.path.join(MUSICAL, "3_dsp_synthesis_schemas", "diva_analog_presets", "diva_dsp_summary.csv")
    diva_added = 0
    if os.path.exists(diva_csv):
        with open(diva_csv) as f:
            reader = csv.DictReader(f)
            for r in reader:
                cat = ((r.get("Category") or "") + " " + (r.get("Name") or "")).lower()
                if "bass" in cat or "sub" in cat or "808" in cat: style = 0
                elif "key" in cat or "piano" in cat or "organ" in cat or "ep" in cat or "chord" in cat: style = 1
                elif "lead" in cat or "brass" in cat or "solo" in cat: style = 2
                elif "pad" in cat or "string" in cat or "atmos" in cat or "drone" in cat or "choir" in cat: style = 3
                elif "seq" in cat or "arp" in cat or "pluck" in cat or "stab" in cat: style = 4
                elif "perc" in cat or "drum" in cat or "kick" in cat or "snare" in cat or "fx" in cat: style = 5
                else: style = 1

                # Diva VCF1.Freq is 0..150 (semitone-like -> Hz ~ 30 * 2^(freq/16)), Res is 0..100, ENV is 0..100
                freq_raw = flt_val(r.get("VCF1.Freq"), 75.0)
                cutoff = float(np.clip(45.0 * (2.0 ** (freq_raw / 18.0)), 80.0, 15000.0))
                res = float(np.clip(flt_val(r.get("VCF1.Res"), 20.0) / 150.0, 0.0, 0.62))
                famt = float(np.clip((flt_val(r.get("VCF1.FMDpt"), 30.0) - 10.0) / 22.0, -2.0, 4.5))
                vol1 = flt_val(r.get("OSC.Vol1"), 80.0) / 100.0
                vol2 = flt_val(r.get("OSC.Vol2"), 40.0) / 100.0
                vol3 = flt_val(r.get("OSC.Vol3"), 0.0) / 100.0
                voices = int(np.clip(flt_val(r.get("VCC.Voices"), 4.0), 1, 8))
                drift = float(np.clip(flt_val(r.get("VCC.Drift"), 15.0) * 0.45, 0.0, 45.0))

                # Diva envelope 0..100 -> exponential ms
                def env_ms(v, lo, hi):
                    u = np.clip(flt_val(v, 30.0) / 100.0, 0.0, 1.0)
                    return float(lo * ((hi / lo) ** u))

                aa = env_ms(r.get("ENV1.Atk"), 0.5, 1400.0)
                ad = env_ms(r.get("ENV1.Dec"), 35.0, 3200.0)
                as_ = float(np.clip(flt_val(r.get("ENV1.Sus"), 65.0) / 100.0, 0.0, 1.0))
                ar = env_ms(r.get("ENV1.Rel"), 25.0, 2200.0)
                fa = env_ms(r.get("ENV2.Atk"), 0.5, 380.0)
                fd = env_ms(r.get("ENV2.Dec"), 25.0, 2800.0)
                fs = float(np.clip(flt_val(r.get("ENV2.Sus"), 35.0) / 100.0, 0.0, 1.0))
                fr = env_ms(r.get("ENV2.Rel"), 25.0, 1800.0)

                b_on = 1 if (vol2 > 0.12 or vol3 > 0.12) else 0
                a_pos = float(np.clip(0.35 + 0.65 * vol1, 0.0, 1.0))
                b_pos = float(np.clip(0.20 + 0.75 * max(vol2, vol3), 0.0, 1.0))
                a_tbl = 1 if ("digital" in (r.get("OSC.Type") or "").lower() or style in (3, 4)) else 0
                a = (1, a_tbl, a_pos, max(1, min(8, voices)), drift, 0, max(0.2, vol1))
                b = (b_on, 0, b_pos, max(1, min(6, voices // 2 + 1)), drift * 1.15, 12 if (style in (2, 3) and vol3 > vol2) else 0, max(0.0, max(vol2, vol3)))
                rows.append((style, a, b, 1, cutoff, res, famt, fa, fd, fs, fr, aa, ad, as_, ar))
                diva_added += 1

    print(f"  [SynthNet data] {len(rows)} total synth presets ({diva_added} from Diva 20.8k CSV + {len(rows) - diva_added} Vital/Diva mapped)")
    return rows


# ---------------------------------------------------------------------------
# 2. Models (exact same C++ ABI as v2!)
# ---------------------------------------------------------------------------

class ChordNet(nn.Module):
    def __init__(self, z_dim=4, hid=48):
        super().__init__()
        self.gru = nn.GRU(20, hid, batch_first=True)
        self.deg_head = nn.Linear(hid, 7)
        self.qual_head = nn.Linear(hid, 4)

    def forward(self, x, h0=None):
        out, h = self.gru(x, h0)
        return self.deg_head(out), self.qual_head(out), h


class GrooveNet(nn.Module):
    def __init__(self, cond_dim=16, z_dim=12):
        super().__init__()
        self.enc1 = nn.Linear(257 + cond_dim, 128)
        self.enc2 = nn.Linear(128, 64)
        self.mu = nn.Linear(64, z_dim)
        self.logvar = nn.Linear(64, z_dim)
        self.dec1 = nn.Linear(z_dim + cond_dim, 96)
        self.dec2 = nn.Linear(96, 128)
        self.dec_out = nn.Linear(128, 257)

    def encode(self, x, c):
        h = F.silu(self.enc1(torch.cat([x, c], dim=-1)))
        h = F.silu(self.enc2(h))
        return self.mu(h), self.logvar(h).clamp(-6.0, 2.0)

    def decode(self, z, c):
        h = F.silu(self.dec1(torch.cat([z, c], dim=-1)))
        h = F.silu(self.dec2(h))
        return self.dec_out(h)

    def forward(self, x, c):
        mu, logvar = self.encode(x, c)
        z = mu + torch.exp(0.5 * logvar) * torch.randn_like(mu)
        return self.decode(z, c), mu, logvar


class NoteSeqNet(nn.Module):
    def __init__(self, vocab=16, emb_dim=16, hid=64):
        super().__init__()
        self.emb = nn.Embedding(vocab, emb_dim)
        self.gru = nn.GRU(emb_dim + 20, hid, batch_first=True)
        self.tok_head = nn.Linear(hid, vocab)
        self.vel_head = nn.Linear(hid, 1)
        self.gate_head = nn.Linear(hid, 1)

    def forward(self, prev_tok, step_cond, h0=None):
        out, h = self.gru(torch.cat([self.emb(prev_tok), step_cond], dim=-1), h0)
        return self.tok_head(out), torch.sigmoid(self.vel_head(out)).squeeze(-1), torch.sigmoid(self.gate_head(out)).squeeze(-1), h


class SynthNet(nn.Module):
    def __init__(self, y_dim=29, cond_dim=23, z_dim=16):
        super().__init__()
        self.z_dim = z_dim
        self.enc1 = nn.Linear(y_dim + cond_dim, 128)
        self.enc2 = nn.Linear(128, 64)
        self.mu = nn.Linear(64, z_dim)
        self.logvar = nn.Linear(64, z_dim)
        self.dec1 = nn.Linear(z_dim + cond_dim, 128)
        self.dec2 = nn.Linear(128, 128)
        self.dec_out = nn.Linear(128, y_dim)

    def encode(self, y, c):
        h = F.silu(self.enc1(torch.cat([y, c], dim=-1)))
        h = F.silu(self.enc2(h))
        return self.mu(h), self.logvar(h).clamp(-6.0, 2.0)

    def decode(self, z, c):
        h = F.silu(self.dec1(torch.cat([z, c], dim=-1)))
        h = F.silu(self.dec2(h))
        return self.dec_out(h)

    def forward(self, y, c):
        mu, logvar = self.encode(y, c)
        z = mu + torch.exp(0.5 * logvar) * torch.randn_like(mu)
        return self.decode(z, c), mu, logvar


def kmeans_numpy(X, k=8, iters=30, seed=42):
    rng = np.random.RandomState(seed)
    N, D = X.shape
    if N <= k:
        c = np.zeros((k, D), dtype=np.float32); c[:N] = X
        return c, np.full((k, D), 0.35, dtype=np.float32)
    centers = [X[rng.randint(N)]]
    for _ in range(1, k):
        dists = np.min([np.sum((X - c) ** 2, axis=1) for c in centers], axis=0)
        centers.append(X[rng.choice(N, p=dists / (dists.sum() + 1e-12))])
    C = np.stack(centers, axis=0).astype(np.float32)
    for _ in range(iters):
        lbl = np.argmin(np.sum((X[:, None, :] - C[None, :, :]) ** 2, axis=2), axis=1)
        for j in range(k):
            pts = X[lbl == j]
            if len(pts) > 0: C[j] = pts.mean(axis=0)
    lbl = np.argmin(np.sum((X[:, None, :] - C[None, :, :]) ** 2, axis=2), axis=1)
    S = np.full((k, D), 0.35, dtype=np.float32)
    for j in range(k):
        pts = X[lbl == j]
        if len(pts) >= 3: S[j] = np.clip(pts.std(axis=0), 0.15, 1.2)
    return C, S


# ---------------------------------------------------------------------------
# 3. Training Loops
# ---------------------------------------------------------------------------

def train_chord_net():
    print("\n[1/4 ChordNet v3]")
    rows = parse_chords_v3()
    rng = np.random.RandomState(SEED)
    rng.shuffle(rows)
    split = int(0.85 * len(rows))
    train_data, val_data = rows[:split], rows[split:]

    def make_tensors(items):
        B = len(items)
        X = np.zeros((B, 4, 20), dtype=np.float32)
        Yd = np.zeros((B, 4), dtype=np.int64)
        Yq = np.zeros((B, 4), dtype=np.int64)
        for i, (minor, mv, me, degs, quals) in enumerate(items):
            z = rng.randn(4).astype(np.float32) * 0.5
            for t in range(4):
                X[i, t, 7 if t == 0 else degs[t - 1]] = 1.0
                X[i, t, 8 + t] = 1.0
                X[i, t, 12] = float(minor)
                X[i, t, 13] = mv
                X[i, t, 14] = me
                X[i, t, 15] = 0.5
                X[i, t, 16:20] = z
                Yd[i, t] = degs[t]
                Yq[i, t] = quals[t]
        return torch.from_numpy(X).to(DEV), torch.from_numpy(Yd).to(DEV), torch.from_numpy(Yq).to(DEV)

    Xtr, Ydtr, Yqtr = make_tensors(train_data)
    Xva, Ydva, Yqva = make_tensors(val_data)

    model = ChordNet().to(DEV)
    opt = torch.optim.AdamW(model.parameters(), lr=3e-3, weight_decay=1e-4)
    best_val, best_state, best_acc = 1e9, None, 0.0
    for ep in range(1, 91):
        model.train()
        perm = torch.randperm(len(Xtr), device=DEV)
        for s in range(0, len(Xtr), 256):
            ii = perm[s:s+256]
            ld, lq, _ = model(Xtr[ii])
            loss = F.cross_entropy(ld.reshape(-1, 7), Ydtr[ii].reshape(-1)) + 0.4 * F.cross_entropy(lq.reshape(-1, 4), Yqtr[ii].reshape(-1))
            opt.zero_grad(); loss.backward(); opt.step()
        model.eval()
        with torch.no_grad():
            ldv, lqv, _ = model(Xva)
            vl = F.cross_entropy(ldv.reshape(-1, 7), Ydva.reshape(-1)).item()
            acc = (ldv.argmax(-1) == Ydva).float().mean().item()
            qacc = (lqv.argmax(-1) == Yqva).float().mean().item()
        if vl < best_val:
            best_val, best_acc, best_qacc = vl, acc, qacc
            best_state = {k: v.detach().cpu().clone() for k, v in model.state_dict().items()}
    model.load_state_dict(best_state)
    print(f"  ChordNet v3 best val NLL: {best_val:.3f} (ppl={math.exp(best_val):.2f}), deg acc: {best_acc*100:.1f}%, voicing acc: {best_qacc*100:.1f}%")
    return model.cpu()


def train_groove_net():
    print("\n[2/4 GrooveNet v3]")
    samples = parse_grooves_v3()
    rng = np.random.RandomState(SEED)
    rng.shuffle(samples)
    split = int(0.85 * len(samples))
    train_s, val_s = samples[:split], samples[split:]

    def build_t(items):
        N = len(items)
        X = np.zeros((N, 257), dtype=np.float32)
        C = np.zeros((N, 16), dtype=np.float32)
        for i, (fam, bpm_n, swing, hits, vels) in enumerate(items):
            X[i, :128] = hits.reshape(-1)
            X[i, 128:256] = vels.reshape(-1)
            X[i, 256] = min(1.0, max(0.0, swing * 3.0))
            C[i, fam] = 1.0
            C[i, 12] = np.clip(bpm_n, 0.0, 1.0)
            C[i, 13] = np.clip((hits[:4].sum() / 64.0 - 0.25) * 3.0, -1.0, 1.0)
            C[i, 14] = np.clip((hits[:4, 1::2].sum() / max(1.0, hits[:4].sum()) - 0.35) * 2.0, -1.0, 1.0)
            C[i, 15] = 0.5
        return torch.from_numpy(X).to(DEV), torch.from_numpy(C).to(DEV)

    Xtr, Ctr = build_t(train_s)
    Xva, Cva = build_t(val_s)

    model = GrooveNet().to(DEV)
    opt = torch.optim.AdamW(model.parameters(), lr=2.5e-3, weight_decay=1e-4)
    best_val, best_state, best_f1 = 1e9, None, 0.0
    for ep in range(1, 151):
        model.train()
        perm = torch.randperm(len(Xtr), device=DEV)
        beta = min(0.05, 0.05 * ep / 45.0)
        for s in range(0, len(Xtr), 128):
            ii = perm[s:s+128]
            xb, cb = Xtr[ii], Ctr[ii]
            out, mu, logvar = model(xb, cb)
            bce = F.binary_cross_entropy_with_logits(out[:, :128], xb[:, :128])
            vmse = ((torch.sigmoid(out[:, 128:256]) - xb[:, 128:256]) ** 2 * (xb[:, :128] + 0.1)).mean()
            smse = F.mse_loss(torch.sigmoid(out[:, 256]), xb[:, 256])
            kl = -0.5 * torch.mean(1 + logvar - mu.pow(2) - logvar.exp())
            loss = bce + 0.5 * vmse + 0.25 * smse + beta * kl
            opt.zero_grad(); loss.backward(); opt.step()
        model.eval()
        with torch.no_grad():
            outv, _, _ = model(Xva, Cva)
            vbce = F.binary_cross_entropy_with_logits(outv[:, :128], Xva[:, :128]).item()
            pred = (torch.sigmoid(outv[:, :128]) > 0.5).float()
            tp = (pred * Xva[:, :128]).sum().item()
            fp = (pred * (1 - Xva[:, :128])).sum().item()
            fn = ((1 - pred) * Xva[:, :128]).sum().item()
            f1 = 2 * tp / max(1e-6, 2 * tp + fp + fn)
        if vbce < best_val:
            best_val, best_f1 = vbce, f1
            best_state = {k: v.detach().cpu().clone() for k, v in model.state_dict().items()}
    model.load_state_dict(best_state)
    print(f"  GrooveNet v3 best val BCE: {best_val:.4f}, recon F1: {best_f1*100:.1f}%")
    return model.cpu()


def train_note_seq_net():
    print("\n[3/4 NoteSeqNet v3]")
    items = parse_note_lines_v3()
    rng = np.random.RandomState(SEED)
    rng.shuffle(items)
    split = int(0.85 * len(items))
    tr_items, va_items = items[:split], items[split:]

    def build_t(data):
        N = len(data)
        prev_tok = np.zeros((N, 16), dtype=np.int64)
        tgt_tok = np.zeros((N, 16), dtype=np.int64)
        tgt_vel = np.zeros((N, 16), dtype=np.float32)
        tgt_gate = np.zeros((N, 16), dtype=np.float32)
        step_cond = np.zeros((N, 16, 20), dtype=np.float32)
        for i, (minor, is_bass, mv, me, toks, vels, gates) in enumerate(data):
            z = rng.randn(8).astype(np.float32) * 0.5
            bpm_n = rng.uniform(0.2, 0.8)
            for t in range(16):
                prev_tok[i, t] = 0 if t == 0 else toks[t - 1]
                tgt_tok[i, t] = toks[t]
                tgt_vel[i, t] = vels[t]
                tgt_gate[i, t] = gates[t]
                ph = 2.0 * math.pi * t / 16.0
                step_cond[i, t, 0] = math.sin(ph)
                step_cond[i, t, 1] = math.cos(ph)
                step_cond[i, t, 2] = 1.0 if (t % 4 == 0) else 0.0
                step_cond[i, t, 3] = 1.0 if (t % 4 == 0) else 0.0
                step_cond[i, t, 4] = float(is_bass)
                step_cond[i, t, 5] = float(minor)
                step_cond[i, t, 6] = me
                step_cond[i, t, 7] = mv
                step_cond[i, t, 8] = 0.0
                step_cond[i, t, 9] = 0.5
                step_cond[i, t, 10] = 0.0
                step_cond[i, t, 11] = bpm_n
                step_cond[i, t, 12:20] = z
        return (torch.from_numpy(prev_tok).to(DEV), torch.from_numpy(step_cond).to(DEV),
                torch.from_numpy(tgt_tok).to(DEV), torch.from_numpy(tgt_vel).to(DEV), torch.from_numpy(tgt_gate).to(DEV))

    Ptr, Ctr, Ytr, Vtr, Gtr = build_t(tr_items)
    Pva, Cva, Yva, Vva, Gva = build_t(va_items)

    model = NoteSeqNet().to(DEV)
    opt = torch.optim.AdamW(model.parameters(), lr=3e-3, weight_decay=1e-4)
    best_val, best_state, best_acc = 1e9, None, 0.0
    for ep in range(1, 81):
        model.train()
        perm = torch.randperm(len(Ptr), device=DEV)
        for s in range(0, len(Ptr), 256):
            ii = perm[s:s+256]
            lt, pv, pg, _ = model(Ptr[ii], Ctr[ii])
            ce = F.cross_entropy(lt.reshape(-1, 16), Ytr[ii].reshape(-1))
            mask = (Ytr[ii] > 0).float()
            vloss = (((pv - Vtr[ii]) ** 2) * mask).sum() / mask.sum().clamp(min=1.0)
            gloss = (((pg - Gtr[ii]) ** 2) * mask).sum() / mask.sum().clamp(min=1.0)
            loss = ce + 0.8 * vloss + 0.5 * gloss
            opt.zero_grad(); loss.backward(); opt.step()
        model.eval()
        with torch.no_grad():
            ltv, _, _, _ = model(Pva, Cva)
            vce = F.cross_entropy(ltv.reshape(-1, 16), Yva.reshape(-1)).item()
            vacc = (ltv.argmax(-1) == Yva).float().mean().item()
        if vce < best_val:
            best_val, best_acc = vce, vacc
            best_state = {k: v.detach().cpu().clone() for k, v in model.state_dict().items()}
    model.load_state_dict(best_state)
    print(f"  NoteSeqNet v3 best val NLL: {best_val:.3f} (ppl={math.exp(best_val):.2f}), step acc: {best_acc*100:.1f}%")
    return model.cpu()


def train_synth_net():
    print("\n[4/4 SynthNet v3]")
    rows = parse_voices_v3()
    rng = np.random.RandomState(SEED)
    N = len(rows)
    Y = np.zeros((N, 29), dtype=np.float32)
    C = np.zeros((N, 23), dtype=np.float32)
    roles = np.zeros(N, dtype=np.int64)

    for i, (style, a, b, flt, cutoff, res, famt, fa, fd, fs, fr, aa, ad, as_, ar) in enumerate(rows):
        roles[i] = style
        a_on, a_tbl, a_pos, a_uni, a_det, a_semi, a_lvl = a
        b_on, b_tbl, b_pos, b_uni, b_det, b_semi, b_lvl = b
        cut_n = log_norm(max(60.0, cutoff), 60.0, 16000.0)
        aa_n = log_norm(max(0.5, aa), 0.5, 1500.0)
        ad_n = log_norm(max(30.0, ad), 30.0, 3500.0)
        ar_n = log_norm(max(20.0, ar), 20.0, 2500.0)
        fa_n = log_norm(max(0.5, fa), 0.5, 400.0)
        fd_n = log_norm(max(20.0, fd), 20.0, 3000.0)
        fr_n = log_norm(max(20.0, fr), 20.0, 2000.0)
        rel_semi = float(np.clip(b_semi - a_semi, -12, 12)) / 12.0 if b_on else 0.0
        b_mix = float(np.clip(b_lvl / max(0.05, a_lvl + b_lvl), 0.0, 0.7)) if b_on else 0.0

        tone_c = np.clip((cut_n - 0.52) * 2.2 + 0.15 * (famt / 4.0) + rng.uniform(-0.18, 0.18), -1.0, 1.0)
        is_fast = (aa < 18.0 and ad < 650.0)
        is_pad = (style == 3 or aa > 120.0 or ar > 700.0)
        energy_c = np.clip((0.5 if is_fast else -0.3) + 0.25 * (res / 0.6) - 0.4 * aa_n + rng.uniform(-0.25, 0.25), -1.0, 1.0)
        space_c = np.clip((ar_n - 0.45) * 1.6 + 0.3 * (a_uni / 8.0) + (0.35 if is_pad else -0.1) + rng.uniform(-0.2, 0.2), -1.0, 1.0)
        mood_c = np.clip(0.5 * tone_c - 0.2 * (res / 0.6) + rng.uniform(-0.35, 0.35), -1.0, 1.0)

        note_dens = np.clip(0.72 - 0.48 * aa_n - 0.22 * ar_n + rng.uniform(-0.12, 0.12), 0.08, 0.95)
        med_pitch = 0.22 if style == 0 else (0.68 if style == 2 else 0.50) + rng.uniform(-0.08, 0.08)
        pitch_span = np.clip(0.25 + 0.35 * (style in (2, 4)) + rng.uniform(-0.1, 0.1), 0.05, 0.9)
        vel_mean = np.clip(0.68 + 0.2 * energy_c + rng.uniform(-0.08, 0.08), 0.3, 0.98)
        vel_std = np.clip(0.14 + 0.08 * rng.rand(), 0.02, 0.35)
        gate_mean = np.clip(0.32 + 0.52 * as_ + 0.15 * ar_n + rng.uniform(-0.08, 0.08), 0.15, 0.95)
        syncop = np.clip(0.35 + 0.25 * energy_c + rng.uniform(-0.15, 0.15), 0.0, 1.0)
        kick_dens = np.clip(0.25 + 0.15 * energy_c + rng.uniform(-0.1, 0.1), 0.0, 0.8)
        harm_dens = np.clip(0.75 if style in (1, 3) else 0.25, 0.1, 0.95)
        pluck_hint = 1.0 if (aa < 8.0 and as_ < 0.30 and ad < 800.0) else 0.0

        lfo_depth = np.clip(0.12 + 0.25 * space_c + (0.22 if is_pad else 0.0) + 0.1 * rng.rand(), 0.0, 0.85)
        lfo_rate = np.clip(0.20 + 0.35 * note_dens + 0.15 * energy_c, 0.05, 0.90)
        drive = np.clip(0.18 + 0.30 * max(0.0, energy_c) + (0.18 if style == 0 else 0.0) - 0.15 * max(0.0, space_c), 0.0, 0.85)
        chorus = np.clip(0.15 + 0.30 * max(0.0, space_c) + (0.20 if style in (1, 3) else 0.0) - (0.20 if style == 0 else 0.0), 0.0, 0.75)
        rev_mix = np.clip(0.14 + 0.32 * max(0.0, space_c) + (0.24 if is_pad else 0.0) - 0.18 * note_dens - (0.15 if style == 0 else 0.0), 0.0, 0.72)
        rev_dec = np.clip(0.25 + 0.42 * max(0.0, space_c) + (0.25 if is_pad else 0.0) - 0.22 * note_dens, 0.08, 0.92)
        dly_mix = np.clip(0.08 + 0.22 * max(0.0, space_c) + (0.15 if pluck_hint > 0.5 else 0.0) - (0.12 if style == 0 else 0.0), 0.0, 0.55)

        Y[i] = [
            np.clip(a_pos, 0.0, 1.0), np.clip((a_uni - 1.0) / 7.0, 0.0, 1.0), np.clip(a_det / 50.0, 0.0, 1.0),
            1.0 if a_tbl > 0 else 0.0, 1.0 if b_on else 0.0, np.clip(b_pos, 0.0, 1.0),
            np.clip((b_uni - 1.0) / 7.0, 0.0, 1.0), np.clip(b_det / 50.0, 0.0, 1.0), 0.5 * (rel_semi + 1.0),
            b_mix, 1.0 if (flt in (1, 2, 3)) else 0.0, cut_n, np.clip(res / 0.65, 0.0, 1.0),
            np.clip((famt + 3.0) / 8.0, 0.0, 1.0), fa_n, fd_n, np.clip(fs, 0.0, 1.0), fr_n,
            aa_n, ad_n, np.clip(as_, 0.0, 1.0), ar_n,
            lfo_depth, lfo_rate, drive, chorus, rev_mix, rev_dec, dly_mix,
        ]
        C[i, style] = 1.0
        C[i, 6:13] = [tone_c, energy_c, space_c, mood_c, 0.5, rng.uniform(0.2, 0.8), float(rng.rand() < 0.5)]
        C[i, 13:23] = [note_dens, med_pitch, pitch_span, vel_mean, vel_std, gate_mean, syncop, kick_dens, harm_dens, pluck_hint]

    idx_all = rng.permutation(N)
    split = int(0.85 * N)
    Ytr, Ctr = torch.from_numpy(Y[idx_all[:split]]).to(DEV), torch.from_numpy(C[idx_all[:split]]).to(DEV)
    Yva, Cva = torch.from_numpy(Y[idx_all[split:]]).to(DEV), torch.from_numpy(C[idx_all[split:]]).to(DEV)

    model = SynthNet().to(DEV)
    opt = torch.optim.AdamW(model.parameters(), lr=2.5e-3, weight_decay=1e-4)
    best_val, best_state, best_r2 = 1e9, None, 0.0
    for ep in range(1, 101):
        model.train()
        perm = torch.randperm(len(Ytr), device=DEV)
        beta = min(0.015, 0.015 * ep / 35.0)
        for s in range(0, len(Ytr), 512):
            ii = perm[s:s+512]
            out, mu, logvar = model(Ytr[ii], Ctr[ii])
            mse = F.mse_loss(torch.sigmoid(out), Ytr[ii])
            kl = -0.5 * torch.mean(1 + logvar - mu.pow(2) - logvar.exp())
            loss = mse + beta * kl
            opt.zero_grad(); loss.backward(); opt.step()
        model.eval()
        with torch.no_grad():
            pv = torch.sigmoid(model(Yva, Cva)[0])
            vmse = F.mse_loss(pv, Yva).item()
            r2 = (1.0 - ((Yva - pv) ** 2).sum(0) / ((Yva - Yva.mean(0)) ** 2).sum(0).clamp(min=1e-6)).mean().item()
        if vmse < best_val:
            best_val, best_r2 = vmse, r2
            best_state = {k: v.detach().cpu().clone() for k, v in model.state_dict().items()}
    model.load_state_dict(best_state)
    print(f"  SynthNet v3 best val MSE: {best_val:.5f}, mean R2 across 29 DSP+FX params: {best_r2:.3f}")

    # Instrument Clustering across ALL 25,000+ presets
    model.eval()
    Z_chunks = []
    with torch.no_grad():
        for s in range(0, N, 2048):
            mu_b, _ = model.encode(torch.from_numpy(Y[s:s+2048]).to(DEV), torch.from_numpy(C[s:s+2048]).to(DEV))
            Z_chunks.append(mu_b.cpu().numpy())
    Z_all = np.concatenate(Z_chunks, axis=0)

    K = 8
    cluster_mu = np.zeros((6, K, model.z_dim), dtype=np.float32)
    cluster_sd = np.zeros((6, K, model.z_dim), dtype=np.float32)
    for r in range(6):
        pts = Z_all[roles == r]
        if len(pts) < K:
            pts = Z_all
        cluster_mu[r], cluster_sd[r] = kmeans_numpy(pts, k=K, iters=30, seed=SEED + r)
        print(f"    Role {r} ({len(Z_all[roles == r])} presets) -> {K} latent timbre clusters (mean std {cluster_sd[r].mean():.2f})")
    return model.cpu(), cluster_mu, cluster_sd


def fmt_arr(name, arr):
    flat = np.asarray(arr, dtype=np.float32).reshape(-1)
    lines = [f"static constexpr float {name}[{len(flat)}] = {{"]
    for i in range(0, len(flat), 10):
        lines.append("   " + ", ".join(f"{float(v):.6g}f" for v in flat[i:i+10]) + ",")
    lines.append("};")
    return "\n".join(lines)


def export_all(chord_net, groove_net, note_net, synth_net, cluster_mu, cluster_sd):
    parts = [
        "// Generated by tools/universe/train_neural_samplegen.py (v3, PyTorch MPS).",
        "// Trained on: 25k Vital+Diva synth presets, Scaler 3 mood-tagged chord sets & performance patterns,",
        "// Kontakt 8 MIDI phrases, Drumazon 2 TR-909 patterns, and Groove MIDI.",
        "// Do not edit by hand: re-run train_neural_samplegen.py.",
        "#pragma once",
        "",
        "namespace NeuralSampleWeights",
        "{",
    ]
    for k in ("gru.weight_ih_l0", "gru.weight_hh_l0", "gru.bias_ih_l0", "gru.bias_hh_l0",
              "deg_head.weight", "deg_head.bias", "qual_head.weight", "qual_head.bias"):
        parts.append(fmt_arr("kChord_" + k.replace(".", "_"), chord_net.state_dict()[k].numpy()))
    for k in ("dec1.weight", "dec1.bias", "dec2.weight", "dec2.bias", "dec_out.weight", "dec_out.bias"):
        parts.append(fmt_arr("kGroove_" + k.replace(".", "_"), groove_net.state_dict()[k].numpy()))
    for k in ("emb.weight", "gru.weight_ih_l0", "gru.weight_hh_l0", "gru.bias_ih_l0", "gru.bias_hh_l0",
              "tok_head.weight", "tok_head.bias", "vel_head.weight", "vel_head.bias", "gate_head.weight", "gate_head.bias"):
        parts.append(fmt_arr("kNote_" + k.replace(".", "_"), note_net.state_dict()[k].numpy()))
    for k in ("dec1.weight", "dec1.bias", "dec2.weight", "dec2.bias", "dec_out.weight", "dec_out.bias"):
        parts.append(fmt_arr("kSynth_" + k.replace(".", "_"), synth_net.state_dict()[k].numpy()))
    parts.append(fmt_arr("kSynth_cluster_mu", cluster_mu))
    parts.append(fmt_arr("kSynth_cluster_sd", cluster_sd))
    parts.append("} // namespace NeuralSampleWeights\n")
    with open(OUT_INC, "w") as f:
        f.write("\n".join(parts))
    print(f"\nExported v3 weights to {OUT_INC}")


def main():
    t0 = time.time()
    print(f"Training v3 Twin-Brain Neural Sample Generator on {DEV}...")
    chord_net = train_chord_net()
    groove_net = train_groove_net()
    note_net = train_note_seq_net()
    synth_net, c_mu, c_sd = train_synth_net()
    export_all(chord_net, groove_net, note_net, synth_net, c_mu, c_sd)
    print(f"Done in {time.time() - t0:.1f}s.")


if __name__ == "__main__":
    main()
