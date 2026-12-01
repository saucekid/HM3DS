"""Turns a pixel-art image into a 3D block model for the HOME Menu banner (glTF, for pycgfx).

Each art pixel becomes a block: a front face, a back face, and side faces where a neighbour is empty,
coloured from the pixel (vertex colours) and lit by the banner's lights. Runs of same-coloured faces are
merged so the CGFX stays under the 3DS's 512 KB banner limit. The model is framed for the HOME Menu
banner camera (pycgfx's banner-camera.gltf: eye at y 1, z 44.8, 30 degree vertical FOV) and turned a
little toward the viewer so it reads as 3D.

The image is the user's own file (kept out of the repo); near-black counts as background, and the art's
pixel size is detected and scaled back to one block per art pixel.

usage: python tools/make_banner3d.py <image.png> <out.gltf> [--style pop|plain] [--depth 4] [--relief 2] [--outline 1.5] [--height 15] [--width 30] [--sway 14] [--period 4]
"""
import argparse
import base64
import math
import struct
import sys

from PIL import Image


def load_cells(path):
    im = Image.open(path).convert("RGBA")
    w, h = im.size
    px = im.load()

    def solid(x, y):
        r, g, b, a = px[x, y]
        return a > 128 and (r + g + b) > 60  # near-black = background

    pts = [(x, y) for y in range(h) for x in range(w) if solid(x, y)]
    if not pts:
        sys.exit("make_banner3d: no art found in " + path)
    x0, x1 = min(p[0] for p in pts), max(p[0] for p in pts)
    y0, y1 = min(p[1] for p in pts), max(p[1] for p in pts)
    # art pixel size: the shortest solid run, rows and columns (pixel art scaled up by a whole number)
    runs = []
    for y in range(y0, y1 + 1):
        n = 0
        for x in range(x0, x1 + 2):
            if x <= x1 and solid(x, y):
                n += 1
            elif n:
                runs.append(n)
                n = 0
    for x in range(x0, x1 + 1):
        n = 0
        for y in range(y0, y1 + 2):
            if y <= y1 and solid(x, y):
                n += 1
            elif n:
                runs.append(n)
                n = 0
    cell = max(1, min(runs)) if runs else 1
    gw, gh = (x1 - x0) // cell + 1, (y1 - y0) // cell + 1
    cells = {}
    for gy in range(gh):
        for gx in range(gw):
            sx, sy = x0 + gx * cell + cell // 2, y0 + gy * cell + cell // 2
            if sx <= x1 and sy <= y1 and solid(sx, sy):
                r, g, b, _ = px[sx, sy]
                cells[(gx, gy)] = (r, g, b)
    return cells, gw, gh


def build(cells, gw, gh, depth, relief, outline, pop=False):
    """Blocks with relief: brighter pixels stand further forward, so the art's own shading becomes depth.
    Steps between heights get their own side faces; top faces are lit, bottoms shaded. An optional dark
    plate one block wider than the art sits behind it as an outline."""
    pos, nrm, col, idx = [], [], [], []

    def quad(a, b, c, d, n, rgb, gloss=False):
        base = len(pos)
        for v in (a, b, c, d):
            pos.append(v)
            nrm.append(n)
            # gloss: a toy-like shine, brighter at the top of the art and deeper at the bottom
            k = 1.3 - 0.5 * (-v[1] / gh) if gloss else 1.0
            col.append(tuple(min(255.0, ch * k) / 255.0 for ch in rgb) + (1.0,))
        idx.extend([base, base + 1, base + 2, base, base + 2, base + 3])

    lum = {k: (0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2]) for k, c in cells.items()}
    lo, hi = min(lum.values()), max(lum.values())
    zb = -depth / 2.0
    front = {k: depth / 2.0 + (relief * (v - lo) / (hi - lo) if hi > lo else 0.0) for k, v in lum.items()}
    shade = lambda c, k: tuple(int(v * k) for v in c)

    def slab(cs, fz, bz, gloss=False):
        for gy in range(gh):  # front and back faces, merged along rows of equal colour and height
            x = 0
            while x < gw:
                if (x, gy) not in cs:
                    x += 1
                    continue
                c, z = cs[(x, gy)], fz[(x, gy)]
                e = x
                while (e + 1, gy) in cs and cs[(e + 1, gy)] == c and fz[(e + 1, gy)] == z:
                    e += 1
                l, r, t, b = x, e + 1, -gy, -gy - 1
                quad((l, b, z), (r, b, z), (r, t, z), (l, t, z), (0, 0, 1), c, gloss)
                quad((r, b, bz), (l, b, bz), (l, t, bz), (r, t, bz), (0, 0, -1), shade(c, 0.5) if pop else c)
                x = e + 1
        for (gx, gy), c in cs.items():
            l, r, t, b = gx, gx + 1, -gy, -gy - 1
            z = fz[(gx, gy)]
            # each side runs from the neighbour's front (or the back) up to this block's front
            def low(k):
                return fz[k] if k in cs else bz
            z0 = low((gx, gy - 1))
            if z0 < z:
                quad((l, t, z), (r, t, z), (r, t, z0), (l, t, z0), (0, 1, 0), shade(c, 1.15 if pop else 0.72))
            z0 = low((gx, gy + 1))
            if z0 < z:
                quad((l, b, z0), (r, b, z0), (r, b, z), (l, b, z), (0, -1, 0), shade(c, 0.5 if pop else 0.72))
            z0 = low((gx - 1, gy))
            if z0 < z:
                quad((l, b, z0), (l, b, z), (l, t, z), (l, t, z0), (-1, 0, 0), shade(c, 0.72))
            z0 = low((gx + 1, gy))
            if z0 < z:
                quad((r, b, z), (r, b, z0), (r, t, z0), (r, t, z), (1, 0, 0), shade(c, 0.72))

    slab(cells, front, zb, pop)
    if outline:  # dark backing plate, the art's silhouette grown by one block, set behind the art
        # pop style: a thick white sticker border with a thin dark rim behind it
        rings = [(2, (250, 250, 252)), (3, (40, 44, 60))] if pop else [(1, (28, 6, 8))]
        plate = {}
        for grow, colour in rings:
            for (gx, gy) in cells:
                for dx in range(-grow, grow + 1):
                    for dy in range(-grow, grow + 1):
                        if dx * dx + dy * dy <= grow * grow + 1 and (gx + dx, gy + dy) not in plate:
                            plate[(gx + dx, gy + dy)] = colour
        pz = {k: zb + (0.01 if v[0] > 128 else -0.3) for k, v in plate.items()}
        slab(plate, pz, zb - outline)
    cx, cy = gw / 2.0, -gh / 2.0  # centre the art on the origin (the plate may reach past the art)
    pos = [(x - cx, y - cy, z) for x, y, z in pos]
    return pos, nrm, col, idx


def quat(yaw_deg, pitch_deg):
    """Rotation: yaw about y, then pitch about x, as a glTF quaternion (x, y, z, w)."""
    yaw, pitch = math.radians(yaw_deg) / 2, math.radians(pitch_deg) / 2
    qy = (0.0, math.sin(yaw), 0.0, math.cos(yaw))
    qx = (math.sin(pitch), 0.0, 0.0, math.cos(pitch))
    return (qy[3] * qx[0] + qy[0] * qx[3] + qy[1] * qx[2] - qy[2] * qx[1],
            qy[3] * qx[1] - qy[0] * qx[2] + qy[1] * qx[3] + qy[2] * qx[0],
            qy[3] * qx[2] + qy[0] * qx[1] - qy[1] * qx[0] + qy[2] * qx[3],
            qy[3] * qx[3] - qy[0] * qx[0] - qy[1] * qx[1] - qy[2] * qx[2])


def quat_z(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))


def sunburst(rays=16, radius=40.0, z=-14.0):
    """Pop style backdrop: soft alternating rays behind the logo, pale sky to white."""
    pos, nrm, col, idx = [], [], [], []
    a_col, b_col = (0.72, 0.88, 1.0, 1.0), (0.86, 0.95, 1.0, 1.0)
    centre = (1.0, 1.0, 1.0, 1.0)
    for k in range(rays):
        a0, a1 = 2 * math.pi * k / rays, 2 * math.pi * (k + 1) / rays
        base = len(pos)
        edge = a_col if k % 2 else b_col
        for (x, y), c in (((0.0, 0.0), centre), ((radius * math.cos(a0), radius * math.sin(a0)), edge),
                          ((radius * math.cos(a1), radius * math.sin(a1)), edge)):
            pos.append((x, y, z))
            nrm.append((0, 0, 1))
            col.append(c)
        idx.extend([base, base + 1, base + 2])
    return pos, nrm, col, idx


def hop_keys(period, fps=30):
    """Pop style idle loop: crouch, jump with a stretch, land with a squash, wobble and rest.
    Returns (time, height, x scale, y scale, tilt degrees) per key."""
    keys = []
    n = int(period * fps)
    for f in range(n + 1):
        t = f / fps
        u = f / n if f < n else 0.0
        h, sx, sy, tilt = 0.0, 1.0, 1.0, 0.0
        if u < 0.12:  # crouch
            k = math.sin(math.pi * u / 0.12 * 0.5)
            sx, sy = 1 + 0.10 * k, 1 - 0.12 * k
        elif u < 0.50:  # in the air
            v = (u - 0.12) / 0.38
            h = 3.2 * 4 * v * (1 - v)
            st = 0.10 * (1 - v) ** 2
            sx, sy = 1 - st * 0.6, 1 + st
            tilt = 6 * math.sin(2 * math.pi * v)
        elif u < 0.80:  # land and wobble back to rest
            v = (u - 0.50) / 0.30
            w = math.exp(-5 * v) * math.cos(3 * math.pi * v)
            sx, sy = 1 + 0.12 * w, 1 - 0.14 * w
        keys.append((t, h, sx, sy, tilt))
    return keys


def write_gltf(out, meshes, height_scale, yaw_deg, pitch_deg, sway=0.0, period=4.0, pop=False, art_h=1.0):
    """meshes: [(name, (pos, nrm, col, idx))]; the first is the logo, a second one (pop style) the backdrop."""
    import json
    blob = bytearray()
    views, accessors = [], []

    def accessor(data, comp, count, typ, target, minmax=None):
        off = len(blob)
        blob.extend(data)
        while len(blob) % 4:
            blob.append(0)
        v = {"buffer": 0, "byteOffset": off, "byteLength": len(data)}
        if target:
            v["target"] = target
        views.append(v)
        a = {"bufferView": len(views) - 1, "componentType": comp, "count": count, "type": typ}
        if minmax:
            a["min"], a["max"] = minmax
        accessors.append(a)
        return len(accessors) - 1

    gl_meshes = []
    for name, (pos, nrm, col, idx) in meshes:
        p = accessor(b"".join(struct.pack("<3f", *v) for v in pos), 5126, len(pos), "VEC3", 34962,
                     ([min(v[i] for v in pos) for i in range(3)], [max(v[i] for v in pos) for i in range(3)]))
        n = accessor(b"".join(struct.pack("<3f", *v) for v in nrm), 5126, len(nrm), "VEC3", 34962)
        c = accessor(b"".join(struct.pack("<4f", *v) for v in col), 5126, len(col), "VEC4", 34962)
        big = len(pos) > 65535
        i = accessor(b"".join(struct.pack("<I" if big else "<H", k) for k in idx), 5125 if big else 5123,
                     len(idx), "SCALAR", 34963)
        gl_meshes.append({"name": name, "primitives": [{"attributes": {"POSITION": p, "NORMAL": n, "COLOR_0": c},
                                                        "indices": i, "material": 0}]})
    s = height_scale
    nodes = [{"name": "Logo", "mesh": 0, "translation": [0, 1.0, 0], "rotation": list(quat(yaw_deg, pitch_deg)),
              "scale": [s, s, s]}]
    if len(meshes) > 1:
        nodes.append({"name": "Backdrop", "mesh": 1, "translation": [0, 1.0, 0]})

    anims = []
    if pop:
        keys = hop_keys(period)
        times = [k[0] for k in keys]
        t_in = accessor(b"".join(struct.pack("<f", t) for t in times), 5126, len(times), "SCALAR", None,
                        ([0.0], [times[-1]]))

        def base_drop(sy):  # squash and stretch pivot on the bottom of the logo
            return -(1 - sy) * art_h * s / 2

        mov = accessor(b"".join(struct.pack("<3f", 0.0, 1.0 + h + base_drop(sy), 0.0) for _, h, sx, sy, _ in keys),
                       5126, len(keys), "VEC3", None)
        scl = accessor(b"".join(struct.pack("<3f", s * sx, s * sy, s * sx) for _, h, sx, sy, _ in keys),
                       5126, len(keys), "VEC3", None)
        rot = accessor(b"".join(struct.pack("<4f", *quat(yaw_deg + 1.5 * tilt, pitch_deg)) for *_, tilt in keys),
                       5126, len(keys), "VEC4", None)
        # backdrop rays turn one ray pair per loop, so the loop is seamless
        n_rays = 16
        spin = accessor(b"".join(struct.pack("<4f", *quat_z(-720.0 / n_rays * t / times[-1])) for t in times),
                        5126, len(times), "VEC4", None)
        samplers = [{"input": t_in, "output": o, "interpolation": "LINEAR"} for o in (mov, scl, rot, spin)]
        channels = [{"sampler": 0, "target": {"node": 0, "path": "translation"}},
                    {"sampler": 1, "target": {"node": 0, "path": "scale"}},
                    {"sampler": 2, "target": {"node": 0, "path": "rotation"}}]
        if len(nodes) > 1:
            channels.append({"sampler": 3, "target": {"node": 1, "path": "rotation"}})
        anims = [{"name": "Hop", "samplers": samplers, "channels": channels}]
    elif sway > 0:  # plain style: a slow looping sway and bob
        n_keys = int(period * 10) + 1
        times = [period * k / (n_keys - 1) for k in range(n_keys)]
        ph = [2 * math.pi * t / period for t in times]
        t_in = accessor(b"".join(struct.pack("<f", t) for t in times), 5126, n_keys, "SCALAR", None,
                        ([0.0], [period]))
        rot = accessor(b"".join(struct.pack("<4f", *quat(yaw_deg + sway * math.sin(a), pitch_deg + 0.3 * sway * math.sin(2 * a)))
                                for a in ph), 5126, n_keys, "VEC4", None)
        mov = accessor(b"".join(struct.pack("<3f", 0.0, 1.0 + 0.6 * math.sin(2 * a), 0.0) for a in ph), 5126, n_keys,
                       "VEC3", None)
        anims = [{"name": "Sway", "samplers": [{"input": t_in, "output": rot, "interpolation": "LINEAR"},
                                                {"input": t_in, "output": mov, "interpolation": "LINEAR"}],
                  "channels": [{"sampler": 0, "target": {"node": 0, "path": "rotation"}},
                               {"sampler": 1, "target": {"node": 0, "path": "translation"}}]}]
    gltf = {
        "asset": {"version": "2.0", "generator": "HM3DS make_banner3d"},
        "scene": 0,
        "scenes": [{"nodes": list(range(len(nodes)))}],
        "nodes": nodes,
        "meshes": gl_meshes,
        "materials": [{"name": "Logo", "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1],
                                                                 "metallicFactor": 0.0, "roughnessFactor": 0.6}}],
        "buffers": [{"byteLength": len(blob),
                     "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(blob)).decode()}],
        "bufferViews": views,
        "accessors": accessors,
    }
    if anims:
        gltf["animations"] = anims
    with open(out, "w") as f:
        json.dump(gltf, f)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("out")
    ap.add_argument("--style", choices=("pop", "plain"), default="plain",
                    help="pop: glossy logo, white sticker border, ray backdrop, hop loop; plain: dark outline, sway")
    ap.add_argument("--depth", type=float, default=2.0, help="block depth in art pixels")
    ap.add_argument("--relief", type=float, default=0.0, help="extra depth for the brightest pixels")
    ap.add_argument("--outline", type=float, default=1.5, help="backing plate thickness (0 = none)")
    ap.add_argument("--height", type=float, default=None, help="logo height in banner scene units (~24 visible)")
    ap.add_argument("--width", type=float, default=30.0, help="max logo width in banner scene units (~40 visible)")
    ap.add_argument("--sway", type=float, default=14.0, help="plain style: looping sway in degrees (0 = static)")
    ap.add_argument("--period", type=float, default=None, help="animation loop length in seconds")
    ap.add_argument("--yaw", type=float, default=None)
    ap.add_argument("--pitch", type=float, default=6.0)
    a = ap.parse_args()
    pop = a.style == "pop"
    height = a.height if a.height is not None else (11.0 if pop else 13.0)
    period = a.period if a.period is not None else (2.5 if pop else 4.0)
    yaw = a.yaw if a.yaw is not None else (-10.0 if pop else -16.0)
    cells, gw, gh = load_cells(a.image)
    logo = build(cells, gw, gh, a.depth, a.relief, a.outline, pop)
    meshes = [("Logo", logo)] + ([("Backdrop", sunburst())] if pop else [])
    s = min(height / float(gh), a.width / float(gw))  # fit the art in the banner (~40 x 24 units visible)
    write_gltf(a.out, meshes, s, yaw, a.pitch, a.sway, period, pop, gh)
    print(f"make_banner3d: {a.style} style, {len(cells)} blocks ({gw}x{gh}), {len(logo[0])} vertices, "
          f"{len(logo[3]) // 3} triangles -> {a.out}")


if __name__ == "__main__":
    main()
