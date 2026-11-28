"""Parse every piece of GML in a GMS 1.4 project and report coverage.

Usage: python tools/gml_check.py <project_dir> [--show N]
Covers scripts, object event code actions, room creation code and instance creation code.
"""
import collections
import glob
import html
import os
import sys
import xml.etree.ElementTree as ET

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gml.parser import ParseError, parse  # noqa: E402
from gml.lexer import LexError  # noqa: E402


def sources(proj):
    for p in sorted(glob.glob(os.path.join(proj, "scripts", "*.gml"))):
        with open(p, encoding="utf-8", errors="replace") as f:
            yield f"script:{os.path.basename(p)[:-4]}", f.read()
    for p in sorted(glob.glob(os.path.join(proj, "objects", "*.object.gmx"))):
        name = os.path.basename(p)[: -len(".object.gmx")]
        for ev in ET.parse(p).getroot().iter("event"):
            for ai, act in enumerate(ev.iter("action")):
                if act.findtext("kind") != "7" or act.findtext("id") != "603":
                    continue  # only "execute code" actions carry GML
                for s in act.iter("string"):
                    yield f"object:{name}:{ev.get('eventtype')}:{ev.get('enumb')}:{ai}", s.text or ""
    for p in sorted(glob.glob(os.path.join(proj, "rooms", "*.room.gmx"))):
        name = os.path.basename(p)[: -len(".room.gmx")]
        root = ET.parse(p).getroot()
        yield f"room:{name}", root.findtext("code") or ""
        for inst in root.iter("instance"):
            c = html.unescape(inst.get("code") or "")
            if c.strip():
                yield f"inst:{name}:{inst.get('name')}", c


def action_kinds(proj):
    """Non-code (drag-and-drop) actions also matter: count them."""
    kinds = collections.Counter()
    for p in glob.glob(os.path.join(proj, "objects", "*.object.gmx")):
        for act in ET.parse(p).getroot().iter("action"):
            kinds[(act.findtext("kind"), act.findtext("id"))] += 1
    return kinds


def main():
    proj = sys.argv[1]
    show = int(sys.argv[sys.argv.index("--show") + 1]) if "--show" in sys.argv else 15
    total = ok = lines = 0
    fails = []
    for where, src in sources(proj):
        total += 1
        lines += src.count("\n") + 1
        try:
            parse(src)
            ok += 1
        except (ParseError, LexError, RecursionError) as e:
            fails.append((where, str(e)))
    print(f"parsed {ok}/{total} code units ({lines} lines); {len(fails)} failures")
    for where, msg in fails[:show]:
        print(f"  {where}: {msg}")
    kinds = action_kinds(proj)
    print("action kinds (kind,id):count ->", dict(kinds.most_common(8)))


if __name__ == "__main__":
    main()
