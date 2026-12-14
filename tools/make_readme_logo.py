"""Renders the README logo: "HM3DS" in the game's chapter-card font, animated like the chapter cards.

The font comes from the user's own copy of the game (fonts/fntPart: glyph sheet + table). The effect
follows objPartTitle's Draw event: letters appear one at a time (letter += 0.1 a step), each new letter
bursts into a stack of additive copies smeared diagonally (amount 10, shrinking 0.25 a step), with a
1 px black outline and a red-orange colour wave running along the word (dir + i*5).

usage: python tools/make_readme_logo.py "<GameMaker project dir>" docs/hm3ds-logo.gif [--text HM3DS]
"""
import argparse
import math
import os
import random
import re

import numpy as np
from PIL import Image


def load_font(project, name):
    base = os.path.join(project, "fonts", name)
    sheet = np.asarray(Image.open(base + ".png").convert("RGBA"), dtype=np.float32) / 255.0
    glyphs = {}
    with open(base + ".font.gmx", encoding="utf-8") as f:
        for m in re.finditer(r'<glyph character="(\d+)" x="(\d+)" y="(\d+)" w="(\d+)" h="(\d+)" '
                             r'shift="(-?\d+)" offset="(-?\d+)"', f.read()):
            c, x, y, w, h, shift, off = map(int, m.groups())
            glyphs[chr(c)] = (sheet[y:y + h, x:x + w, 3], shift, off)  # alpha mask, advance, x offset
    return glyphs


def lerp(a, b, t):
    return tuple(a[k] + (b[k] - a[k]) * t for k in range(3))


RED, ORANGE, BLACK = (1.0, 0.0, 0.0), (1.0, 0.5, 0.0), (0.0, 0.0, 0.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("project")
    ap.add_argument("out")
    ap.add_argument("--text", default="HM3DS")
    ap.add_argument("--scale", type=int, default=3)
    ap.add_argument("--hold", type=int, default=150, help="steps the finished word stays before the loop")
    a = ap.parse_args()
    random.seed(7)  # the smear jitter is random in the game; fixed here so the GIF is reproducible

    glyphs = load_font(a.project, "fntPart")
    text = a.text
    width = sum(glyphs[c][1] for c in text)
    gh = max(glyphs[c][0].shape[0] for c in text)
    pad_x, pad_y = 16, 12
    W, H = width + pad_x * 2, gh + pad_y * 2
    base_y = pad_y

    # objPartTitle state, stepped at the game's 60 steps a second
    n = len(text)
    letter, amount, d = -1.0, [0.0] * n, random.uniform(0, 360)
    reveal_steps = int(math.ceil((n + 1) / 0.1)) + 1
    total = reveal_steps + 40 + a.hold
    frames = []
    for step in range(total):
        if letter < n:
            before = math.floor(letter)
            letter = min(n, letter + 0.1)
            if math.floor(letter) > before and 0 <= math.floor(letter) - 1 < n:
                amount[int(math.floor(letter)) - 1] = 10.0  # the letter that just appeared bursts
        img = np.zeros((H, W, 3), np.float32)
        cov = np.zeros((H, W), np.float32)  # how much of each pixel the letters cover (transparent where 0)
        x = pad_x
        for i, c in enumerate(text[:max(0, int(math.floor(letter)))]):
            mask, shift, off = glyphs[c]
            h, w = mask.shape
            col = lerp(RED, ORANGE, 0.5 + 0.5 * math.cos(math.radians(d + i * 5)))

            def blit(px, py, colour, add):
                px, py = int(round(px)), int(round(py))
                x0, y0 = max(0, px), max(0, py)
                x1, y1 = min(W, px + w), min(H, py + h)
                if x1 <= x0 or y1 <= y0:
                    return
                m = mask[y0 - py:y1 - py, x0 - px:x1 - px, None]
                region = img[y0:y1, x0:x1]
                np.maximum(cov[y0:y1, x0:x1], m[..., 0], out=cov[y0:y1, x0:x1])
                if add:
                    region += m * np.array(colour)
                else:
                    region[:] = region * (1 - m) + m * np.array(colour)

            gx, gy = x + off, base_y
            for ox, oy in ((0, -1), (0, 1), (1, 0), (-1, 0)):  # black outline
                blit(gx + ox, gy + oy, BLACK, False)
            blit(gx, gy, col, False)
            for ii in range(int(math.ceil(amount[i]))):  # the additive smear
                blit(gx + ii * 0.5 - random.uniform(0, ii), gy + ii * 0.5 - random.uniform(0, ii), col, True)
            if amount[i] > 0:
                amount[i] = max(0.0, amount[i] - 0.25)
            x += shift
        d += 1
        if step % 2 == 0:  # 30 fps GIF
            rgb = Image.fromarray((np.clip(img, 0, 1) * 255).astype(np.uint8), "RGB")
            solid = Image.fromarray(((cov >= 0.5) * 255).astype(np.uint8), "L")
            size = (W * a.scale, H * a.scale)
            frames.append((rgb.resize(size, Image.NEAREST), solid.resize(size, Image.NEAREST)))
    # GIF transparency is on/off per pixel: pixels the letters cover keep their colour, the rest use a
    # reserved palette entry marked transparent. Each frame replaces the last (disposal 2).
    out = []
    for rgb, solid in frames:
        q = rgb.quantize(colors=63, method=Image.Quantize.MEDIANCUT)
        idx = np.asarray(q).copy()
        idx[np.asarray(solid) == 0] = 63
        pal = q.getpalette()[:63 * 3]
        pal += [0, 0, 0] * (64 - len(pal) // 3)
        f = Image.fromarray(idx.astype(np.uint8), "P")
        f.putpalette(pal)
        f.info["transparency"] = 63
        out.append(f)
    out[0].save(a.out, save_all=True, append_images=out[1:], duration=33, loop=0, transparency=63, disposal=2)
    print(f"make_readme_logo: {len(frames)} frames, {W * a.scale}x{H * a.scale}, "
          f"{os.path.getsize(a.out) // 1024} KB -> {a.out}")


if __name__ == "__main__":
    main()
