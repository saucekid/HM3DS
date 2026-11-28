"""Inventory a GameMaker Studio 1.4 project (.gmx) for the 3DS port.

Usage:  python -I tools/inventory.py <project_dir> <out_dir>

Reads only the user's local project; writes JSON + a Markdown summary to out_dir
(git-ignored build output). Requires Pillow (tools/requirements.txt).
"""
import json, os, re, sys, glob, html
import xml.etree.ElementTree as ET
from PIL import Image

UNDEF = "<undefined>"


def text(el, tag, default=""):
    e = el.find(tag)
    return e.text if e is not None and e.text is not None else default


def load_sprites(proj, cache_path):
    cache = {}
    if os.path.exists(cache_path):
        with open(cache_path) as f:
            cache = json.load(f)
    sprites = {}
    for path in sorted(glob.glob(os.path.join(proj, "sprites", "*.sprite.gmx"))):
        name = os.path.basename(path)[: -len(".sprite.gmx")]
        root = ET.parse(path).getroot()
        w, h = int(text(root, "width", "0")), int(text(root, "height", "0"))
        frames = [fr.text.replace("\\", "/") for fr in root.iter("frame")]
        key = f"{name}:{w}x{h}:{len(frames)}"
        if key not in cache:
            trimmed = 0
            for fr in frames:
                p = os.path.join(proj, "sprites", fr)
                try:
                    im = Image.open(p).convert("RGBA")
                except OSError:
                    continue
                bb = im.getchannel("A").getbbox()
                if bb:
                    trimmed += (bb[2] - bb[0]) * (bb[3] - bb[1])
            cache[key] = trimmed
        sprites[name] = {
            "w": w, "h": h, "frames": len(frames),
            "raw_px": w * h * len(frames), "trim_px": cache[key],
            "colkind": int(text(root, "colkind", "0")),
            "sepmasks": text(root, "sepmasks", "0") != "0",
        }
    with open(cache_path, "w") as f:
        json.dump(cache, f)
    return sprites


def object_code(root):
    parts = []
    for s in root.iter("string"):
        if s.text:
            parts.append(s.text)
    return "\n".join(parts)


def load_objects(proj):
    objs = {}
    for path in sorted(glob.glob(os.path.join(proj, "objects", "*.object.gmx"))):
        name = os.path.basename(path)[: -len(".object.gmx")]
        root = ET.parse(path).getroot()
        events = [(e.get("eventtype"), e.get("enumb")) for e in root.iter("event")]
        code = object_code(root)
        objs[name] = {
            "sprite": text(root, "spriteName", UNDEF),
            "mask": text(root, "maskName", UNDEF),
            "parent": text(root, "parentName", UNDEF),
            "persistent": text(root, "persistent", "0") != "0",
            "depth": int(text(root, "depth", "0")),
            "events": events,
            "code": code,
            "code_lines": code.count("\n") + (1 if code else 0),
        }
    return objs


def load_scripts(proj):
    scripts = {}
    for path in sorted(glob.glob(os.path.join(proj, "scripts", "*.gml"))):
        name = os.path.basename(path)[:-4]
        with open(path, encoding="utf-8", errors="replace") as f:
            scripts[name] = f.read()
    return scripts


def load_rooms(proj):
    rooms = {}
    for path in sorted(glob.glob(os.path.join(proj, "rooms", "*.room.gmx"))):
        name = os.path.basename(path)[: -len(".room.gmx")]
        root = ET.parse(path).getroot()
        insts = [i.get("objName") for i in root.iter("instance")]
        codes = [html.unescape(i.get("code") or "") for i in root.iter("instance")]
        tiles = [t.get("bgName") for t in root.iter("tile")]
        views = [v.attrib for v in root.iter("view") if v.get("visible") == "-1"]
        rooms[name] = {
            "w": int(text(root, "width", "0")), "h": int(text(root, "height", "0")),
            "instances": insts, "tiles": len(tiles), "tilesets": sorted(set(tiles)),
            "creation_code": text(root, "code", "") + "\n" + "\n".join(codes),
            "view": {k: views[0][k] for k in ("wview", "hview", "wport", "hport")} if views else None,
        }
    return rooms


IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")


def closure(start_objs, objs, scripts, sprites):
    """Upper-bound set of sprites reachable from a room's objects.

    Follows: object sprite/mask, parents, identifiers in event code that name
    sprites, objects (instance_create etc.) or scripts (transitively)."""
    seen_o, seen_s, spr = set(), set(), set()
    stack = list(start_objs)
    while stack:
        o = stack.pop()
        if o in seen_o or o not in objs:
            continue
        seen_o.add(o)
        ob = objs[o]
        for k in ("sprite", "mask"):
            if ob[k] in sprites:
                spr.add(ob[k])
        if ob["parent"] in objs:
            stack.append(ob["parent"])
        code_stack = [ob["code"]]
        while code_stack:
            code = code_stack.pop()
            for ident in set(IDENT.findall(code)):
                if ident in sprites:
                    spr.add(ident)
                elif ident in objs and ident not in seen_o:
                    stack.append(ident)
                elif ident in scripts and ident not in seen_s:
                    seen_s.add(ident)
                    code_stack.append(scripts[ident])
    return spr, seen_o


def main():
    proj, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    sprites = load_sprites(proj, os.path.join(out, "trim_cache.json"))
    objs = load_objects(proj)
    scripts = load_scripts(proj)
    rooms = load_rooms(proj)

    report = {"rooms": {}}
    for rname, r in rooms.items():
        # identifiers in room/instance creation code can also pull in objects
        extra = [i for i in set(IDENT.findall(r["creation_code"])) if i in objs]
        spr, reach = closure(r["instances"] + extra, objs, scripts, sprites)
        raw = sum(sprites[s]["raw_px"] for s in spr)
        trim = sum(sprites[s]["trim_px"] for s in spr)
        report["rooms"][rname] = {
            "size": [r["w"], r["h"]], "view": r["view"],
            "instances": len(r["instances"]), "tiles": r["tiles"],
            "tilesets": r["tilesets"], "objects_reachable": len(reach),
            "sprites": len(spr), "raw_px": raw, "trim_px": trim,
        }

    tot_raw = sum(s["raw_px"] for s in sprites.values())
    tot_trim = sum(s["trim_px"] for s in sprites.values())
    report["totals"] = {
        "sprites": len(sprites), "frames": sum(s["frames"] for s in sprites.values()),
        "raw_px": tot_raw, "trim_px": tot_trim,
        "objects": len(objs), "object_code_lines": sum(o["code_lines"] for o in objs.values()),
        "scripts": len(scripts), "script_lines": sum(s.count("\n") + 1 for s in scripts.values()),
        "rooms": len(rooms),
        "colkind_hist": {},
        "event_hist": {},
    }
    for s in sprites.values():
        k = str(s["colkind"]) + ("/sep" if s["sepmasks"] else "")
        report["totals"]["colkind_hist"][k] = report["totals"]["colkind_hist"].get(k, 0) + 1
    for o in objs.values():
        for et, en in o["events"]:
            k = f"{et}:{en}"
            report["totals"]["event_hist"][k] = report["totals"]["event_hist"].get(k, 0) + 1
    with open(os.path.join(out, "inventory.json"), "w") as f:
        json.dump(report, f, indent=1)

    MiB = 1 / 2**20
    t = report["totals"]
    print(f"sprites {t['sprites']}  frames {t['frames']}  raw {tot_raw*4*MiB:.1f} MiB RGBA8  "
          f"trimmed {tot_trim*4*MiB:.1f} MiB RGBA8 / {tot_trim*2*MiB:.1f} MiB RGBA4")
    print(f"objects {t['objects']} ({t['object_code_lines']} GML lines)  scripts {t['scripts']} "
          f"({t['script_lines']} lines)  rooms {t['rooms']}")
    print("collision kinds:", t["colkind_hist"])
    rows = sorted(report["rooms"].items(), key=lambda kv: -kv[1]["trim_px"])
    print("\nroom                         size       inst  tiles  objs  sprs  trim RGBA8 MiB")
    for name, r in rows:
        print(f"{name:28s} {r['size'][0]:4d}x{r['size'][1]:<5d} {r['instances']:5d} {r['tiles']:6d} "
              f"{r['objects_reachable']:5d} {r['sprites']:5d}  {r['trim_px']*4*MiB:7.1f}")


if __name__ == "__main__":
    main()
