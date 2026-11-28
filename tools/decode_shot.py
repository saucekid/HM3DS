"""Decode a dev `shot=` dump (sdmc:/3ds/hm3ds/shot-f<N>.raw) into a PNG.

The dump is the top screen's render target: 240x400, 8x8 tiles in Morton order, bytes A,B,G,R,
rotated (framebuffer column fx is screen row 239 - fx). Output is the 400x240 screen, upright.

Usage: python tools/decode_shot.py <raw> [<raw> ...] [--out-dir DIR] [--scale 2]
Shots contain the user's game art: keep them in docs/evidence/local/ (git-ignored).
"""
import argparse
import os

import numpy as np
from PIL import Image


def decode(path):
    raw = np.fromfile(path, dtype=np.uint8).reshape(-1, 4)
    w, h = 240, (400 if len(raw) == 240 * 400 else 320)  # top screen, or the bottom (-B) dump
    fb = np.zeros((h, w, 3), np.uint8)
    m = np.zeros((8, 8), np.int64)
    for y in range(8):
        for x in range(8):
            v = 0
            for i in range(3):
                v |= ((x >> i) & 1) << (2 * i) | ((y >> i) & 1) << (2 * i + 1)
            m[y, x] = v
    for ty in range(h // 8):
        for tx in range(w // 8):
            base = (ty * (w // 8) + tx) * 64
            px = raw[base + m]  # 8x8x4
            fb[ty * 8:ty * 8 + 8, tx * 8:tx * 8 + 8] = px[:, :, [3, 2, 1]]
    # fb[fy, fx] -> screen (sx = fy, sy = 239 - fx)
    return np.flip(fb.transpose(1, 0, 2), axis=0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("raws", nargs="+")
    ap.add_argument("--out-dir", default="docs/evidence/local")
    ap.add_argument("--scale", type=int, default=2)
    a = ap.parse_args()
    os.makedirs(a.out_dir, exist_ok=True)
    for r in a.raws:
        img = Image.fromarray(np.ascontiguousarray(decode(r)))
        if a.scale > 1:
            img = img.resize((img.width * a.scale, img.height * a.scale), Image.NEAREST)
        out = os.path.join(a.out_dir, os.path.basename(r).replace(".raw", ".png"))
        img.save(out)
        print(out)


if __name__ == "__main__":
    main()
