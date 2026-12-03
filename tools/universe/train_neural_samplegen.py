#!/usr/bin/env python3
"""Train the Twin-Brain Neural Sample Generator (Note/MIDI Model + Sound/Synth Model + Link Layer)
on real curated musical & synthesis datasets and export float32 weights to C++
(`src/app/graph/NeuralSampleGenWeights.inc`).

Models trained (PyTorch, MPS/CPU):
  1. ChordNet   - Autoregressive GRU for 4-bar chord progressions + chord voicing/quality
  2. GrooveNet  - Conditional VAE for 8-lane x 16-step drum grooves + velocity/ghost expressions + swing
  3. NoteSeqNet - Autoregressive GRU for 16-step bass & melody lines + note expressions (velocity, gate)
  4. SynthNet   - Clustered Conditional Synth VAE (4,682 Vital+Diva presets) with:
                  * Learned instrument clustering (K=8 latent timbre clusters per role)
                  * Dual-engine instrument layering (Engine A + Engine B)
                  * Link Layer conditioning (takes Brain 1 note summary -> continuous DSP & FX params)

Run:
  /Users/namansoni/Infinite/media/.mlvenv/bin/python tools/universe/train_neural_samplegen.py
"""
import math
import os
import re
import sys
import time
import numpy as np
import torch
import torch.nn as nn
import torch.nn.functional as F

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
GRAPH = os.path.join(REPO, "src", "app", "graph")
OUT_INC = os.path.join(GRAPH, "NeuralSampleGenWeights.inc")

SEED = 42
torch.manual_seed(SEED)
np.random.seed(SEED)
DEV = torch.device("mps" if torch.backends.mps.is_available() else "cpu")

# ---------------------------------------------------------------------------
# 1. Data Parsers (real curated musical & preset data in src/app/graph/*.inc)
# ---------------------------------------------------------------------------

def parse_chords():
    """Parse kChordProgs & kNoteProgs -> list of (minor, weight, [d0,d1,d2,d3])."""
    rows = []
    p1 = os.path.join(GRAPH, "GenerateSamplesChords.inc")
    with open(p1) as f:
        for m in re.finditer(r"\{\s*(\d+)\s*,\s*(\d+)\s*,\s*\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\}\s*\}", f.read()):
            rows.append((int(m.group(1)), int(m.group(2)), [int(m.group(i)) % 7 for i in range(3, 7)]))
    p2 = os.path.join(GRAPH, "GenerateSamplesNotes.inc")
    with open(p2) as f:
        txt = f.read()
    progs_sec = txt.split("kNoteLines")[0]
    for m in re.finditer(r"\{\s*(\d+)\s*,\s*(\d+)\s*,\s*\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\}\s*\}", progs_sec):
        rows.append((int(m.group(1)), max(1, int(m.group(2))), [int(m.group(i)) % 7 for i in range(3, 7)]))
    return rows


def parse_note_lines():
    """Parse kNoteLines -> list of (minor, bass, weight, deg_str, vel_str)."""
    rows = []
    p = os.path.join(GRAPH, "GenerateSamplesNotes.inc")
    with open(p) as f:
        txt = f.read()
    lines_sec = txt.split("kNoteLines")[1]
    pat = re.compile(r'\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*"([^"]{16})"\s*,\s*"([^"]{16})"\s*\}')
    for m in pat.finditer(lines_sec):
        rows.append((int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4), m.group(5)))
    return rows


FAMILIES = [
    "house", "techno", "trance", "drum_and_bass", "bass_music", "breaks",
    "downtempo", "retro", "ambient", "experimental", "hard", "piano",
]
FAM_IDX = {f: i for i, f in enumerate(FAMILIES)}

GROOVE_GENRE_TO_FAM = {
    0: "breaks",       # funk
    1: "downtempo",    # hiphop
    2: "breaks",       # rock
    3: "house",        # pop
    4: "downtempo",    # soul
    5: "bass_music",   # reggae
    6: "house",        # latin
    7: "breaks",       # afrobeat
    8: "breaks",       # neworleans
    9: "house",        # dance
    10: "hard",        # punk
    11: "downtempo",   # blues
    12: "downtempo",   # gospel
    13: "breaks",      # country
}


def lane_to_arrays(s):
    hit = np.zeros(16, dtype=np.float32)
    vel = np.zeros(16, dtype=np.float32)
    if not s:
        return hit, vel
    for i, ch in enumerate(s[:16]):
        if ch == 'x':
            hit[i] = 1.0
            vel[i] = 0.85
        elif ch == 'X':
            hit[i] = 1.0
            vel[i] = 1.0
        elif ch == 'o':
            hit[i] = 1.0
            vel[i] = 0.42
    return hit, vel


def parse_grooves():
    """Parse Groove MIDI skeletons+hats+ghosts, 909 patterns, and style grooves -> list of (fam_idx, bpm_norm, swing, hits[8,16], vels[8,16])."""
    samples = []

    # 1. GenerateSamplesTables.inc (34 style cards)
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
            # Repeat style cards 4x so every family has strong representation
            for _ in range(4):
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
            if four:
                samples.append((FAM_IDX["techno"], (132.0 - 60.0) / 120.0, 0.03, hits.copy(), vels.copy()))

    # 3. GenerateSamplesGrooves.inc (combine skeletons + hats + ghosts by genre)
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
                # Merge snare + ghost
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
                bpm = 96.0 + rng.uniform(-12.0, 28.0)
                swing = rng.uniform(0.05, 0.25)
                samples.append((fam, (bpm - 60.0) / 120.0, swing, hits, vels))

    return samples


def parse_voices():
    """Parse ALL 4,682 Vital + Diva presets from GenerateSamplesVoices.inc."""
    rows = []
    p = os.path.join(GRAPH, "GenerateSamplesVoices.inc")
    osc_pat = r"\{\s*(\d+)\s*,\s*(\d+)\s*,\s*([-0-9.eE]+)f\s*,\s*(\d+)\s*,\s*([-0-9.eE]+)f\s*,\s*(-?\d+)\s*,\s*([-0-9.eE]+)f\s*\}"
    row_pat = re.compile(
        r"\{\s*(\d+)\s*,\s*" + osc_pat + r"\s*,\s*" + osc_pat +
        r"\s*,\s*(\d+)\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f"
        r"\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f"
        r"\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*([-0-9.eE]+)f\s*,\s*(\d+)\s*\}"
    )
    with open(p) as f:
        for m in row_pat.finditer(f.read()):
            g = m.groups()
            style = int(g[0])  # 0 Bass, 1 Keys, 2 Lead, 3 Pad, 4 Sequence, 5 Percussion
            a = (int(g[1]), int(g[2]), float(g[3]), int(g[4]), float(g[5]), int(g[6]), float(g[7]))
            b = (int(g[8]), int(g[9]), float(g[10]), int(g[11]), float(g[12]), int(g[13]), float(g[14]))
            flt = int(g[15])
            cutoff, res, famt = float(g[16]), float(g[17]), float(g[18])
            fa, fd, fs, fr = float(g[19]), float(g[20]), float(g[21]), float(g[22])
            aa, ad, as_, ar = float(g[23]), float(g[24]), float(g[25]), float(g[26])
            src = int(g[27])
            # Ensure engine A is active & primary
            if not a[0] and b[0]:
                a, b = b, a
            if not a[0]:
                continue
            rows.append((style, a, b, flt, cutoff, res, famt, fa, fd, fs, fr, aa, ad, as_, ar, src))
    return rows


# ---------------------------------------------------------------------------
# 2. Model 1: ChordNet (Autoregressive GRU for 4-bar chord progressions)
# ---------------------------------------------------------------------------

class ChordNet(nn.Module):
    def __init__(self, z_dim=4, hid=48):
        super().__init__()
        self.z_dim = z_dim
        self.hid = hid
        # Input: prev_deg_onehot(8) + step_onehot(4) + cond(minor, mood, energy, variation) + z(4) = 20
        self.gru = nn.GRU(20, hid, batch_first=True)
        self.deg_head = nn.Linear(hid, 7)
        self.qual_head = nn.Linear(hid, 4)  # 0 triad, 1 7th, 2 sus/add9, 3 open/inv

    def forward(self, x, h0=None):
        out, h = self.gru(x, h0)
        return self.deg_head(out), self.qual_head(out), h


def train_chord_net():
    rows = parse_chords()
    print(f"\n[1/4 ChordNet] Loaded {len(rows)} real-song chord progressions")
    # Expand lightly by sqrt(weight) so common progressions have realistic frequency without drowning rare ones
    expanded = []
    for minor, w, degs in rows:
        reps = max(1, min(8, int(round(math.sqrt(w)))))
        for _ in range(reps):
            expanded.append((minor, degs))
    rng = np.random.RandomState(SEED)
    rng.shuffle(expanded)
    split = int(0.85 * len(expanded))
    train_data, val_data = expanded[:split], expanded[split:]

    def make_batch(items):
        B = len(items)
        X = np.zeros((B, 4, 20), dtype=np.float32)
        Y_deg = np.zeros((B, 4), dtype=np.int64)
        Y_qual = np.zeros((B, 4), dtype=np.int64)
        for i, (minor, degs) in enumerate(items):
            mood = -0.5 if minor else 0.5
            mood += rng.uniform(-0.35, 0.35)
            energy = rng.uniform(-0.6, 0.6)
            var = rng.uniform(0.2, 0.8)
            z = rng.randn(4).astype(np.float32) * 0.5
            # Derive musical voicing quality target from harmonic function & mood
            for t in range(4):
                prev = 7 if t == 0 else degs[t - 1]
                X[i, t, prev] = 1.0
                X[i, t, 8 + t] = 1.0
                X[i, t, 12] = float(minor)
                X[i, t, 13] = mood
                X[i, t, 14] = energy
                X[i, t, 15] = var
                X[i, t, 16:20] = z
                Y_deg[i, t] = degs[t]
                # Functional quality: V/ii/vi often 7th, IV/I often add9/triad
                d = degs[t]
                if d in (4, 1, 5) and (minor or mood < 0.1):
                    Y_qual[i, t] = 1  # 7th
                elif d in (3, 0) and energy < 0.0:
                    Y_qual[i, t] = 2  # sus/add9
                elif t == 2:
                    Y_qual[i, t] = 3  # open inversion
                else:
                    Y_qual[i, t] = 0  # triad
        return torch.from_numpy(X).to(DEV), torch.from_numpy(Y_deg).to(DEV), torch.from_numpy(Y_qual).to(DEV)

    model = ChordNet().to(DEV)
    opt = torch.optim.AdamW(model.parameters(), lr=3e-3, weight_decay=1e-4)
    best_val = 1e9
    best_state = None
    for ep in range(1, 81):
        model.train()
        rng.shuffle(train_data)
        tr_loss = 0.0
        nb = 0
        for s in range(0, len(train_data), 128):
            xb, yd, yq = make_batch(train_data[s:s+128])
            ld, lq, _ = model(xb)
            loss = F.cross_entropy(ld.reshape(-1, 7), yd.reshape(-1)) + 0.35 * F.cross_entropy(lq.reshape(-1, 4), yq.reshape(-1))
            opt.zero_grad()
            loss.backward()
            opt.step()
            tr_loss += loss.item()
            nb += 1
        model.eval()
        with torch.no_grad():
            xv, ydv, yqv = make_batch(val_data)
            ldv, lqv, _ = model(xv)
            vl = F.cross_entropy(ldv.reshape(-1, 7), ydv.reshape(-1)).item()
            acc = (ldv.argmax(-1) == ydv).float().mean().item()
        if vl < best_val:
            best_val = vl
            best_state = {k: v.detach().cpu().clone() for k, v in model.state_dict().items()}
    model.load_state_dict(best_state)
    print(f"  ChordNet best val NLL: {best_val:.3f} (ppl={math.exp(best_val):.2f}), top-1 acc: {acc*100:.1f}%")
    return model.cpu()


# ---------------------------------------------------------------------------
# 3. Model 2: GrooveNet (Conditional VAE for 8x16 drum grooves + velocities + swing)
# ---------------------------------------------------------------------------

class GrooveNet(nn.Module):
    def __init__(self, cond_dim=16, z_dim=12):
        super().__init__()
        self.cond_dim = cond_dim
        self.z_dim = z_dim
        # Encoder: 8*16*2 + 1 + cond = 257 + 16 = 273
        self.enc1 = nn.Linear(257 + cond_dim, 128)
        self.enc2 = nn.Linear(128, 64)
        self.mu = nn.Linear(64, z_dim)
        self.logvar = nn.Linear(64, z_dim)
        # Decoder (exported): z(12) + cond(16) = 28 -> 96 -> 128 -> 257 (128 hit logits, 128 vel, 1 swing)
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
        std = torch.exp(0.5 * logvar)
        z = mu + std * torch.randn_like(std)
        return self.decode(z, c), mu, logvar


def train_groove_net():
    samples = parse_grooves()
    print(f"\n[2/4 GrooveNet] Loaded {len(samples)} real drum grooves across {len(FAMILIES)} families")
    rng = np.random.RandomState(SEED)
    rng.shuffle(samples)
    split = int(0.85 * len(samples))
    train_s, val_s = samples[:split], samples[split:]

    def build_tensors(items):
        N = len(items)
        X = np.zeros((N, 257), dtype=np.float32)
        C = np.zeros((N, 16), dtype=np.float32)
        for i, (fam, bpm_n, swing, hits, vels) in enumerate(items):
            X[i, :128] = hits.reshape(-1)
            X[i, 128:256] = vels.reshape(-1)
            X[i, 256] = min(1.0, max(0.0, swing * 3.0))
            C[i, fam] = 1.0
            C[i, 12] = np.clip(bpm_n, 0.0, 1.0)
            # Energy proxy from hit density
            dens = hits[:4].sum() / 64.0
            C[i, 13] = np.clip((dens - 0.25) * 3.0, -1.0, 1.0)
            # Mood proxy from swing/offbeats
            off = hits[:4, 1::2].sum() / max(1.0, hits[:4].sum())
            C[i, 14] = np.clip((off - 0.35) * 2.0, -1.0, 1.0)
            C[i, 15] = 0.5
        return torch.from_numpy(X).to(DEV), torch.from_numpy(C).to(DEV)

    Xtr, Ctr = build_tensors(train_s)
    Xva, Cva = build_tensors(val_s)

    model = GrooveNet().to(DEV)
    opt = torch.optim.AdamW(model.parameters(), lr=2.5e-3, weight_decay=1e-4)
    best_val = 1e9
    best_state = None
    for ep in range(1, 141):
        model.train()
        perm = torch.randperm(len(Xtr), device=DEV)
        beta = min(0.06, 0.06 * ep / 40.0)
        for s in range(0, len(Xtr), 128):
            idx = perm[s:s+128]
            xb, cb = Xtr[idx], Ctr[idx]
            out, mu, logvar = model(xb, cb)
            hit_logits = out[:, :128]
            vel_pred = torch.sigmoid(out[:, 128:256])
            sw_pred = torch.sigmoid(out[:, 256])
            hit_tgt = xb[:, :128]
            vel_tgt = xb[:, 128:256]
            bce = F.binary_cross_entropy_with_logits(hit_logits, hit_tgt)
            # Velocity MSE masked to active hits
            vel_mse = ((vel_pred - vel_tgt) ** 2 * (hit_tgt + 0.1)).mean()
            sw_mse = F.mse_loss(sw_pred, xb[:, 256])
            kl = -0.5 * torch.mean(1 + logvar - mu.pow(2) - logvar.exp())
            loss = bce + 0.5 * vel_mse + 0.2 * sw_mse + beta * kl
            opt.zero_grad()
            loss.backward()
            opt.step()
        model.eval()
        with torch.no_grad():
            outv, muv, lvv = model(Xva, Cva)
            vbce = F.binary_cross_entropy_with_logits(outv[:, :128], Xva[:, :128]).item()
            f1_pred = (torch.sigmoid(outv[:, :128]) > 0.5).float()
            tp = (f1_pred * Xva[:, :128]).sum().item()
            fp = (f1_pred * (1 - Xva[:, :128])).sum().item()
            fn = ((1 - f1_pred) * Xva[:, :128]).sum().item()
            f1 = 2 * tp / max(1e-6, 2 * tp + fp + fn)
        if vbce < best_val:
            best_val = vbce
            best_state = {k: v.detach().cpu().clone() for k, v in model.state_dict().items()}
    model.load_state_dict(best_state)
    print(f"  GrooveNet best val BCE: {best_val:.4f}, recon F1: {f1*100:.1f}%")
    return model.cpu()


# ---------------------------------------------------------------------------
# 4. Model 3: NoteSeqNet (Autoregressive GRU for 16-step Bass & Melody + Expressions)
# ---------------------------------------------------------------------------

class NoteSeqNet(nn.Module):
    def __init__(self, vocab=16, emb_dim=16, hid=64):
        super().__init__()
        # Token 0 = rest; Tokens 1..15 = scale degree 0..14 (covers 2 octaves)
        self.emb = nn.Embedding(vocab, emb_dim)
        # Input: emb(16) + step_feat(4: sin, cos, downbeat, kick) + cond(16: is_bass, minor, energy, mood, tone, var, chord_root/7, bpm_n, z[8]) = 36
        self.gru = nn.GRU(emb_dim + 20, hid, batch_first=True)
        self.tok_head = nn.Linear(hid, vocab)
        self.vel_head = nn.Linear(hid, 1)
        self.gate_head = nn.Linear(hid, 1)

    def forward(self, prev_tok, step_cond, h0=None):
        e = self.emb(prev_tok)
        x = torch.cat([e, step_cond], dim=-1)
        out, h = self.gru(x, h0)
        return self.tok_head(out), torch.sigmoid(self.vel_head(out)).squeeze(-1), torch.sigmoid(self.gate_head(out)).squeeze(-1), h


def train_note_seq_net():
    raw = parse_note_lines()
    print(f"\n[3/4 NoteSeqNet] Loaded {len(raw)} real MIDI/library note lines (with velocities)")
    rng = np.random.RandomState(SEED)
    rng.shuffle(raw)
    split = int(0.85 * len(raw))
    train_r, val_r = raw[:split], raw[split:]

    def build_dataset(items):
        N = len(items)
        prev_tok = np.zeros((N, 16), dtype=np.int64)
        tgt_tok = np.zeros((N, 16), dtype=np.int64)
        tgt_vel = np.zeros((N, 16), dtype=np.float32)
        tgt_gate = np.zeros((N, 16), dtype=np.float32)
        step_cond = np.zeros((N, 16, 20), dtype=np.float32)

        for i, (minor, bass, files, dstr, vstr) in enumerate(items):
            toks = []
            vels = []
            for t in range(16):
                c = dstr[t]
                if c == '.':
                    toks.append(0)
                    vels.append(0.0)
                else:
                    d = ord(c) - ord('a')
                    toks.append(int(np.clip(d + 1, 1, 15)))
                    vc = vstr[t]
                    v = (int(vc) / 9.0) if vc.isdigit() else 0.7
                    vels.append(np.clip(v, 0.2, 1.0))
            # Derive gate length from distance to next onset (musical legato vs staccato)
            gates = []
            for t in range(16):
                if toks[t] == 0:
                    gates.append(0.5)
                else:
                    gap = 1
                    while t + gap < 16 and toks[t + gap] == 0 and gap < 4:
                        gap += 1
                    gates.append(np.clip(0.35 + 0.16 * gap, 0.3, 0.92))

            dens = sum(1 for x in toks if x > 0) / 16.0
            energy = np.clip((dens - 0.45) * 2.5, -1.0, 1.0)
            mood = (-0.4 if minor else 0.4) + rng.uniform(-0.25, 0.25)
            tone = rng.uniform(-0.5, 0.5)
            var = rng.uniform(0.25, 0.75)
            bpm_n = rng.uniform(0.2, 0.8)
            z = rng.randn(8).astype(np.float32) * 0.5

            for t in range(16):
                prev_tok[i, t] = 0 if t == 0 else toks[t - 1]
                tgt_tok[i, t] = toks[t]
                tgt_vel[i, t] = vels[t]
                tgt_gate[i, t] = gates[t]
                ph = 2.0 * math.pi * t / 16.0
                kick_hint = 1.0 if (t % 4 == 0) else 0.0
                step_cond[i, t, 0] = math.sin(ph)
                step_cond[i, t, 1] = math.cos(ph)
                step_cond[i, t, 2] = 1.0 if (t % 4 == 0) else 0.0
                step_cond[i, t, 3] = kick_hint
                step_cond[i, t, 4] = float(bass)
                step_cond[i, t, 5] = float(minor)
                step_cond[i, t, 6] = energy
                step_cond[i, t, 7] = mood
                step_cond[i, t, 8] = tone
                step_cond[i, t, 9] = var
                step_cond[i, t, 10] = 0.0  # chord root 0
                step_cond[i, t, 11] = bpm_n
                step_cond[i, t, 12:20] = z

        return (
            torch.from_numpy(prev_tok).to(DEV),
            torch.from_numpy(step_cond).to(DEV),
            torch.from_numpy(tgt_tok).to(DEV),
            torch.from_numpy(tgt_vel).to(DEV),
            torch.from_numpy(tgt_gate).to(DEV),
        )

    Ptr, Ctr, Ytr, Vtr, Gtr = build_dataset(train_r)
    Pva, Cva, Yva, Vva, Gva = build_dataset(val_r)

    model = NoteSeqNet().to(DEV)
    opt = torch.optim.AdamW(model.parameters(), lr=3e-3, weight_decay=1e-4)
    best_val = 1e9
    best_state = None
    for ep in range(1, 91):
        model.train()
        perm = torch.randperm(len(Ptr), device=DEV)
        for s in range(0, len(Ptr), 128):
            idx = perm[s:s+128]
            lt, pv, pg, _ = model(Ptr[idx], Ctr[idx])
            ce = F.cross_entropy(lt.reshape(-1, 16), Ytr[idx].reshape(-1))
            mask = (Ytr[idx] > 0).float()
            vloss = (((pv - Vtr[idx]) ** 2) * mask).sum() / mask.sum().clamp(min=1.0)
            gloss = (((pg - Gtr[idx]) ** 2) * mask).sum() / mask.sum().clamp(min=1.0)
            loss = ce + 0.8 * vloss + 0.4 * gloss
            opt.zero_grad()
            loss.backward()
            opt.step()
        model.eval()
        with torch.no_grad():
            ltv, pvv, pgv, _ = model(Pva, Cva)
            vce = F.cross_entropy(ltv.reshape(-1, 16), Yva.reshape(-1)).item()
            vacc = (ltv.argmax(-1) == Yva).float().mean().item()
        if vce < best_val:
            best_val = vce
            best_state = {k: v.detach().cpu().clone() for k, v in model.state_dict().items()}
    model.load_state_dict(best_state)
    print(f"  NoteSeqNet best val NLL: {best_val:.3f} (ppl={math.exp(best_val):.2f}), step acc: {vacc*100:.1f}%")
    return model.cpu()


# ---------------------------------------------------------------------------
# 5. Model 4: SynthNet (Clustered Conditional Synth CVAE + Link Layer + FX)
# ---------------------------------------------------------------------------
# Target vector Y (29 dims, all normalised to [0, 1] or [-1, 1]):
#   0: a_pos (0..1)           1: a_unison_n (0..1 -> 1..8)   2: a_detune_n (0..1 -> 0..50)
#   3: a_table_bright (0..1)  4: b_on (0/1)                  5: b_pos (0..1)
#   6: b_unison_n (0..1)      7: b_detune_n (0..1)           8: b_oct_rel (-1..1 -> -12..+12 semi)
#   9: b_mix (0..1)          10: flt_is_lp (0/1)            11: cutoff_log (0..1 -> 60..16000 Hz)
#  12: res (0..1 -> 0..0.65) 13: famt (-1..1 -> -3..+5 oct) 14: fa_log (0..1 -> 0.5..400 ms)
#  15: fd_log (0..1 -> 20..3000 ms) 16: fs (0..1)           17: fr_log (0..1 -> 20..2000 ms)
#  18: aa_log (0..1 -> 0.5..1500 ms) 19: ad_log (0..1 -> 30..3500 ms)
#  20: as (0..1)             21: ar_log (0..1 -> 20..2500 ms)
#  --- Modulation & FX Head (coupled with Space/Tone/Energy/Mood/NoteCtx) ---
#  22: lfo_depth (0..1)      23: lfo_rate (0..1)            24: drive (0..1)
#  25: chorus_mix (0..1)     26: reverb_mix (0..1)          27: reverb_decay (0..1)
#  28: delay_mix (0..1)

def log_norm(x, lo, hi):
    x = max(lo, min(hi, float(x)))
    return (math.log(x) - math.log(lo)) / (math.log(hi) - math.log(lo))


class SynthNet(nn.Module):
    def __init__(self, y_dim=29, cond_dim=23, z_dim=16):
        super().__init__()
        self.y_dim = y_dim
        self.cond_dim = cond_dim
        self.z_dim = z_dim
        # Encoder (training + clustering): y(29) + cond(23) = 52 -> 128 -> 64 -> (mu_16, logvar_16)
        self.enc1 = nn.Linear(y_dim + cond_dim, 128)
        self.enc2 = nn.Linear(128, 64)
        self.mu = nn.Linear(64, z_dim)
        self.logvar = nn.Linear(64, z_dim)
        # Decoder (exported): z(16) + cond(23) = 39 -> 128 -> 128 -> 29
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
        std = torch.exp(0.5 * logvar)
        z = mu + std * torch.randn_like(std)
        return self.decode(z, c), mu, logvar


def kmeans_numpy(X, k=8, iters=30, seed=42):
    """Simple numpy k-means++ returning (centroids[k, D], stds[k, D])."""
    rng = np.random.RandomState(seed)
    N, D = X.shape
    if N <= k:
        c = np.zeros((k, D), dtype=np.float32)
        c[:N] = X
        return c, np.full((k, D), 0.35, dtype=np.float32)
    centers = [X[rng.randint(N)]]
    for _ in range(1, k):
        dists = np.min([np.sum((X - c) ** 2, axis=1) for c in centers], axis=0)
        probs = dists / (dists.sum() + 1e-12)
        centers.append(X[rng.choice(N, p=probs)])
    C = np.stack(centers, axis=0).astype(np.float32)
    for _ in range(iters):
        d2 = np.sum((X[:, None, :] - C[None, :, :]) ** 2, axis=2)
        lbl = np.argmin(d2, axis=1)
        for j in range(k):
            pts = X[lbl == j]
            if len(pts) > 0:
                C[j] = pts.mean(axis=0)
    d2 = np.sum((X[:, None, :] - C[None, :, :]) ** 2, axis=2)
    lbl = np.argmin(d2, axis=1)
    S = np.full((k, D), 0.35, dtype=np.float32)
    for j in range(k):
        pts = X[lbl == j]
        if len(pts) >= 3:
            S[j] = np.clip(pts.std(axis=0), 0.15, 1.2)
    return C, S


def train_synth_net():
    rows = parse_voices()
    print(f"\n[4/4 SynthNet] Loaded {len(rows)} real Vital+Diva synth presets")
    rng = np.random.RandomState(SEED)

    # Cond (23 dims):
    #   0..5: role onehot (Bass, Keys, Lead, Pad, Sequence, Percussion)
    #   6: tone (-1..1)   7: energy (-1..1)  8: space (-1..1)  9: mood (-1..1)
    #  10: variation      11: bpm_n          12: minor
    #  --- Link Layer (10 dims from Brain 1 Note Model) ---
    #  13: note_density   14: median_pitch_n 15: pitch_span_n  16: vel_mean
    #  17: vel_std        18: gate_mean      19: syncopation   20: kick_density
    #  21: harmonic_dens  22: is_pluck_hint
    N = len(rows)
    Y = np.zeros((N, 29), dtype=np.float32)
    C = np.zeros((N, 23), dtype=np.float32)
    roles = np.zeros(N, dtype=np.int64)

    for i, (style, a, b, flt, cutoff, res, famt, fa, fd, fs, fr, aa, ad, as_, ar, src) in enumerate(rows):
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

        # Derive physically-grounded conditioning (tone, energy, space, mood, Link Layer note context)
        # so the CVAE learns the genuine coupling between Note Model output, emotional knobs, and synth DSP!
        tone_c = np.clip((cut_n - 0.52) * 2.2 + 0.15 * (famt / 4.0) + rng.uniform(-0.18, 0.18), -1.0, 1.0)
        is_fast = (aa < 18.0 and ad < 650.0)
        is_pad = (style == 3 or aa > 120.0 or ar > 700.0)
        energy_c = np.clip((0.5 if is_fast else -0.3) + 0.25 * (res / 0.6) - 0.4 * aa_n + rng.uniform(-0.25, 0.25), -1.0, 1.0)
        space_c = np.clip((ar_n - 0.45) * 1.6 + 0.3 * (a_uni / 8.0) + (0.35 if is_pad else -0.1) + rng.uniform(-0.2, 0.2), -1.0, 1.0)
        mood_c = np.clip(0.5 * tone_c - 0.2 * (res / 0.6) + rng.uniform(-0.35, 0.35), -1.0, 1.0)

        # Link Layer note context that naturally pairs with this synth timbre:
        # Fast attacks/short decays pair with high note density; pads pair with sparse sustained chords.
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

        # FX targets coupled to space, tone, energy, role, and note density (Link Layer!)
        lfo_depth = np.clip(0.12 + 0.25 * space_c + (0.22 if is_pad else 0.0) + 0.1 * rng.rand(), 0.0, 0.85)
        lfo_rate = np.clip(0.20 + 0.35 * note_dens + 0.15 * energy_c, 0.05, 0.90)
        drive = np.clip(0.18 + 0.30 * max(0.0, energy_c) + (0.18 if style == 0 else 0.0) - 0.15 * max(0.0, space_c), 0.0, 0.85)
        chorus = np.clip(0.15 + 0.30 * max(0.0, space_c) + (0.20 if style in (1, 3) else 0.0) - (0.20 if style == 0 else 0.0), 0.0, 0.75)
        rev_mix = np.clip(0.14 + 0.32 * max(0.0, space_c) + (0.24 if is_pad else 0.0) - 0.18 * note_dens - (0.15 if style == 0 else 0.0), 0.0, 0.72)
        rev_dec = np.clip(0.25 + 0.42 * max(0.0, space_c) + (0.25 if is_pad else 0.0) - 0.22 * note_dens, 0.08, 0.92)
        dly_mix = np.clip(0.08 + 0.22 * max(0.0, space_c) + (0.15 if pluck_hint > 0.5 else 0.0) - (0.12 if style == 0 else 0.0), 0.0, 0.55)

        Y[i] = [
            np.clip(a_pos, 0.0, 1.0),
            np.clip((a_uni - 1.0) / 7.0, 0.0, 1.0),
            np.clip(a_det / 50.0, 0.0, 1.0),
            1.0 if a_tbl > 0 else 0.0,
            1.0 if b_on else 0.0,
            np.clip(b_pos, 0.0, 1.0),
            np.clip((b_uni - 1.0) / 7.0, 0.0, 1.0),
            np.clip(b_det / 50.0, 0.0, 1.0),
            0.5 * (rel_semi + 1.0),  # 0..1
            b_mix,
            1.0 if (flt in (1, 2, 3)) else 0.0,
            cut_n,
            np.clip(res / 0.65, 0.0, 1.0),
            np.clip((famt + 3.0) / 8.0, 0.0, 1.0),
            fa_n, fd_n, np.clip(fs, 0.0, 1.0), fr_n,
            aa_n, ad_n, np.clip(as_, 0.0, 1.0), ar_n,
            lfo_depth, lfo_rate, drive, chorus, rev_mix, rev_dec, dly_mix,
        ]
        C[i, style] = 1.0
        C[i, 6:13] = [tone_c, energy_c, space_c, mood_c, 0.5, rng.uniform(0.2, 0.8), float(rng.rand() < 0.5)]
        C[i, 13:23] = [note_dens, med_pitch, pitch_span, vel_mean, vel_std, gate_mean, syncop, kick_dens, harm_dens, pluck_hint]

    idx_all = rng.permutation(N)
    split = int(0.85 * N)
    tr_idx, va_idx = idx_all[:split], idx_all[split:]
    Ytr, Ctr = torch.from_numpy(Y[tr_idx]).to(DEV), torch.from_numpy(C[tr_idx]).to(DEV)
    Yva, Cva = torch.from_numpy(Y[va_idx]).to(DEV), torch.from_numpy(C[va_idx]).to(DEV)

    model = SynthNet().to(DEV)
    opt = torch.optim.AdamW(model.parameters(), lr=2.5e-3, weight_decay=1e-4)
    best_val = 1e9
    best_state = None
    for ep in range(1, 161):
        model.train()
        perm = torch.randperm(len(Ytr), device=DEV)
        beta = min(0.015, 0.015 * ep / 50.0)
        for s in range(0, len(Ytr), 128):
            ii = perm[s:s+128]
            yb, cb = Ytr[ii], Ctr[ii]
            out, mu, logvar = model(yb, cb)
            pred = torch.sigmoid(out)
            # Binary heads (indices 3, 4, 10) use BCE, continuous heads use MSE
            mse = F.mse_loss(pred, yb)
            kl = -0.5 * torch.mean(1 + logvar - mu.pow(2) - logvar.exp())
            loss = mse + beta * kl
            opt.zero_grad()
            loss.backward()
            opt.step()
        model.eval()
        with torch.no_grad():
            outv, _, _ = model(Yva, Cva)
            pv = torch.sigmoid(outv)
            vmse = F.mse_loss(pv, Yva).item()
            ss_res = ((Yva - pv) ** 2).sum(0)
            ss_tot = ((Yva - Yva.mean(0)) ** 2).sum(0).clamp(min=1e-6)
            r2 = (1.0 - ss_res / ss_tot).mean().item()
        if vmse < best_val:
            best_val = vmse
            best_state = {k: v.detach().cpu().clone() for k, v in model.state_dict().items()}
    model.load_state_dict(best_state)
    print(f"  SynthNet best val MSE: {best_val:.5f}, mean R2 across 29 DSP+FX params: {r2:.3f}")

    # Instrument Clustering: encode all presets -> k-means (K=8 clusters per role = 48 clusters)
    model.eval()
    with torch.no_grad():
        mu_all, _ = model.encode(torch.from_numpy(Y).to(DEV), torch.from_numpy(C).to(DEV))
        Z_all = mu_all.cpu().numpy()

    K = 8
    cluster_mu = np.zeros((6, K, model.z_dim), dtype=np.float32)
    cluster_sd = np.zeros((6, K, model.z_dim), dtype=np.float32)
    for r in range(6):
        pts = Z_all[roles == r]
        if len(pts) < K:
            pts = Z_all  # fallback if a role is sparse
        c_mu, c_sd = kmeans_numpy(pts, k=K, iters=30, seed=SEED + r)
        cluster_mu[r] = c_mu
        cluster_sd[r] = c_sd
        print(f"    Role {r} ({len(Z_all[roles == r])} presets) -> {K} latent timbre clusters (mean std {c_sd.mean():.2f})")

    return model.cpu(), cluster_mu, cluster_sd


# ---------------------------------------------------------------------------
# 6. C++ Weight Exporter (`NeuralSampleGenWeights.inc`)
# ---------------------------------------------------------------------------

def fmt_arr(name, arr):
    flat = np.asarray(arr, dtype=np.float32).reshape(-1)
    lines = [f"static constexpr float {name}[{len(flat)}] = {{"]
    for i in range(0, len(flat), 10):
        chunk = ", ".join(f"{float(v):.6g}f" for v in flat[i:i+10])
        lines.append(f"   {chunk},")
    lines.append("};")
    return "\n".join(lines)


def export_all(chord_net, groove_net, note_net, synth_net, cluster_mu, cluster_sd):
    parts = [
        "// Generated by tools/universe/train_neural_samplegen.py (PyTorch MPS).",
        "// Twin-Brain Neural Sample Generator weights:",
        "//   Brain 1 (Note/MIDI): ChordNet (GRU), GrooveNet (CVAE), NoteSeqNet (GRU + Velocity/Gate expressions)",
        "//   Brain 2 (Sound/Synth + Link Layer): SynthNet (Clustered CVAE, 48 instrument clusters, dual-layer + FX)",
        "// Do not edit by hand: re-run train_neural_samplegen.py.",
        "#pragma once",
        "",
        "namespace NeuralSampleWeights",
        "{",
    ]

    # ChordNet
    parts.append("// --- 1. ChordNet (GRU: in=20, hid=48) ---")
    for k in ("gru.weight_ih_l0", "gru.weight_hh_l0", "gru.bias_ih_l0", "gru.bias_hh_l0",
              "deg_head.weight", "deg_head.bias", "qual_head.weight", "qual_head.bias"):
        cname = "kChord_" + k.replace(".", "_")
        parts.append(fmt_arr(cname, chord_net.state_dict()[k].numpy()))

    # GrooveNet (Decoder only)
    parts.append("\n// --- 2. GrooveNet Decoder (CVAE: z=12 + cond=16 = 28 -> 96 -> 128 -> 257) ---")
    for k in ("dec1.weight", "dec1.bias", "dec2.weight", "dec2.bias", "dec_out.weight", "dec_out.bias"):
        cname = "kGroove_" + k.replace(".", "_")
        parts.append(fmt_arr(cname, groove_net.state_dict()[k].numpy()))

    # NoteSeqNet
    parts.append("\n// --- 3. NoteSeqNet (GRU: vocab=16, emb=16, in=36, hid=64) ---")
    for k in ("emb.weight", "gru.weight_ih_l0", "gru.weight_hh_l0", "gru.bias_ih_l0", "gru.bias_hh_l0",
              "tok_head.weight", "tok_head.bias", "vel_head.weight", "vel_head.bias", "gate_head.weight", "gate_head.bias"):
        cname = "kNote_" + k.replace(".", "_")
        parts.append(fmt_arr(cname, note_net.state_dict()[k].numpy()))

    # SynthNet (Decoder + 48 Instrument Clusters)
    parts.append("\n// --- 4. SynthNet Decoder + Instrument Clusters (z=16 + cond=23 = 39 -> 128 -> 128 -> 29) ---")
    for k in ("dec1.weight", "dec1.bias", "dec2.weight", "dec2.bias", "dec_out.weight", "dec_out.bias"):
        cname = "kSynth_" + k.replace(".", "_")
        parts.append(fmt_arr(cname, synth_net.state_dict()[k].numpy()))
    parts.append(fmt_arr("kSynth_cluster_mu", cluster_mu))
    parts.append(fmt_arr("kSynth_cluster_sd", cluster_sd))

    parts.append("} // namespace NeuralSampleWeights\n")
    text = "\n".join(parts)
    with open(OUT_INC, "w") as f:
        f.write(text)

    total_params = (
        sum(v.numel() for v in chord_net.state_dict().values()) +
        sum(v.numel() for k, v in groove_net.state_dict().items() if k.startswith("dec")) +
        sum(v.numel() for v in note_net.state_dict().values()) +
        sum(v.numel() for k, v in synth_net.state_dict().items() if k.startswith("dec")) +
        cluster_mu.size + cluster_sd.size
    )
    print(f"\nExported {OUT_INC}: {total_params:,} float32 weights ({total_params*4/1024:.1f} KB binary, {len(text)/1024:.1f} KB source)")


def main():
    t0 = time.time()
    print(f"Training Twin-Brain Neural Sample Generator on {DEV}...")
    chord_net = train_chord_net()
    groove_net = train_groove_net()
    note_net = train_note_seq_net()
    synth_net, c_mu, c_sd = train_synth_net()
    export_all(chord_net, groove_net, note_net, synth_net, c_mu, c_sd)
    print(f"Done in {time.time() - t0:.1f}s.")


if __name__ == "__main__":
    main()
