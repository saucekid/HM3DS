"""Extract the user's own GameMaker Studio 1.4 project into 3DS-ready data.

Usage:
  tools/.venv/Scripts/python tools/extract.py <project_dir> <out_dir>

Output (all git-ignored, never redistributed):
  <out_dir>/romfs/gfx/pageNNN.png      atlas pages (converted to .t3x by tex3ds in the Makefile step)
  <out_dir>/romfs/gfx/tl_<name>.png    tilesets padded to power-of-two
  <out_dir>/romfs/data/sprites.bin     sprite/frame/mask tables        (format: docs/formats.md)
  <out_dir>/romfs/data/fonts.bin       font glyph tables
  <out_dir>/romfs/data/names.txt       object, background, sound, room, font name tables
  <out_dir>/romfs/rooms/<room>.bin     room instances, tiles, views
  <out_dir>/romfs/data/sfx.bin         sound effects (PCM16 for now; DSP-ADPCM in slice 8)
  <out_dir>/music/                     original Ogg Vorbis music, copied unchanged
  <out_dir>/code.json                  room and instance creation code (input for the transpiler)
  <out_dir>/report.json                stats
"""
import glob
import html
import json
import os
import shutil
import struct
import sys
import time
import wave
import xml.etree.ElementTree as ET

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from PIL import Image  # noqa: E402

import inventory  # noqa: E402
import make_buttons  # noqa: E402
from packer import Packer, pot  # noqa: E402

PAGE = 1024
NONE32 = 0xFFFFFFFF


def text(el, tag, default=""):
    return inventory.text(el, tag, default)


# --------------------------------------------------------------------------- sprites

def read_sprites(proj):
    """Returns ordered list of dicts with frames as trimmed RGBA images."""
    out = []
    for path in sorted(glob.glob(os.path.join(proj, "sprites", "*.sprite.gmx"))):
        name = os.path.basename(path)[: -len(".sprite.gmx")]
        root = ET.parse(path).getroot()
        w, h = int(text(root, "width", "0")), int(text(root, "height", "0"))
        frames = []
        for fr in root.iter("frame"):
            im = Image.open(os.path.join(proj, "sprites", fr.text.replace("\\", "/"))).convert("RGBA")
            if im.size != (w, h):  # GM pads/crops to the sprite canvas
                canvas = Image.new("RGBA", (w, h))
                canvas.paste(im, (0, 0))
                im = canvas
            frames.append(im)
        out.append({
            "name": name, "w": w, "h": h,
            "xorig": int(text(root, "xorig", "0")), "yorig": int(text(root, "yorigin", "0")),
            "bbox": tuple(int(text(root, k, "0")) for k in ("bbox_left", "bbox_top", "bbox_right", "bbox_bottom")),
            "colkind": int(text(root, "colkind", "0")),
            "tolerance": int(text(root, "coltolerance", "0")),
            "sepmasks": text(root, "sepmasks", "0") != "0",
            "frames": frames,
        })
    return out


def read_fonts(proj):
    fonts = []
    for path in sorted(glob.glob(os.path.join(proj, "fonts", "*.font.gmx"))):
        name = os.path.basename(path)[: -len(".font.gmx")]
        root = ET.parse(path).getroot()
        img = Image.open(os.path.join(proj, "fonts", name + ".png")).convert("RGBA")
        glyphs = [tuple(int(g.get(k)) for k in ("character", "x", "y", "w", "h", "shift", "offset"))
                  for g in root.iter("glyph")]
        fonts.append({"name": name, "image": img, "glyphs": glyphs,
                      "size": int(text(root, "size", "0"))})
    return fonts


def mask_bits(im, tolerance):
    """1-bit mask, rows padded to bytes, MSB first. Alpha > tolerance = solid."""
    w, h = im.size
    alpha = im.getchannel("A").tobytes()
    stride = (w + 7) // 8
    out = bytearray(stride * h)
    for y in range(h):
        row = alpha[y * w:(y + 1) * w]
        for x in range(w):
            if row[x] > tolerance:
                out[y * stride + (x >> 3)] |= 0x80 >> (x & 7)
    return bytes(out)


def mask_is_sparse(s, limit=0.8):
    """True when the solid pixels fill less than `limit` of the sprite's collision box (frame 0)."""
    im = s["frames"][0]
    l, t, r, b = s["bbox"]
    if r < l or b < t:
        return False
    alpha = im.getchannel("A").crop((l, t, r + 1, b + 1)).tobytes()
    solid = sum(1 for a in alpha if a > s["tolerance"])
    return solid < limit * len(alpha)


# --------------------------------------------------------------------------- main

def main():
    proj, out = sys.argv[1], sys.argv[2]
    t_start = time.time()
    romfs = os.path.join(out, "romfs")
    for d in ("gfx", "data", "rooms"):
        os.makedirs(os.path.join(romfs, d), exist_ok=True)
    report = {}

    # Inventory closure decides which sprites go on the resident "core" pages.
    objs = inventory.load_objects(proj)
    scripts = inventory.load_scripts(proj)
    rooms = inventory.load_rooms(proj)
    sprites = read_sprites(proj)
    # HM3DS's own 3DS button icons (tools/make_buttons.py), after the game's sprites so every game
    # sprite keeps its index; they go on the resident core pages (prompts can show up in any room).
    port_sprites = make_buttons.build()
    sprites += port_sprites
    fonts = read_fonts(proj)
    sprite_names = {s["name"] for s in sprites}
    stub = {n: {} for n in sprite_names}
    core, _ = inventory.closure(["objControls", "objPlayer"] + [o for o in objs if objs[o]["persistent"]],
                                objs, scripts, stub)
    core |= {p["name"] for p in port_sprites}
    # rmControls (start-up room) closure = global set measured in Phase 1
    ctl = rooms.get("rmControls")
    if ctl:
        extra = [i for i in set(inventory.IDENT.findall(ctl["creation_code"])) if i in objs]
        more, _ = inventory.closure(ctl["instances"] + extra, objs, scripts, stub)
        core |= more

    # ---- pack: core group first, then the rest (fonts are core) ----
    def frame_items(group_filter):
        items = []
        for si, s in enumerate(sprites):
            if group_filter(s["name"]):
                for fi, im in enumerate(s["frames"]):
                    bb = im.getchannel("A").getbbox()
                    if bb:
                        items.append((("s", si, fi), bb[2] - bb[0], bb[3] - bb[1]))
        return items

    font_items = [(("f", i, 0), f["image"].width, f["image"].height) for i, f in enumerate(fonts)]

    # Per-room sprite sets (same upper-bound closure as tools/inventory.py).
    room_sprites = {}
    for rname, r in rooms.items():
        extra = [i for i in set(inventory.IDENT.findall(r["creation_code"])) if i in objs]
        spr, _ = inventory.closure(r["instances"] + extra, objs, scripts, stub)
        # Sprites named directly in the room's or its instances' creation code (e.g. the vandalized
        # car: sprite_index=sprCarThrashed) also need their pages; only objects were counted before,
        # so those draws were skipped and the car's underside showed above the player.
        spr |= {i for i in set(inventory.IDENT.findall(r["creation_code"])) if i in sprite_names}
        room_sprites[rname] = spr - core

    # Core pages first; then room-only sprites packed room by room so each room's
    # sprites share as few pages as possible; then sprites no room reaches.
    packer = Packer(PAGE, PAGE)
    packer.add(frame_items(lambda n: n in core) + font_items)
    core_pages = len(packer.pages)
    placed = set(core)
    for rname in sorted(rooms):
        todo = room_sprites[rname] - placed
        if todo:
            packer.add(frame_items(lambda n: n in todo), first_page=core_pages)
            placed |= todo
    packer.add(frame_items(lambda n: n not in placed), first_page=core_pages)
    placements = packer.placements
    sizes, fill = packer.sizes()
    page_info = [{"group": "core" if i < core_pages else "room", "w": w, "h": h, "fill": round(f, 3)}
                 for i, ((w, h), f) in enumerate(zip(sizes, fill))]
    sprite_index = {s["name"]: i for i, s in enumerate(sprites)}

    def pages_of(names):
        pg = set()
        for n in names:
            si = sprite_index[n]
            for fi in range(len(sprites[si]["frames"])):
                if ("s", si, fi) in placements:
                    pg.add(placements[("s", si, fi)][0])
        return sorted(p for p in pg if p >= core_pages)

    room_pages = {r: pages_of(room_sprites[r]) for r in rooms}

    pages = [Image.new("RGBA", (p["w"], p["h"])) for p in page_info]
    frames_bin, masks_bin = bytearray(), bytearray()
    sprites_bin, strtab = bytearray(), bytearray()

    def add_str(s):
        off = len(strtab)
        strtab.extend(s.encode() + b"\0")
        return off

    frame_count = 0
    for si, s in enumerate(sprites):
        first = frame_count
        for fi, im in enumerate(s["frames"]):
            bb = im.getchannel("A").getbbox()
            if bb and ("s", si, fi) in placements:
                pi, x, y = placements[("s", si, fi)]
                pages[pi].paste(im.crop(bb), (x, y))
                frames_bin += struct.pack("<HHHHHhhH", pi, x, y, bb[2] - bb[0], bb[3] - bb[1], bb[0], bb[1], 0)
            else:
                frames_bin += struct.pack("<HHHHHhhH", 0xFFFF, 0, 0, 0, 0, 0, 0, 0)
            frame_count += 1
        mask_off = NONE32
        # GMX colkind 0 = precise. Only shapes that differ from their box (the elevator's open
        # U-frame, ...) get a pixel mask; filled shapes collide by box at runtime, as cheaply as before.
        if s["colkind"] == 0 and s["frames"] and mask_is_sparse(s):
            mask_off = len(masks_bin)
            src = s["frames"] if s["sepmasks"] else [s["frames"][0]]
            for im in src:
                masks_bin += mask_bits(im, s["tolerance"])
        sprites_bin += struct.pack("<IHHhhhhhhBBHII", add_str(s["name"]), s["w"], s["h"],
                                   s["xorig"], s["yorig"], *s["bbox"],
                                   s["colkind"], 1 if s["sepmasks"] else 0, len(s["frames"]),
                                   first, mask_off)

    # fonts: image goes on a page; glyph table references it
    fonts_bin = bytearray(struct.pack("<4sHH", b"HMFN", 1, len(fonts)))
    for i, f in enumerate(fonts):
        pi, x, y = placements[("f", i, 0)]
        pages[pi].paste(f["image"], (x, y))
        fonts_bin += struct.pack("<32sHHHHH", f["name"].encode()[:31], pi, x, y, f["size"], len(f["glyphs"]))
        for g in f["glyphs"]:
            fonts_bin += struct.pack("<HHHHHhh", *g)

    header = struct.pack("<4sHHIIII", b"HMSP", 1, len(pages), len(sprites), frame_count,
                         len(strtab), len(masks_bin))
    page_tab = b"".join(struct.pack("<HHHH", p["w"], p["h"], 0 if p["group"] == "core" else 1, 0)
                        for p in page_info)
    with open(os.path.join(romfs, "data", "sprites.bin"), "wb") as f:
        f.write(header + page_tab + sprites_bin + frames_bin + strtab + masks_bin)
    with open(os.path.join(romfs, "data", "fonts.bin"), "wb") as f:
        f.write(fonts_bin)
    for i, im in enumerate(pages):
        im.save(os.path.join(romfs, "gfx", f"page{i:03d}.png"))

    report["sprites"] = {"count": len(sprites), "frames": frame_count, "core_sprites": len(core & sprite_names),
                         "fonts": len(fonts), "pages": page_info,
                         "page_bytes_rgba8": sum(p["w"] * p["h"] * 4 for p in page_info),
                         "core_page_bytes_rgba8": sum(p["w"] * p["h"] * 4 for p in page_info if p["group"] == "core"),
                         "mask_bytes": len(masks_bin)}
    print(f"sprites: {len(sprites)} sprites, {frame_count} frames, {len(pages)} pages "
          f"({report['sprites']['core_page_bytes_rgba8']/2**20:.1f} MiB core, "
          f"{report['sprites']['page_bytes_rgba8']/2**20:.1f} MiB total RGBA8), masks {len(masks_bin)/1024:.0f} KiB")

    rp = [len(v) for v in room_pages.values()]
    report["sprites"]["room_pages_per_room"] = {"max": max(rp), "mean": round(sum(rp) / len(rp), 2)}
    print(f"room pages per room: max {max(rp)}, mean {sum(rp)/len(rp):.2f}")

    export_world(proj, romfs, out, objs, rooms, report, sprite_index, room_pages,
                 [s["name"] for s in sprites])
    export_audio(proj, romfs, out, report)

    report["seconds"] = round(time.time() - t_start, 1)
    with open(os.path.join(out, "report.json"), "w") as f:
        json.dump(report, f, indent=1)
    print(f"done in {report['seconds']} s -> {out}")


# --------------------------------------------------------------------------- tilesets, rooms

def export_world(proj, romfs, out, objs, rooms_inv, report, sprite_index, room_pages, sprite_names):
    obj_names = sorted(objs)
    obj_id = {n: i for i, n in enumerate(obj_names)}

    # objects.bin: per-object defaults the runtime needs before any code runs.
    ob = bytearray(struct.pack("<4sHH", b"HMOB", 1, len(obj_names)))
    for n in obj_names:
        o = objs[n]
        root = ET.parse(os.path.join(proj, "objects", n + ".object.gmx")).getroot()
        ob += struct.pack("<HHHBBBBi",
                          sprite_index.get(o["sprite"], 0xFFFF), sprite_index.get(o["mask"], 0xFFFF),
                          obj_id.get(o["parent"], 0xFFFF),
                          1 if text(root, "visible", "0") != "0" else 0,
                          1 if text(root, "solid", "0") != "0" else 0,
                          1 if o["persistent"] else 0, 0, o["depth"])
    with open(os.path.join(romfs, "data", "objects.bin"), "wb") as f:
        f.write(ob)
    bgs = []
    for path in sorted(glob.glob(os.path.join(proj, "background", "*.background.gmx"))):
        name = os.path.basename(path)[: -len(".background.gmx")]
        root = ET.parse(path).getroot()
        im = Image.open(os.path.join(proj, "background", text(root, "data").replace("\\", "/"))).convert("RGBA")
        padded = Image.new("RGBA", (pot(im.width), pot(im.height)))
        padded.paste(im, (0, 0))
        padded.save(os.path.join(romfs, "gfx", f"tl_{name}.png"))
        bgs.append(name)
    bg_id = {n: i for i, n in enumerate(bgs)}
    # GM room order (room 0 is the first room; room_goto_next/previous step through it) comes
    # from the project file; rooms it doesn't list follow alphabetically.
    proj_file = glob.glob(os.path.join(proj, "*.project.gmx"))
    ordered = []
    if proj_file:
        for r in ET.parse(proj_file[0]).getroot().iter("room"):
            n = (r.text or "").replace("\\", "/").split("/")[-1]
            if n in rooms_inv and n not in ordered:
                ordered.append(n)
    room_names = ordered + sorted(n for n in rooms_inv if n not in ordered)

    code = {"rooms": {}}
    total_inst = total_tiles = 0
    for rname in room_names:
        root = ET.parse(os.path.join(proj, "rooms", rname + ".room.gmx")).getroot()
        rcode = {"creation": text(root, "code", ""), "instances": []}
        views = [v.attrib for v in root.iter("view")]
        insts = list(root.iter("instance"))
        tiles = list(root.iter("tile"))
        b = bytearray(struct.pack("<4sHHHHIBBHII", b"HMRM", 3,
                                  int(text(root, "width", "0")), int(text(root, "height", "0")),
                                  int(text(root, "speed", "60")), int(text(root, "colour", "0")) & 0xFFFFFFFF,
                                  1 if text(root, "persistent", "0") != "0" else 0,
                                  1 if text(root, "enableViews", "0") != "0" else 0,
                                  len(views), len(insts), len(tiles)))
        for v in views:
            follow = obj_id.get(html.unescape(v.get("objName", "")), 0xFFFF)
            b += struct.pack("<BBH" + "h" * 12, 1 if v.get("visible") == "-1" else 0, 0, follow,
                             *(int(v.get(k)) for k in ("xview", "yview", "wview", "hview", "xport", "yport",
                                                       "wport", "hport", "hborder", "vborder",
                                                       "hspeed", "vspeed")))
        for inst in insts:
            c = html.unescape(inst.get("code") or "")
            cid = -1
            if c.strip():
                cid = len(rcode["instances"])
                rcode["instances"].append(c)
            b += struct.pack("<HHfffffIi", obj_id.get(inst.get("objName"), 0xFFFF), 0,
                             float(inst.get("x")), float(inst.get("y")),
                             float(inst.get("scaleX", 1)), float(inst.get("scaleY", 1)),
                             float(inst.get("rotation", 0)), int(inst.get("colour", "4294967295")) & 0xFFFFFFFF, cid)
        for t in tiles:
            b += struct.pack("<HHiiHHHHiffI", bg_id.get(t.get("bgName"), 0xFFFF), 0,
                             int(t.get("x")), int(t.get("y")), int(t.get("xo")), int(t.get("yo")),
                             int(t.get("w")), int(t.get("h")), int(t.get("depth")),
                             float(t.get("scaleX", 1)), float(t.get("scaleY", 1)),
                             int(t.get("colour", "4294967295")) & 0xFFFFFFFF)
        # v2: room atlas pages this room needs (core pages are always resident).
        pages = room_pages.get(rname, [])
        b += struct.pack(f"<H{len(pages)}H", len(pages), *pages)
        # v3: background image layers (GM room backgrounds: tiled, scrolling; e.g. the biker
        # ending's road). Image size from the background's .gmx so the runtime can tile it.
        layers = []
        for bgel in root.iter("background"):
            nm = html.unescape(bgel.get("name", ""))
            if bgel.get("visible") != "-1" or nm not in bg_id:
                continue
            bpath = os.path.join(proj, "background", nm + ".background.gmx")
            if not os.path.exists(bpath):
                continue
            broot = ET.parse(bpath).getroot()
            layers.append(struct.pack("<HBBBBBBiiffHH", bg_id[nm], 1, 1 if bgel.get("foreground") == "-1" else 0,
                                      1 if bgel.get("htiled") == "-1" else 0, 1 if bgel.get("vtiled") == "-1" else 0,
                                      1 if bgel.get("stretch") == "-1" else 0, 0,
                                      int(bgel.get("x", "0")), int(bgel.get("y", "0")),
                                      float(bgel.get("hspeed", "0")), float(bgel.get("vspeed", "0")),
                                      int(text(broot, "width", "0")), int(text(broot, "height", "0"))))
        b += struct.pack("<H", len(layers)) + b"".join(layers)
        with open(os.path.join(romfs, "rooms", rname + ".bin"), "wb") as f:
            f.write(b)
        code["rooms"][rname] = rcode
        total_inst += len(insts)
        total_tiles += len(tiles)

    sounds = sorted(os.path.basename(p)[: -len(".sound.gmx")]
                    for p in glob.glob(os.path.join(proj, "sound", "*.sound.gmx")))
    fonts = sorted(os.path.basename(p)[: -len(".font.gmx")]
                   for p in glob.glob(os.path.join(proj, "fonts", "*.font.gmx")))
    with open(os.path.join(romfs, "data", "names.txt"), "w", newline="\n") as f:
        for title, names in (("sprites", sprite_names), ("objects", obj_names), ("backgrounds", bgs),
                             ("sounds", sounds),
                             ("rooms", room_names), ("fonts", fonts)):
            f.write(f"[{title}] {len(names)}\n")
            f.writelines(n + "\n" for n in names)
    with open(os.path.join(out, "code.json"), "w") as f:
        json.dump(code, f)
    report["world"] = {"rooms": len(room_names), "instances": total_inst, "tiles": total_tiles,
                       "objects": len(obj_names), "tilesets": bgs}
    print(f"world: {len(room_names)} rooms, {total_inst} instances, {total_tiles} tiles, {len(bgs)} tilesets")


# --------------------------------------------------------------------------- audio

def export_audio(proj, romfs, out, report):
    # SFX: mono DSP-ADPCM (decoded by the 3DS DSP at no CPU cost). Encodes are cached by content hash.
    import hashlib
    import numpy as np
    import dspadpcm
    names = sorted(os.path.basename(p)[: -len(".sound.gmx")]
                   for p in glob.glob(os.path.join(proj, "sound", "*.sound.gmx")))
    cache_dir = os.path.join(out, "adpcm_cache")
    os.makedirs(cache_dir, exist_ok=True)
    table, blob = bytearray(), bytearray()
    pcm_bytes, snrs = 0, []
    for n in names:
        root = ET.parse(os.path.join(proj, "sound", n + ".sound.gmx")).getroot()
        vol = float(root.find("volume/volume").text)
        with wave.open(os.path.join(proj, "sound", "audio", text(root, "data")), "rb") as w:
            assert w.getsampwidth() == 2, n
            raw = w.readframes(w.getnframes())
            ch, rate, frames = w.getnchannels(), w.getframerate(), w.getnframes()
        pcm_bytes += len(raw)
        pcm = np.frombuffer(raw, dtype="<i2").astype(np.int32)
        if ch == 2:  # GM plays these non-positionally: mix to mono
            pcm = (pcm[0::2] + pcm[1::2]) // 2
        pcm = pcm.astype(np.int16)
        key = hashlib.sha1(pcm.tobytes()).hexdigest()
        cpath = os.path.join(cache_dir, key + ".bin")
        if os.path.exists(cpath):
            with open(cpath, "rb") as f:
                hdr, data = f.read(1)[0], f.read()
            coefs = [int(v) for pair in dspadpcm.COEFS for v in pair]
        else:
            data, coefs, hdr = dspadpcm.encode(pcm)
            with open(cpath, "wb") as f:
                f.write(bytes([hdr]) + data)
            snrs.append(dspadpcm.snr_db(pcm, dspadpcm.decode(data, coefs, len(pcm))))
        blob += b"\0" * (-len(blob) % 16)
        table += struct.pack("<32sIIHHf16hHH", n.encode()[:31], len(blob), len(pcm), rate, 0, vol, *coefs, hdr, 0)
        blob += data
    with open(os.path.join(romfs, "data", "sfx.bin"), "wb") as f:
        f.write(struct.pack("<4sHH", b"HMSF", 2, len(names)) + table + blob)

    # Music: copy the original Ogg Vorbis files unchanged (streamed on device, slice 8).
    mdir = os.path.join(out, "music")
    os.makedirs(mdir, exist_ok=True)
    music = sorted(glob.glob(os.path.join(proj, "datafiles", "*.ogg")) +
                   glob.glob(os.path.join(proj, "datafiles", "*", "*.ogg")))
    msize = 0
    for p in music:
        dst = os.path.join(mdir, os.path.basename(p))
        if not os.path.exists(dst) or os.path.getsize(dst) != os.path.getsize(p):
            shutil.copyfile(p, dst)
        msize += os.path.getsize(p)
    report["audio"] = {"sfx": len(names), "sfx_bytes_adpcm": len(blob), "sfx_bytes_pcm": pcm_bytes,
                       "sfx_min_snr_db": round(min(snrs), 1) if snrs else None,
                       "music_files": len(music), "music_bytes": msize}
    print(f"audio: {len(names)} sfx -> {len(blob)/2**20:.2f} MiB DSP-ADPCM (from {pcm_bytes/2**20:.1f} MiB PCM"
          + (f", min SNR {min(snrs):.1f} dB" if snrs else ", cached") + f"), {len(music)} music files "
          f"({msize/2**20:.0f} MiB, copied unchanged)")


if __name__ == "__main__":
    main()
