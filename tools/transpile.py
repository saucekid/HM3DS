"""Transpile a GameMaker Studio 1.4 project's GML to C++ for the HM3DS runtime.

Usage: python tools/transpile.py <project_dir> <names.txt> <out_dir> [--runtime src/gm]

Writes (all derived from the user's game, git-ignored):
  gm_ids.h          variable ids (V_*), counts
  gen_builtins.h    declarations of every builtin function the game calls
  gen_decls.h       declarations of scripts and object action functions
  gen_scripts_N.cpp scripts
  gen_obj_N.cpp     object actions + event functions
  gen_tables.cpp    object table (parent, events), script table, variable names
  gen_stubs.cpp     logging stubs for builtins the runtime doesn't implement yet
  transpile_report.json
"""
import glob
import html
import json
import os
import re
import sys
import xml.etree.ElementTree as ET

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gml.emit import Program, Unit, cstr  # noqa: E402
from gml.parser import parse  # noqa: E402

CHUNK = 60  # objects per generated .cpp (keeps compile units moderate)


def read_names(path):
    sections, cur = {}, None
    with open(path) as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("["):
                cur = line[1:line.index("]")]
                sections[cur] = []
            elif cur and line:
                sections[cur].append(line)
    return sections


def implemented_builtins(runtime_dir):
    names = set()
    for p in glob.glob(os.path.join(runtime_dir, "*.cpp")):
        with open(p, encoding="utf-8") as f:
            names |= set(re.findall(r"GMFUNC\((\w+)\)", f.read()))
    return names


# Port readability tweaks applied to the game's source text before transpiling: {object: [(old, new)]}.
# Each `old` must match exactly; a miss is reported so a changed source can't silently drop a patch.
SOURCE_PATCHES = {
    # Pause menu items slide out sideways by 260 px, enough for the 400 px screen they were laid out
    # for but not the 480 px pause view (plus the puzzle's 40 px centring shift): the left-going
    # items stayed half on screen behind the puzzle. 420 px clears the screen either way.
    "objPause": [("260*(1-factor)", "420*(1-factor)")],
    "objPauseUpdated": [("260*(1-factor)", "420*(1-factor)")],
    # Leaving the puzzle hands control back to objPause, but the pause menu in use is objPauseUpdated
    # (objPause swaps itself out), so it stayed in puzzle mode and reopened the puzzle at once.
    "objPuzzle": [
        ("objPause.on=1", "with objPause on=1 with objPauseUpdated on=1"),
        ("objPause.state=0", "with objPause state=0 with objPauseUpdated state=0"),
        ("objPause.textdir1=0", "with objPause textdir1=0 with objPauseUpdated textdir1=0"),
        ("objPause.textdir2=0", "with objPause textdir2=0 with objPauseUpdated textdir2=0"),
    ],
    # Mask select: the mask's name and description drawn 1.4x for the 3DS screen, description lower.
    "scrDrawMaskMenu": [
        ("draw_text(150+32*9-maskx*9", "draw_text_transformed(150+32*9-maskx*9"),
        (",name[select])", ",name[select],1.4,1.4,0)"),
        (",string_upper(description[select]))", ",string_upper(description[select]),1.4,1.4,0)"),
        ("view_hview[0]/2+29", "view_hview[0]/2+38"),
    ],
    # Chapter select: fntDate is drawn 1.5x by the port, so the grade's fixed offsets are scaled to
    # match (they overlapped the high score), and the intro lines below move down with them.
    "objLevelSelect": [
        ("y_textGrade  = y_text + 15;", "y_textGrade  = y_text + 23;"),
        ("x_rankGrade  = 46;", "x_rankGrade  = 69;"),
        ("y_textIntro  = y_text + 44;", "y_textIntro  = y_text + 42;"),
        ("y_textIntroOption  = y_text + 44 + 10;", "y_textIntroOption  = y_text + 42 + 15;"),
        # the chapter's mask icon and secret token move up into the GRADE row, right of the grade
        # letter (their own row under it no longer fits above the intro lines at this text size)
        ("x_mask       = (sprite_get_width(sprMaskDropFront)/2) - 2;", "x_mask       = 112;"),
        ("y_mask       = y_textGrade + 17;", "y_mask       = y_textGrade + 8;"),
        # the original draws the "no grade" dash at x_text+x_text+..., far off screen
        ("draw_text(x_text+x_text+x_rankGrade,y_rankGrade,", "draw_text(x_text+x_textGrade+x_rankGrade,y_rankGrade,"),
    ],
    # Tutorial: the movement line is built from the key variables ("your " + "W"+"A"+"S"+"D" +
    # "-keys and MOUSE."), so the prompt translation never saw WASD. As one literal it does
    # (Circle Pad and C-Stick icons). Script patches are keyed by script name.
    "scrGetMessage": [
        ('my_id.line2[1]="your "+upkey+leftkey+downkey+rightkey+"-keys and MOUSE."',
         'my_id.line2[1]="your WASD-keys and MOUSE."'),
    ],
    # Chapter clear banner, letter by letter in fntPointShow (shared with other screens, so scaled
    # here, not per font): letters 1.5x, spaced and centred to match.
    "objLevelComplete": [
        ("start_x=view_wview[0]/2-string_width(text)*0.5", "start_x=view_wview[0]/2-string_width(text)*0.75"),
        (",letter,1,1,0)", ",letter,1.5,1.5,0)"),
        ("start_x+=string_width(letter)", "start_x+=string_width(letter)*1.5"),
    ],
    # The gore surfaces survive the pause only if the surface manager sees a pause object at the pause
    # room's start, but rmPause's objPause immediately swaps itself for objPauseUpdated (the menu with
    # Restart), so the guard missed and Resume came back with every surface freed: all gore gone.
    "objSurfaceManager": [
        ("if instance_exists(objPause) exit",
         "if instance_exists(objPause) or instance_exists(objPauseUpdated) exit"),
    ],
    # The floor's location name ("Brickell Metro Station") under the car at level start: fntDate is
    # tiny on the 3DS top screen, so draw it at twice the size (shadow offset doubled to match).
    "objEffector": [
        # (fntDate is already drawn 1.5x by the port, so 1.333 here makes 2x.)
        ("draw_text(view_wview[0]/2+1,view_hview[0]*0.7+1,leveltitle)",
         "draw_text_transformed(view_wview[0]/2+2,view_hview[0]*0.7+2,leveltitle,1.333,1.333,0)"),
        ("draw_text(view_wview[0]/2,view_hview[0]*0.7,leveltitle)",
         "draw_text_transformed(view_wview[0]/2,view_hview[0]*0.7,leveltitle,1.333,1.333,0)"),
    ],
}


def actions_of(event):
    """Yields ('code', src) | ('script', name, [arg exprs]) | ('ifvar', var, value, op, isnot)."""
    for act in event.iter("action"):
        kind, aid = act.findtext("kind"), act.findtext("id")
        args = list(act.iter("argument"))
        if kind == "7" and aid == "603":
            yield ("code", args[0].findtext("string") or "" if args else "")
        elif act.findtext("functionname") == "action_execute_script":
            yield ("script", args[0].findtext("script"),
                   [a.findtext("string") or "0" for a in args[1:]], act.findtext("whoName"))
        elif act.findtext("functionname") == "action_if_variable":
            yield ("ifvar", args[0].findtext("string"), args[1].findtext("string") or "0",
                   int(args[2].findtext("string") or "0"), act.findtext("isnot") == "1",
                   act.findtext("whoName"))
        else:
            yield ("unsupported", act.findtext("functionname") or f"{kind}/{aid}")



# ---- draw culling analysis ----
def _split_args(s):
    out, depth, cur = [], 0, ""
    for ch in s:
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    out.append(cur.strip())
    return out


def _near(arg, axis):
    a = arg.replace(" ", "")
    return a == axis or re.fullmatch(axis + r"[+-]\d+(?:\.\d+)?", a) and abs(float(re.split(r"[+-]", a, 1)[1])) <= 16


def draw_is_cullable(sources):
    """True if a draw event only draws the instance's own sprite at (about) its own position, with no
    function calls in the other arguments (a skipped random() would change the RNG sequence)."""
    text = "\n".join(sources)
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    stmts = [t.strip() for t in re.split(r"[;\n]", text) if t.strip()]
    if not stmts:
        return False
    for st in stmts:
        if re.fullmatch(r"draw_self\(\s*\)", st):
            continue
        m = re.fullmatch(r"(draw_sprite|draw_sprite_ext)\((.*)\)", st)
        if not m:
            return False
        args = _split_args(m.group(2))
        want = 4 if m.group(1) == "draw_sprite" else 9
        if len(args) != want or args[0] != "sprite_index":
            return False
        if not (_near(args[2], "x") and _near(args[3], "y")):
            return False
        if want == 9:
            if args[4] not in ("image_xscale", "1") or args[5] not in ("image_yscale", "1"):
                return False
        if any("(" in a for a in args):
            return False
    return True


def main():
    proj, names_path, out = sys.argv[1], sys.argv[2], sys.argv[3]
    runtime = sys.argv[sys.argv.index("--runtime") + 1] if "--runtime" in sys.argv else "src/gm"
    os.makedirs(out, exist_ok=True)
    names = read_names(names_path)

    scripts = sorted(os.path.basename(p)[:-4] for p in glob.glob(os.path.join(proj, "scripts", "*.gml")))
    resources = {}
    for kind in ("sprites", "objects", "backgrounds", "sounds", "rooms", "fonts"):
        for i, n in enumerate(names.get(kind, [])):
            resources[n] = (kind, i)
    for i, n in enumerate(scripts):
        resources[n] = ("scripts", i)
    obj_names = names["objects"]
    obj_id = {n: i for i, n in enumerate(obj_names)}

    prog = Program(resources, scripts, implemented_builtins(runtime))
    report = {"errors": [], "unsupported_actions": {}}

    # ---- scripts ----
    script_src = []
    patched = set()
    for n in scripts:
        with open(os.path.join(proj, "scripts", n + ".gml"), encoding="utf-8", errors="replace") as f:
            src = f.read()
        for old, new in SOURCE_PATCHES.get(n, []):
            if old in src:
                src = src.replace(old, new)
                patched.add((n, old))
        u = Unit(prog, "script")
        try:
            script_src.append(u.function(parse(src), f"gm::Value s_{n}(gm::Inst* self, gm::Inst* other, gm::Args args)",
                                         f"script {n}"))
        except Exception as e:  # noqa: BLE001 - report and stub
            report["errors"].append(f"script {n}: {e}")
            script_src.append(f"gm::Value s_{n}(gm::Inst* self, gm::Inst* other, gm::Args args) "
                              f"{{ (void)self; (void)other; (void)args; gm::missing({cstr('script ' + n)}); return gm::Value(); }}\n")

    # ---- objects ----
    obj_chunks, obj_tables, decls, draw_cull = [], [], [], []
    for oi, on in enumerate(obj_names):
        root = ET.parse(os.path.join(proj, "objects", on + ".object.gmx")).getroot()
        parent = root.findtext("parentName")
        events, code = [], []
        cull = -1  # -1 no own draw event (inherits), 0 custom drawing, 1 own-sprite only
        for ev in root.iter("event"):
            if ev.get("eventtype") == "8" and (ev.get("enumb") or "0") == "0":
                acts = list(actions_of(ev))
                cull = 1 if acts and all(a[0] == "code" for a in acts) and draw_is_cullable([a[1] for a in acts]) else 0
            et = int(ev.get("eventtype"))
            en = ev.get("enumb")
            if et == 4:
                target = ev.get("ename")
                if target not in obj_id:
                    continue
                en = obj_id[target]
            en = int(en or 0)
            fname = f"e_{oi}_{et}_{en}"
            body = ["    (void)self; (void)other;"]
            guard_open = False
            for ai, a in enumerate(actions_of(ev)):
                if a[0] == "code":
                    an = f"a_{oi}_{et}_{en}_{ai}"
                    u = Unit(prog, "event")
                    src = a[1]
                    for old, new in SOURCE_PATCHES.get(on, []):
                        if old in src:
                            src = src.replace(old, new)
                            patched.add((on, old))
                    try:
                        code.append(u.function(parse(src), f"static void {an}(gm::Inst* self, gm::Inst* other)",
                                               f"{on} event {et}/{en} action {ai}"))
                    except Exception as e:  # noqa: BLE001
                        report["errors"].append(f"{on} {et}/{en}/{ai}: {e}")
                        code.append(f"static void {an}(gm::Inst*, gm::Inst*) {{ gm::missing({cstr(on + ' action')}); }}\n")
                    call = f"{an}(self, other);"
                elif a[0] == "script":
                    u = Unit(prog, "event")
                    arg_exprs = ", ".join(u.expr(parse("__x = " + s)["body"][0]["value"]) for s in a[2])
                    call = f"(void)s_{a[1]}(self, other, {{{arg_exprs}}});" if a[1] in prog.scripts else "/* missing script */;"
                elif a[0] == "ifvar":
                    u = Unit(prog, "event")
                    var = u.expr(parse("__x = " + a[1])["body"][0]["value"])
                    val = u.expr(parse("__x = " + a[2])["body"][0]["value"])
                    cmp = {0: "eq", 1: "lt", 2: "gt", 3: "le", 4: "ge"}.get(a[3], "eq")
                    neg = "!" if a[4] else ""
                    body.append(f"    if ({neg}gm::truthy(gm::{cmp}({var}, {val})))")
                    guard_open = True
                    continue
                else:
                    report["unsupported_actions"][a[1]] = report["unsupported_actions"].get(a[1], 0) + 1
                    call = f"gm::missing({cstr('action ' + a[1])});"
                body.append(("        " if guard_open else "    ") + call)
                guard_open = False
            code.append(f"void {fname}(gm::Inst* self, gm::Inst* other) {{\n" + "\n".join(body) + "\n}\n")
            decls.append(f"void {fname}(gm::Inst* self, gm::Inst* other);")
            events.append((et, en, fname))
        obj_tables.append((on, obj_id.get(parent, -1), root.findtext("spriteName"), events))
        draw_cull.append(cull)
        if oi % CHUNK == 0:
            obj_chunks.append([])
        obj_chunks[-1].append(f"// ===== {on}\n" + "\n".join(code))

    for on, pats in SOURCE_PATCHES.items():
        for old, _ in pats:
            if (on, old) not in patched:
                report["errors"].append(f"source patch not applied ({on}): {old}")
                print(f"WARNING: source patch not applied ({on}): {old}")

    # ---- rooms: creation code + instance creation code (same numbering as extract.py) ----
    room_names = names["rooms"]
    room_src, room_tables = [], []
    for ri, rn in enumerate(room_names):
        root = ET.parse(os.path.join(proj, "rooms", rn + ".room.gmx")).getroot()
        rc = root.findtext("code") or ""
        rfn = "nullptr"
        if rc.strip():
            rfn = f"rc_{ri}"
            room_src.append(Unit(prog, "event").function(parse(rc), f"static void {rfn}(gm::Inst* self, gm::Inst* other)",
                                                        f"room {rn} creation code"))
        ifns = []
        for inst in root.iter("instance"):
            c = html.unescape(inst.get("code") or "")
            if c.strip():
                fn = f"ic_{ri}_{len(ifns)}"
                room_src.append(Unit(prog, "event").function(parse(c), f"static void {fn}(gm::Inst* self, gm::Inst* other)",
                                                            f"room {rn} instance {inst.get('name')}"))
                ifns.append(fn)
        room_tables.append((rfn, ifns))

    # ---- write ----
    header = "// GENERATED by tools/transpile.py from the user's own game project. Do not commit.\n"
    with open(os.path.join(out, "gm_ids.h"), "w") as f:
        f.write(header + "#pragma once\n#include <cstdint>\nenum VarId : uint16_t {\n")
        for n, i in sorted(prog.var_ids.items(), key=lambda kv: kv[1]):
            f.write(f"    V_{n} = {i},\n")
        f.write("};\n")
        f.write(f"constexpr int kVarCount = {len(prog.var_ids)};\nconstexpr int kBuiltinVarCount = {prog.n_builtin};\n")
        f.write(f"constexpr int kObjectCount = {len(obj_names)};\nconstexpr int kScriptCount = {len(scripts)};\n")
        f.write(f"constexpr int kRoomCount = {len(room_names)};\n")
        for kind in ("objects", "sprites", "rooms", "sounds"):
            for want in ("objPlayer", "objEffector", "objTitleUpdated", "objWall", "objSolid"):
                if kind == "objects" and want in obj_id:
                    f.write(f"constexpr int kObj_{want} = {obj_id[want]};\n")
    with open(os.path.join(out, "gen_builtins.h"), "w") as f:
        f.write(header + "#pragma once\n#include \"gm/value.h\"\nnamespace gm {\n")
        for n in sorted(prog.called_builtins):
            f.write(f"Value f_{n}(Inst* self, Inst* other, Args args);\n")
        f.write("}\n")
    with open(os.path.join(out, "gen_decls.h"), "w") as f:
        f.write(header + "#pragma once\n#include \"gm/runtime.h\"\n#include \"gen_builtins.h\"\n#include \"gm_ids.h\"\n")
        for n in scripts:
            f.write(f"gm::Value s_{n}(gm::Inst* self, gm::Inst* other, gm::Args args);\n")
        f.write("\n".join(decls) + "\n")
    pre = header + "#include \"gen_decls.h\"\n#pragma GCC diagnostic ignored \"-Wunused-variable\"\n" \
                   "#pragma GCC diagnostic ignored \"-Wunused-but-set-variable\"\n\n"
    for i in range(0, len(script_src), 100):
        with open(os.path.join(out, f"gen_scripts_{i // 100}.cpp"), "w") as f:
            f.write(pre + "\n".join(script_src[i:i + 100]))
    for i, chunk in enumerate(obj_chunks):
        with open(os.path.join(out, f"gen_obj_{i}.cpp"), "w") as f:
            f.write(pre + "\n".join(chunk))
    with open(os.path.join(out, "gen_tables.cpp"), "w") as f:
        f.write(pre)
        f.write("const char* const gm_var_names[kVarCount] = {\n")
        f.write(",\n".join(f"    {cstr(n)}" for n, _ in sorted(prog.var_ids.items(), key=lambda kv: kv[1])))
        f.write("\n};\n")
        f.write("const gm::ScriptFn gm_scripts[kScriptCount] = {\n")
        f.write(",\n".join(f"    s_{n}" for n in scripts) + "\n};\n")
        for oi, (on, parent, spr, evs) in enumerate(obj_tables):
            f.write(f"static const gm::EventEntry ev_{oi}[] = {{")
            f.write("".join(f"{{{et},{en},{fn}}}," for et, en, fn in evs))
            f.write("{-1,0,nullptr}};\n")
        f.write("\n".join(room_src))
        for ri, (rfn, ifns) in enumerate(room_tables):
            f.write(f"static const gm::EventFn ri_{ri}[] = {{{', '.join(ifns) or 'nullptr'}}};\n")
        f.write("const gm::RoomCode gm_room_code[kRoomCount] = {\n")
        f.write(",\n".join(f"    {{{rfn}, ri_{ri}, {len(ifns)}}}" for ri, (rfn, ifns) in enumerate(room_tables)))
        f.write("\n};\n")
        f.write("const signed char gm_draw_cull[kObjectCount] = {" + ",".join(str(c) for c in draw_cull) + "};\n")
        # GM runs each event object by object in the project's resource order (then instance order), so
        # e.g. objPlayerMouse (object 0) moves the camera before objEffector saves it for screen shake.
        proj_files = glob.glob(os.path.join(proj, "*.project.gmx"))
        porder = []
        if proj_files:
            porder = [re.split(r"[\\/]", o)[-1] for o in
                      re.findall(r"<object>([^<]*)</object>", open(proj_files[0], encoding="utf-8").read())]
        prank = {n: i for i, n in enumerate(porder)}
        ranks = [prank.get(n, len(porder) + i) for i, n in enumerate(obj_names)]
        f.write("const int gm_event_rank[kObjectCount] = {" + ",".join(str(r) for r in ranks) + "};\n")
        f.write("const gm::ObjectInfo gm_objects[kObjectCount] = {\n")
        f.write(",\n".join(f"    {{{cstr(on)}, {parent}, ev_{oi}}}" for oi, (on, parent, spr, evs) in enumerate(obj_tables)))
        f.write("\n};\n")
    missing = sorted(n for n in prog.called_builtins if n not in prog.implemented)
    with open(os.path.join(out, "gen_stubs.cpp"), "w") as f:
        f.write(header + "#include \"gen_builtins.h\"\n#include \"gm/runtime.h\"\n\n")
        for n in missing:
            f.write(f"GMFUNC({n}) {{ (void)self; (void)other; (void)args; gm::missing({cstr(n)}); return gm::Value(); }}\n")

    calls = prog.called_builtins
    impl_calls = sum(c for n, c in calls.items() if n in prog.implemented)
    report["draw_cullable_objects"] = sum(1 for c in draw_cull if c == 1)
    report.update({
        "scripts": len(scripts), "objects": len(obj_names), "variables": len(prog.var_ids),
        "builtins_used": len(calls), "builtins_implemented": len(calls) - len(missing),
        "builtin_call_sites": sum(calls.values()), "call_sites_implemented": impl_calls,
        "top_missing": sorted(((calls[n], n) for n in missing), reverse=True)[:40],
    })
    with open(os.path.join(out, "transpile_report.json"), "w") as f:
        json.dump(report, f, indent=1)
    print(f"scripts {len(scripts)}, objects {len(obj_names)}, variables {len(prog.var_ids)}, "
          f"errors {len(report['errors'])}, unsupported actions {report['unsupported_actions']}")
    print(f"builtins: {len(calls) - len(missing)}/{len(calls)} implemented, "
          f"call sites {impl_calls}/{sum(calls.values())}")


def sync_changed(tmp, out):
    """Copy only files whose content changed, so make rebuilds only what the transpile touched."""
    import filecmp, shutil
    os.makedirs(out, exist_ok=True)
    changed = 0
    for n in sorted(os.listdir(tmp)):
        src, dst = os.path.join(tmp, n), os.path.join(out, n)
        if not os.path.exists(dst) or not filecmp.cmp(src, dst, shallow=False):
            shutil.copyfile(src, dst)
            changed += 1
    for n in os.listdir(out):  # files the transpiler no longer produces
        if not os.path.exists(os.path.join(tmp, n)):
            os.remove(os.path.join(out, n))
    shutil.rmtree(tmp)
    print(f"generated files changed: {changed}")


if __name__ == "__main__":
    final = sys.argv[3]
    sys.argv[3] = final.rstrip("/\\") + ".tmp"
    if os.path.isdir(sys.argv[3]):
        import shutil
        shutil.rmtree(sys.argv[3])
    main()
    sync_changed(sys.argv[3], final)
