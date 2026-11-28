"""Parser shape tests. Run: python -I -m unittest discover -s tools -p "test_*.py" (from repo root)."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from gml.parser import ParseError, parse  # noqa: E402


def first(src):
    return parse(src)["body"][0]


class ParserTests(unittest.TestCase):
    def test_equals_is_comparison_in_condition(self):
        s = first("if a = 1 b = 2")
        self.assertEqual(s["k"], "if")
        self.assertEqual(s["cond"], {"k": "binop", "op": "==", "l": {"k": "ident", "name": "a"},
                                     "r": {"k": "num", "v": 1.0}})
        self.assertEqual(s["then"]["k"], "assign")

    def test_statements_without_semicolons(self):
        b = parse("x = 1 y = 2 z += 3")["body"]
        self.assertEqual([s["k"] for s in b], ["assign"] * 3)
        self.assertEqual(b[2]["op"], "+=")

    def test_precedence(self):
        e = first("a = 1 + 2 * 3")["value"]
        self.assertEqual(e["op"], "+")
        self.assertEqual(e["r"]["op"], "*")
        e = first("a = b and c or d")["value"]
        self.assertEqual(e["op"], "||")
        self.assertEqual(e["l"]["op"], "&&")
        e = first("a = x < 3 and y > 2")["value"]
        self.assertEqual(e["op"], "&&")

    def test_word_operators(self):
        e = first("a = 7 div 2 mod 3")["value"]
        self.assertEqual(e["op"], "mod")
        self.assertEqual(e["l"]["op"], "div")
        self.assertEqual(first("a = not b")["value"], {"k": "unop", "op": "!", "e": {"k": "ident", "name": "b"}})

    def test_fields_arrays_accessors(self):
        t = first("other.x = 3")["target"]
        self.assertEqual(t, {"k": "field", "obj": {"k": "ident", "name": "other"}, "name": "x"})
        t = first("a[i, j] = 1")["target"]
        self.assertEqual(t["k"], "index")
        self.assertEqual(len(t["idx"]), 2)
        v = first("v = list[| 3]")["value"]
        self.assertEqual(v["acc"], "[|")
        t = first("global.grid.w = 1")["target"]
        self.assertEqual(t["obj"]["k"], "field")

    def test_control_flow(self):
        self.assertEqual(first("repeat (3) x += 1")["k"], "repeat")
        w = first("with objEnemy { hp -= 1; if hp <= 0 instance_destroy() }")
        self.assertEqual(w["k"], "with")
        self.assertEqual(len(w["body"]["body"]), 2)
        d = first("do { i += 1 } until i > 3")
        self.assertEqual((d["k"], d["cond"]["op"]), ("do", ">"))
        f = first("for (i = 0; i < 10; i += 1) a[i] = 0")
        self.assertEqual((f["init"]["k"], f["step"]["op"]), ("assign", "+="))
        s = first("switch (n) { case 1: case 2: x = 1 break; default: x = 0 }")
        self.assertEqual([c[0] is None for c in s["cases"]], [False, False, True])
        self.assertEqual(len(s["cases"][1][1]), 2)

    def test_begin_end_and_then(self):
        s = first("if x then begin y = 1 z = 2 end else y = 0")
        self.assertEqual(len(s["then"]["body"]), 2)
        self.assertEqual(s["else"]["k"], "assign")

    def test_var_and_incdec(self):
        v = first("var a, b = 2, c;")
        self.assertEqual([n for n, _ in v["names"]], ["a", "b", "c"])
        self.assertEqual(first("i++")["e"]["k"], "incdec")
        self.assertEqual(first("++i")["e"]["prefix"], True)

    def test_hex_and_strings(self):
        self.assertEqual(first("c = $FF00FF")["value"]["v"], float(0xFF00FF))
        self.assertEqual(first("s = 'it\"s'")["value"]["v"], 'it"s')

    def test_errors(self):
        for bad in ("x = ", "if (", "a b", "1 + 2"):
            with self.assertRaises(ParseError, msg=bad):
                parse(bad)


if __name__ == "__main__":
    unittest.main()
