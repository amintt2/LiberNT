# finish.py scene-mode "Final Name": joins the 4K columns, writes the 16-bit master, the dithered 4K JPEG and the 1080p one.
# CC0-1.0. Needs ffmpeg, numpy, Pillow.
import sys, glob, os, re, subprocess, numpy as np
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.dirname(here)
key, name = sys.argv[1:3]; W, H = 3840, 2160
def read(p, w, h):
    b = subprocess.run(['ffmpeg', '-v', 'error', '-i', p, '-f', 'rawvideo', '-pix_fmt', 'rgb48le', '-'], capture_output=True, check=True).stdout
    return np.frombuffer(b, '<u2').reshape(h, w, 3)
acc = np.zeros((H, W, 3), np.float32); wt = np.zeros((1, W, 1), np.float32); parts = []
for p in glob.glob(os.path.join(root, 'masters', key+'.*_*.png')):
    x0, x1 = map(int, re.search(r'\.(\d+)_(\d+)\.png$', p).groups()); parts.append(p)
    a = read(p, x1-x0, H); n = x1-x0; e = np.ones(n, np.float32); r = np.linspace(0, 1, 98)[1:-1]
    if x0 > 0: e[:96] = r
    if x1 < W: e[-96:] = r[::-1]
    e = e[None, :, None]; acc[:, x0:x1] += a*e; wt[:, x0:x1] += e
m = os.path.join(root, 'masters', name+'.png')
if parts:
    assert wt.min() > .99, "missing columns"
    acc /= wt
else:      # no columns left: encode the master again
    acc = read(m, W, H).astype(np.float32)
if parts: subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'rgb48le', '-s', f'{W}x{H}', '-i', '-', m],
               input=np.rint(acc).astype('<u2').tobytes(), check=True)
for p in parts: os.remove(p)
acc *= 255/65535
rng = np.random.default_rng(1)
def save(a, path, q, limit):
    d = (rng.random(a.shape[:2]+(1,), np.float32)+rng.random(a.shape[:2]+(1,), np.float32)-1)*1.4   # triangular dither, no banding
    im = Image.fromarray(np.clip(np.rint(a+d), 0, 255).astype(np.uint8))
    while True:
        im.save(path, quality=q, subsampling=0, optimize=True, progressive=False)
        if os.path.getsize(path) <= limit: break
        q -= 2
    print(os.path.basename(path), q, os.path.getsize(path)//1024, 'KB')
os.makedirs(os.path.join(root, 'finals', '1080p'), exist_ok=True)
save(acc, os.path.join(root, 'finals', name+'.jpg'), 97, 3_900_000)
sm = acc.reshape(H//2, 2, W//2, 2, 3).mean((1, 3))
save(sm, os.path.join(root, 'finals', '1080p', name+'.jpg'), 96, 1_200_000)
