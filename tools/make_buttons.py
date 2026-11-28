"""Original 3DS button icons for HM3DS prompts, drawn as pixel art in the game's neon style.

Not Nintendo artwork and not from the game: each icon is built here from simple shapes and a small
pixel font. Dark plum bodies, hot neon rims, a black outline, a 1 px highlight and a white label with
a dark drop shadow, like the game's HUD text.

Codes (the byte after the \\x1b marker that prompts.cpp writes; see BUTTON_CODES):
  1 A  2 B  3 X  4 Y  5 L  6 R  7 ZL  8 ZR  9 START  10 SELECT
  11 D-Pad up  12 down  13 left  14 right  15 Circle Pad  16 C-Stick
Sprites are named hm3dsBtnNN (NN = code, two digits).
"""
from PIL import Image

BLACK = (0, 0, 0, 255)
BODY = (38, 12, 48, 255)
BODY_HI = (70, 26, 86, 255)
WHITE = (255, 255, 255, 255)
SHADOW = (24, 0, 30, 255)
PINK, YELLOW, CYAN = (255, 46, 160, 255), (255, 214, 40, 255), (40, 226, 240, 255)
LIME, ORANGE, VIOLET = (130, 255, 70, 255), (255, 140, 36, 255), (186, 96, 255, 255)

# 5x7 letters for single-button labels
BIG = {
    "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    "B": ["11110", "10001", "10001", "11110", "10001", "10001", "11110"],
    "X": ["10001", "10001", "01010", "00100", "01010", "10001", "10001"],
    "Y": ["10001", "10001", "01010", "00100", "00100", "00100", "00100"],
    "L": ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "Z": ["11111", "00001", "00010", "00100", "01000", "10000", "11111"],
    "C": ["01111", "10000", "10000", "10000", "10000", "10000", "01111"],
}
# 3x5 letters for START / SELECT
SMALL = {
    "S": ["111", "100", "111", "001", "111"], "T": ["111", "010", "010", "010", "010"],
    "A": ["111", "101", "111", "101", "101"], "R": ["110", "101", "110", "101", "101"],
    "E": ["111", "100", "110", "100", "111"], "L": ["100", "100", "100", "100", "111"],
    "C": ["111", "100", "100", "100", "111"],
}


def label(im, text, font, cx, cy, spacing=1):
    """Draws text centred on (cx, cy) with a 1 px dark drop shadow."""
    rows = len(next(iter(font.values())))
    width = sum(len(font[c][0]) for c in text) + spacing * (len(text) - 1)
    x0, y0 = int(round(cx - width / 2)), int(round(cy - rows / 2))
    for pass_, colour, off in ((0, SHADOW, 1), (1, WHITE, 0)):
        x = x0
        for c in text:
            g = font[c]
            for gy, row in enumerate(g):
                for gx, bit in enumerate(row):
                    px, py = x + gx + off, y0 + gy + off
                    if bit == "1" and 0 <= px < im.width and 0 <= py < im.height:
                        im.putpixel((px, py), colour)
            x += len(g[0]) + spacing


def shape(w, h, inside, rim):
    """Black outline, neon rim, dark body with a highlight on its top-left edge.
    inside(x, y, inset) says whether pixel centre (x+.5, y+.5) is inside the shape shrunk by inset."""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    for y in range(h):
        for x in range(w):
            if not inside(x, y, 0):
                continue
            if not inside(x, y, 1):
                im.putpixel((x, y), BLACK)
            elif not inside(x, y, 2):
                im.putpixel((x, y), rim)
            elif not inside(x - 1, y - 1, 2):
                im.putpixel((x, y), BODY_HI)
            else:
                im.putpixel((x, y), BODY)
    return im


def circle(w, h, r):
    cx, cy = w / 2, h / 2
    return lambda x, y, inset: (x + 0.5 - cx) ** 2 + (y + 0.5 - cy) ** 2 <= (r - inset) ** 2


def rounded(w, h, rad):
    def inside(x, y, inset):
        px, py = x + 0.5, y + 0.5
        l, t, r, b = inset, inset, w - inset, h - inset
        if not (l <= px <= r and t <= py <= b):
            return False
        rr = max(0.5, rad - inset)
        qx = min(max(px, l + rr), r - rr)
        qy = min(max(py, t + rr), b - rr)
        return (px - qx) ** 2 + (py - qy) ** 2 <= rr * rr
    return inside


def face(letter, rim):
    im = shape(16, 16, circle(16, 16, 8), rim)
    label(im, letter, BIG, 8, 8)
    return im


def shoulder(text, rim):
    w = 22 if len(text) > 1 else 16
    im = shape(w, 13, rounded(w, 13, 4), rim)
    label(im, text, BIG, w / 2, 6.5)
    return im


def pill(text):
    w = len(text) * 4 + 7
    im = shape(w, 11, rounded(w, 11, 5), VIOLET)
    label(im, text, SMALL, w / 2, 5.5)
    return im


def dpad(lit):
    def cross(x, y, inset):
        px, py = x + 0.5, y + 0.5
        arm = 3.5 - inset
        return (abs(px - 8) <= arm and inset <= py <= 16 - inset) or \
               (abs(py - 8) <= arm and inset <= px <= 16 - inset)
    im = shape(16, 16, cross, VIOLET)
    # the pressed arm lights up in hot pink
    for y in range(16):
        for x in range(16):
            px, py = x + 0.5, y + 0.5
            on = {"up": py < 6 and abs(px - 8) < 1.6, "down": py > 10 and abs(px - 8) < 1.6,
                  "left": px < 6 and abs(py - 8) < 1.6, "right": px > 10 and abs(py - 8) < 1.6}[lit]
            if on and cross(x, y, 2):
                im.putpixel((x, y), PINK)
    return im


def circle_pad():
    """Circle Pad: a disc with arrow ticks on all four sides (it moves you)."""
    im = shape(18, 18, circle(18, 18, 9), CYAN)
    ticks = {  # little arrowheads pointing outward, in white with a dark shadow
        "up": [(8, 3), (9, 3), (7, 4), (8, 4), (9, 4), (10, 4)],
        "down": [(7, 13), (8, 13), (9, 13), (10, 13), (8, 14), (9, 14)],
        "left": [(3, 8), (3, 9), (4, 7), (4, 8), (4, 9), (4, 10)],
        "right": [(14, 8), (14, 9), (13, 7), (13, 8), (13, 9), (13, 10)],
    }
    for pts in ticks.values():
        for x, y in pts:
            if im.getpixel((x + 1, y + 1)) != WHITE:
                im.putpixel((x + 1, y + 1), SHADOW)
        for x, y in pts:
            im.putpixel((x, y), WHITE)
    # the round thumb pad in the middle
    c = circle(18, 18, 2.6)
    for y in range(18):
        for x in range(18):
            if c(x, y, 0):
                im.putpixel((x, y), CYAN)
    return im


def c_stick():
    """C-Stick: the small nub, marked with a bold C."""
    im = shape(16, 16, circle(16, 16, 8), PINK)
    label(im, "C", BIG, 8, 8)
    return im


def build():
    """Sprite records in extract.py's format, one frame each, origin top-left."""
    icons = {
        1: face("A", PINK), 2: face("B", YELLOW), 3: face("X", CYAN), 4: face("Y", LIME),
        5: shoulder("L", CYAN), 6: shoulder("R", CYAN), 7: shoulder("ZL", ORANGE), 8: shoulder("ZR", ORANGE),
        9: pill("START"), 10: pill("SELECT"),
        11: dpad("up"), 12: dpad("down"), 13: dpad("left"), 14: dpad("right"),
        15: circle_pad(), 16: c_stick(),
    }
    out = []
    for code, im in icons.items():
        out.append({
            "name": f"hm3dsBtn{code:02d}", "w": im.width, "h": im.height, "xorig": 0, "yorig": 0,
            "bbox": (0, 0, im.width - 1, im.height - 1), "colkind": 1, "tolerance": 0, "sepmasks": False,
            "frames": [im],
        })
    return out


if __name__ == "__main__":  # preview sheet
    import sys
    sheet = Image.new("RGBA", (16 * 26, 40), (12, 2, 20, 255))
    x = 4
    for s in build():
        im = s["frames"][0]
        sheet.alpha_composite(im, (x, (40 - im.height) // 2))
        x += im.width + 4
    sheet = sheet.resize((sheet.width * 4, sheet.height * 4), Image.NEAREST)
    sheet.save(sys.argv[1] if len(sys.argv) > 1 else "buttons_preview.png")
