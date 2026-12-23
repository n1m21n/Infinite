# Renders a short visual driven by the brain: Brain Model (classic) -> Translator (taught 3 moments per mood) -> picture.
import numpy as np, sys, subprocess, colorsys
from PIL import Image, ImageDraw, ImageFilter, ImageFont
sys.path.insert(0, '.'); from exp import Translator, LOOKS, NAMES, load, norm_fit
rng = np.random.default_rng(3)
tA, labA, _, _ = load('A.bin'); tC, labC, _, _ = load('C.bin')
ZA, ZC = np.load('A_bm.npy'), np.load('C_bm.npy'); nz = norm_fit(ZA); ZA, ZC = nz(ZA), nz(ZC)
ok = np.ones(len(tA), bool); sw = np.r_[0, np.where(np.diff(labA) != 0)[0] + 1]
for s in sw: ok[s:s + 107] = False
idx = np.concatenate([rng.choice(np.where(ok & (labA == m))[0], 3, replace=False) for m in range(4)])
tr = Translator().fit(ZA[idx], LOOKS[labA[idx].astype(int)])
Y, conf = tr.predict(ZC)
W, H, FPS = 640, 360, 30
fr_t = np.arange(0, tC[-1], 1 / FPS)
yi = np.stack([np.interp(fr_t, tC, Y[:, j]) for j in range(4)], 1)
# smooth like Brain Sculpt's output smoothing (~0.25 s)
a = 1 - np.exp(-1 / FPS / 0.25)
for k in range(1, len(yi)): yi[k] = yi[k - 1] + a * (yi[k] - yi[k - 1])
lab_f = np.interp(fr_t, tC, labC).round().astype(int)
xs, ys = np.meshgrid(np.linspace(-1.6, 1.6, W // 2), np.linspace(-0.9, 0.9, H // 2))
phase = 0.0
font = ImageFont.load_default()
p = subprocess.Popen(['ffmpeg', '-y', '-loglevel', 'error', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-s', f'{W}x{H}', '-r', str(FPS), '-i', '-',
                      '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '20', 'brain_to_art_sim.mp4'], stdin=subprocess.PIPE)
for k, (hue, soft, speed, dens) in enumerate(yi):
    phase += (0.2 + 2.2 * speed) / FPS
    n = 2 + int(round(6 * dens))
    f = np.zeros_like(xs)
    for i in range(n):
        ang = i * 2.399 + phase * (0.6 + 0.15 * i)
        cx, cy = 0.9 * np.cos(ang * 0.7) * np.sin(phase * 0.3 + i), 0.5 * np.sin(ang)
        f += np.exp(-((xs - cx) ** 2 + (ys - cy) ** 2) / (0.05 + 0.25 * soft))
    f += 0.15 * np.sin(6 * xs + 3 * phase) * np.sin(5 * ys - 2 * phase) * (1 - soft)
    v = np.clip(f / (1 + f), 0, 1)
    c1 = np.array(colorsys.hsv_to_rgb(hue % 1, 0.75, 1.0)); c2 = np.array(colorsys.hsv_to_rgb((hue + 0.12) % 1, 0.9, 0.25))
    img = (c2[None, None] * (1 - v[..., None]) + c1[None, None] * v[..., None]) * 255
    im = Image.fromarray(img.astype(np.uint8)).resize((W, H), Image.BILINEAR)
    if soft > 0.15: im = im.filter(ImageFilter.GaussianBlur(radius=float(6 * soft)))
    d = ImageDraw.Draw(im)
    d.text((14, H - 22), f"simulated brain: {NAMES[lab_f[k]]}", fill=(255, 255, 255), font=font)
    p.stdin.write(im.tobytes())
p.stdin.close(); p.wait()
pred = np.argmin(((Y[:, None] - LOOKS[None]) ** 2).sum(-1), 1)
print('frames', len(yi), 'agreement with true mood', round(float((pred == labC).mean()), 3))
