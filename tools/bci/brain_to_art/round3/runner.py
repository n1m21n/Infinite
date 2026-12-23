# Background: verify each subject's file against the torrent's piece hashes, then extract + analyze it. Never touches anything outside our folder.
import libtorrent as lt, hashlib, os, subprocess, sys, time
S, ROOT = sys.argv[1], sys.argv[2]
ti = lt.torrent_info(f'{S}/omiir.torrent'); fs = ti.files(); plen = ti.piece_length()
files = [(fs.file_path(i), fs.file_offset(i), fs.file_size(i)) for i in range(fs.num_files())]
def read_span(off, n):
    out = b''
    for p, fo, sz in files:
        a, b = max(off, fo), min(off + n, fo + sz)
        if a < b:
            with open(os.path.join(ROOT, 'raw', p), 'rb') as f: f.seek(a - fo); out += f.read(b - a)
    return out
def verified(i):
    p, fo, sz = files[i]
    for k in range(fo // plen, (fo + sz - 1) // plen + 1):
        n = ti.piece_size(k)
        if hashlib.sha1(read_span(k * plen, n)).digest() != ti.hash_for_piece(k): return False
    return True
done = set()
while len(done) < len(files):
    for i, (p, fo, sz) in enumerate(files):
        sub = os.path.basename(p)[:3]
        if sub in done or not p.endswith('.fif'): done.add(sub); continue
        if not verified(i): continue
        meta = f'{S}/dl/openmiir/meta/Stimuli_Meta.v{1 if int(sub[1:]) <= 8 else 2}.xlsx'
        seg = f'{ROOT}/seg/{sub}.npz'
        if not os.path.exists(seg): subprocess.run([f'{S}/venv/bin/python', '-I', f'{S}/code/extract.py', os.path.join(ROOT, 'raw', p), seg, meta])
        subprocess.run([f'{S}/venv/bin/python', '-I', f'{S}/code/analyze.py', seg, f'{S}/res/{sub}.json', f'{S}/code'])
        print(time.strftime('%H:%M:%S'), sub, 'verified+analyzed', flush=True); done.add(sub)
    if len(done) < len(files): time.sleep(120)
print('ALL DONE', flush=True)
