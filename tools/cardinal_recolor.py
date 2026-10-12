"""Yellow cardinal -> northern cardinal (male), on the texture.
  py recolor.py TEX.png uvlabels.json OUT.png LABELS_PREVIEW.png"""
import json, sys
import numpy as np
from PIL import Image, ImageDraw

tex, labf, out, prev = sys.argv[1:5]
im = np.asarray(Image.open(tex).convert('RGB')).astype(np.float64) / 255.0
H, W = im.shape[:2]
ORDER = ['body', 'neck', 'face', 'crest', 'leg']
lab = Image.new('L', (W, H), 0)
dr = ImageDraw.Draw(lab)
faces = json.load(open(labf))
for name in ORDER:
    code = ORDER.index(name) + 1
    for l, uvs in faces:
        if l != name: continue
        pts = [(u * W, (1.0 - v) * H) for u, v in uvs]
        dr.polygon(pts, fill=code)
L = np.asarray(lab)

# HSV
r, g, b = im[..., 0], im[..., 1], im[..., 2]
mx = im.max(-1); mn = im.min(-1); d = mx - mn
v = mx
s = np.where(mx > 1e-6, d / np.maximum(mx, 1e-6), 0)

def hsv2rgb(h, s, v):
    i = np.floor(h * 6).astype(int) % 6
    f = h * 6 - np.floor(h * 6)
    p, q, t = v * (1 - s), v * (1 - f * s), v * (1 - (1 - f) * s)
    out = np.zeros(h.shape + (3,))
    for k, (a, bb, c) in enumerate([(v, t, p), (q, v, p), (p, v, t), (p, q, v), (t, p, v), (v, p, q)]):
        m = i == k
        out[m, 0], out[m, 1], out[m, 2] = a[m], bb[m], c[m]
    return out

one = np.ones_like(v)
# THE BODY: every feather to cardinal red, the texture's light and shade kept --
# saturation from the yellow's (the grey-brown back and wings come out a duller red)
# (the darks lifted: the yellow cardinal's black bib and purple-black streaks
#  read as a dark stripe down a red chest; a northern cardinal is an even red)
red = hsv2rgb(0.988 * one, np.clip(0.55 + 0.35 * s, 0, 0.92), np.clip(0.30 + 0.62 * v, 0, 1))
res = red.copy()
# highlights and the eye's white stay as painted
keep = (s < 0.12) & (v > 0.6)
res[keep] = im[keep]
dark = v < 0.30
# THE FACE: the black bib becomes the cardinal's black mask, the grey bill coral
face = L == 3
m = face & dark
res[m] = (im[m].mean(-1, keepdims=True) * 0.6).repeat(3, -1)
m = face & ~dark & (s < 0.25)
res[m] = hsv2rgb(0.03 * one[m], 0.80 * one[m], np.clip(0.55 + 0.4 * v[m], 0, 1))
# THE CREST: the yellow cardinal's is black -- the northern cardinal's is red
m = L == 4
res[m] = hsv2rgb(0.988 * one[m], 0.85 * one[m], np.clip(0.35 + 0.6 * v[m], 0, 1))
# THE LEGS: a pinkish brown
m = L == 5
res[m] = hsv2rgb(0.03 * one[m], 0.30 * one[m], v[m])
Image.fromarray(np.clip(res * 255 + 0.5, 0, 255).astype(np.uint8)).save(out)
pal = np.array([[40, 40, 40], [200, 60, 60], [60, 160, 60], [60, 90, 220], [230, 200, 50], [200, 90, 220]], np.uint8)
Image.fromarray(pal[L]).resize((1024, 1024)).save(prev)
print('labels', {n: int((L == i + 1).sum()) for i, n in enumerate(ORDER)})
