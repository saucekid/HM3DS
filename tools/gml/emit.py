"""GML AST -> C++ emitter for the HM3DS GameMaker-compatibility runtime (src/gm/).

Every code unit (script or object event) becomes one C++ function:
    gm::Value s_<script>(gm::Inst* self, gm::Inst* other, gm::Args args)
    void      e_<object>_<event>(gm::Inst* self, gm::Inst* other)
Values are gm::Value; instance/global variables are addressed by numeric ids (V_<name>);
builtins are called as gm::f_<name>(self, other, {args...}).
"""
from .constants import BUILTIN_GLOBAL, BUILTIN_INSTANCE, CONSTANTS, GLOBAL_ARRAYS


class EmitError(Exception):
    pass


# Builtin instance variables stored as plain fields in gm::Inst. Reads on `self` become direct
# field reads; writes are direct only where GM has no side effects (speed/direction/hspeed/vspeed
# keep the generic path because they update each other).
FAST_READ = {
    "x": "x", "y": "y", "xprevious": "xprevious", "yprevious": "yprevious", "xstart": "xstart",
    "ystart": "ystart", "hspeed": "hspeed", "vspeed": "vspeed", "speed": "speed", "direction": "direction",
    "friction": "friction", "gravity": "gravity", "gravity_direction": "gravity_direction",
    "image_index": "image_index", "image_speed": "image_speed", "image_xscale": "image_xscale",
    "image_yscale": "image_yscale", "image_angle": "image_angle", "image_alpha": "image_alpha",
    "image_blend": "image_blend", "depth": "depth",
}
FAST_READ_INT = {"sprite_index": "sprite_index", "mask_index": "mask_index", "object_index": "object", "id": "id"}
FAST_READ_BOOL = {"visible": "visible", "solid": "solid", "persistent": "persistent"}
FAST_WRITE = {k: v for k, v in FAST_READ.items() if k not in ("hspeed", "vspeed", "speed", "direction")}
FAST_WRITE_INT = {"sprite_index": "sprite_index", "mask_index": "mask_index"}
FAST_WRITE_BOOL = FAST_READ_BOOL


PROMPT_WORDS = ("space", "shift", "enter", "esc", "mouse", "click", "lmb", "rmb", "mmb", "wasd")


def cstr(s):
    out = ['"']
    for ch in s:
        o = ord(ch)
        if ch in '"\\':
            out.append("\\" + ch)
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        elif o < 32 or o > 126:
            out.append(f'\\{o & 0xFF:03o}' if o < 256 else "?")
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def num(v):
    if v == int(v) and abs(v) < 1e15:
        return f"{int(v)}.0"
    return repr(float(v))


class Program:
    """Project-wide symbol tables shared by all code units."""

    def __init__(self, resources, scripts, implemented, globalvars=()):
        self.resources = resources          # name -> (kind, index)
        self.scripts = set(scripts)
        self.implemented = set(implemented)  # builtin functions provided by the runtime
        self.globalvars = set(globalvars)
        self.var_ids = {}
        for n in BUILTIN_INSTANCE + BUILTIN_GLOBAL:
            self.var_id(n)
        self.n_builtin = len(self.var_ids)
        self.called_builtins = {}           # name -> call count (for stubs/coverage)

    def var_id(self, name):
        if name not in self.var_ids:
            self.var_ids[name] = len(self.var_ids)
        return f"V_{name}"


class Unit:
    """Emits one code unit."""

    def __init__(self, prog, kind):
        self.prog = prog
        self.kind = kind          # "script" or "event"
        self.locals = set()
        self.lines = []
        self.ind = 1
        self.tmp = 0

    # ---------------------------------------------------------------- helpers
    def w(self, s):
        self.lines.append("    " * self.ind + s)

    def fresh(self, base):
        self.tmp += 1
        return f"_{base}{self.tmp}"

    def collect_locals(self, node):
        if isinstance(node, dict):
            if node.get("k") == "var":
                for n, _ in node["names"]:
                    self.locals.add(n)
            if node.get("k") == "globalvar":
                for n, _ in node["names"]:
                    self.prog.globalvars.add(n)
            for v in node.values():
                self.collect_locals(v)
        elif isinstance(node, (list, tuple)):
            for v in node:
                self.collect_locals(v)

    # ---------------------------------------------------------------- lvalues
    def lvalue(self, t):
        """Returns (getter_expr, setter_fn) where setter_fn(value_expr) -> statement string."""
        k = t["k"]
        if k == "ident":
            n = t["name"]
            if n in self.locals:
                return f"l_{n}", lambda v: f"l_{n} = {v};"
            m = self.arg_index(n)
            if m is not None:
                return (f"gm::arg(args, {m})", lambda v: f"/* write to argument{m} ignored */ (void)({v});")
            if n in self.prog.globalvars or n in BUILTIN_GLOBAL:
                vid = self.prog.var_id(n)
                return f"gm::getv(gm::G, {vid})", lambda v: f"gm::setv(gm::G, {vid}, {v});"
            vid = self.prog.var_id(n)
            getter = self.fast_read("self", n) or f"gm::getv(self, {vid})"
            if n in FAST_WRITE:
                return getter, lambda v: f"self->{FAST_WRITE[n]} = ({v}).num();"
            if n in FAST_WRITE_INT:
                return getter, lambda v: f"self->{FAST_WRITE_INT[n]} = ({v}).inum();"
            if n in FAST_WRITE_BOOL:
                return getter, lambda v: f"self->{FAST_WRITE_BOOL[n]} = gm::truthy({v});"
            return getter, lambda v: f"gm::setv(self, {vid}, {v});"
        if k == "field":
            vid = self.prog.var_id(t["name"])
            o = t["obj"]
            if o["k"] == "ident" and o["name"] in ("self", "other", "global"):
                who = {"self": "self", "other": "other", "global": "gm::G"}[o["name"]]
                return f"gm::getv({who}, {vid})", lambda v: f"gm::setv({who}, {vid}, {v});"
            oe = self.expr(o)
            return (f"gm::field_get(self, other, {oe}, {vid})",
                    lambda v: f"gm::field_set(self, other, {oe}, {vid}, {v});")
        if k == "index":
            acc = t["acc"]
            idx = [self.expr(i) for i in t["idx"]]
            if acc in ("[|", "[?", "[#"):
                fn = {"[|": "list", "[?": "map", "[#": "grid"}[acc]
                tgt = self.expr(t["target"])
                ia = ", ".join(idx)
                return (f"gm::ds_{fn}_acc_get({tgt}, {ia})",
                        lambda v: f"gm::ds_{fn}_acc_set({tgt}, {ia}, {v});")
            i0 = idx[0]
            i1 = idx[1] if len(idx) > 1 else "gm::Value::undef()"
            base = t["target"]
            if base["k"] == "ident" and base["name"] in self.locals:
                ref = f"l_{base['name']}"
                return (f"gm::aget({ref}, {i0}, {i1})", lambda v: f"gm::aset({ref}, {i0}, {i1}, {v});")
            if base["k"] == "ident" and base["name"] == "argument":
                return f"gm::arg(args, ({i0}).inum())", lambda v: f"(void)({v});"
            # instance / global / field arrays go through the variable layer with an index
            if base["k"] == "ident":
                n = base["name"]
                vid = self.prog.var_id(n)
                who = "gm::G" if (n in self.prog.globalvars or n in GLOBAL_ARRAYS or n in BUILTIN_GLOBAL) else "self"
                return (f"gm::getvi({who}, {vid}, {i0}, {i1})",
                        lambda v: f"gm::setvi({who}, {vid}, {i0}, {i1}, {v});")
            if base["k"] == "field":
                vid = self.prog.var_id(base["name"])
                oe = self.expr(base["obj"]) if not (base["obj"]["k"] == "ident" and base["obj"]["name"] in ("self", "other", "global")) else None
                if oe is None:
                    who = {"self": "self", "other": "other", "global": "gm::G"}[base["obj"]["name"]]
                    return (f"gm::getvi({who}, {vid}, {i0}, {i1})",
                            lambda v: f"gm::setvi({who}, {vid}, {i0}, {i1}, {v});")
                return (f"gm::field_geti(self, other, {oe}, {vid}, {i0}, {i1})",
                        lambda v: f"gm::field_seti(self, other, {oe}, {vid}, {i0}, {i1}, {v});")
            raise EmitError(f"unsupported array base {base['k']}")
        raise EmitError(f"not assignable: {k}")

    def fast_read(self, who, n):
        """Direct field read of a plain builtin on an instance known to be non-null (self)."""
        if n in FAST_READ:
            return f"gm::Value({who}->{FAST_READ[n]})"
        if n in FAST_READ_INT:
            return f"gm::Value((double){who}->{FAST_READ_INT[n]})"
        if n in FAST_READ_BOOL:
            return f"gm::Value({who}->{FAST_READ_BOOL[n]})"
        return None

    @staticmethod
    def arg_index(n):
        if n.startswith("argument") and n[8:].isdigit():
            return int(n[8:])
        return None

    # ---------------------------------------------------------------- expressions
    def expr(self, e):
        k = e["k"]
        if k == "num":
            return f"gm::Value({num(e['v'])})"
        if k == "str":
            lit = f"gm::Value({cstr(e['v'])})"
            # Key/mouse wording is translated to the bound 3DS buttons where the string is made, so
            # titles the game draws letter by letter (string_copy per character) show 3DS buttons too.
            low = e["v"].lower()
            if any(w in low for w in PROMPT_WORDS):
                return f"gm::prompt({lit})"
            return lit
        if k == "ident":
            n = e["name"]
            if n in self.locals:
                return f"l_{n}"
            if n == "argument_count":
                return "gm::Value((double)args.size())"
            if self.arg_index(n) is not None:
                return f"gm::arg(args, {self.arg_index(n)})"
            if n in CONSTANTS:
                return f"gm::Value({num(CONSTANTS[n])})"
            if n in self.prog.resources:
                return f"gm::Value({num(self.prog.resources[n][1])})"
            if n in self.prog.globalvars or n in BUILTIN_GLOBAL:
                return f"gm::getv(gm::G, {self.prog.var_id(n)})"
            return self.fast_read("self", n) or f"gm::getv(self, {self.prog.var_id(n)})"
        if k in ("field", "index"):
            return self.lvalue(e)[0]
        if k == "call":
            return self.call(e)
        if k == "unop":
            op = {"-": "gm::neg", "+": "gm::pos", "!": "gm::lnot", "~": "gm::bnot"}[e["op"]]
            return f"{op}({self.expr(e['e'])})"
        if k == "binop":
            op = e["op"]
            l, r = self.expr(e["l"]), self.expr(e["r"])
            if op == "&&":
                return f"gm::Value(gm::truthy({l}) && gm::truthy({r}) ? 1.0 : 0.0)"
            if op == "||":
                return f"gm::Value(gm::truthy({l}) || gm::truthy({r}) ? 1.0 : 0.0)"
            fn = {"^^": "lxor", "==": "eq", "!=": "ne", "<": "lt", "<=": "le", ">": "gt", ">=": "ge",
                  "|": "bor", "^": "bxor", "&": "band", "<<": "shl", ">>": "shr", "+": "add", "-": "sub",
                  "*": "mul", "/": "div", "div": "idiv", "mod": "mod"}[op]
            return f"gm::{fn}({l}, {r})"
        if k == "ternary":
            return f"(gm::truthy({self.expr(e['c'])}) ? {self.expr(e['a'])} : {self.expr(e['b'])})"
        if k == "incdec":
            get, setf = self.lvalue(e["target"])
            fn = "add" if e["op"] == "++" else "sub"
            t = self.fresh("t")
            if e["prefix"]:
                return f"([&]{{ gm::Value {t} = gm::{fn}({get}, gm::Value(1.0)); {setf(t)} return {t}; }}())"
            return f"([&]{{ gm::Value {t} = {get}; {setf(f'gm::{fn}({t}, gm::Value(1.0))')} return {t}; }}())"
        raise EmitError(f"unknown expression {k}")

    def call(self, e):
        n = e["name"]
        args = ", ".join(self.expr(a) for a in e["args"])
        if n in self.prog.scripts:
            return f"s_{n}(self, other, {{{args}}})"
        self.prog.called_builtins[n] = self.prog.called_builtins.get(n, 0) + 1
        return f"gm::f_{n}(self, other, {{{args}}})"

    # ---------------------------------------------------------------- statements
    def stmt(self, s):
        k = s["k"]
        if k == "block":
            self.w("{")
            self.ind += 1
            for b in s["body"]:
                self.stmt(b)
            self.ind -= 1
            self.w("}")
        elif k == "var":
            for n, init in s["names"]:
                if init is not None:
                    self.w(f"l_{n} = {self.expr(init)};")
        elif k == "globalvar":
            pass
        elif k == "expr":
            e = s["e"]
            if e["k"] == "incdec":  # statement form: plain compound assignment
                get, setf = self.lvalue(e["target"])
                fn = "add" if e["op"] == "++" else "sub"
                self.w(setf(f"gm::{fn}({get}, gm::Value(1.0))"))
            else:
                self.w(f"(void){self.expr(e)};")
        elif k == "assign":
            get, setf = self.lvalue(s["target"])
            v = self.expr(s["value"])
            op = s["op"]
            if op != "=":
                fn = {"+=": "add", "-=": "sub", "*=": "mul", "/=": "div", "|=": "bor", "&=": "band",
                      "^=": "bxor", "%=": "mod", "<<=": "shl", ">>=": "shr"}[op]
                v = f"gm::{fn}({get}, {v})"
            self.w(setf(v))
        elif k == "if":
            self.w(f"if (gm::truthy({self.expr(s['cond'])}))")
            self.sub(s["then"])
            if s["else"] is not None:
                self.w("else")
                self.sub(s["else"])
        elif k == "while":
            self.w(f"while (gm::truthy({self.expr(s['cond'])}))")
            self.guarded(s["body"])
        elif k == "do":
            self.w("do")
            self.guarded(s["body"])
            self.w(f"while (!gm::truthy({self.expr(s['cond'])}));")
        elif k == "for":
            self.w("{")
            self.ind += 1
            if s["init"]:
                self.stmt(s["init"])
            cond = f"gm::truthy({self.expr(s['cond'])})" if s["cond"] else "true"
            # GML for-step runs after continue as well: emit the step in the for header via a lambda.
            if s["step"]:
                saved, self.lines = self.lines, []
                ind = self.ind
                self.ind = 0
                self.stmt(s["step"])
                step = " ".join(l.strip() for l in self.lines)
                self.lines, self.ind = saved, ind
                self.w(f"for (; {cond}; [&]{{ {step} }}())")
            else:
                self.w(f"for (; {cond};)")
            self.guarded(s["body"])
            self.ind -= 1
            self.w("}")
        elif k == "repeat":
            r = self.fresh("r")
            self.w(f"for (long {r} = gm::repeat_count({self.expr(s['count'])}); {r} > 0; --{r})")
            self.sub(s["body"])
        elif k == "with":
            lst, it, prev = self.fresh("w"), self.fresh("wi"), self.fresh("wo")
            self.w("{")
            self.ind += 1
            self.w(f"gm::WithList {lst} = gm::with_targets(self, other, {self.expr(s['target'])});")
            self.w(f"gm::Inst* {prev} = self;")
            self.w(f"for (gm::Inst* {it} : {lst}) {{")
            self.ind += 1
            self.w(f"if (!gm::alive({it})) continue;")
            self.w(f"gm::Inst* self = {it}; gm::Inst* other = {prev}; (void)self; (void)other;")
            self.sub(s["body"])
            self.ind -= 1
            self.w("}")
            self.ind -= 1
            self.w("}")
        elif k == "switch":
            sv, ci = self.fresh("sw"), self.fresh("sc")
            self.w("{")
            self.ind += 1
            self.w(f"gm::Value {sv} = {self.expr(s['e'])};")
            self.w(f"int {ci} = -1;")
            first = True
            default = None
            for i, (val, _) in enumerate(s["cases"]):
                if val is None:
                    default = i
                    continue
                self.w(f"{'' if first else 'else '}if (gm::truthy(gm::eq({sv}, {self.expr(val)}))) {ci} = {i};")
                first = False
            if default is not None:
                self.w(f"{'' if first else 'else '}{ci} = {default};" if not first else f"{ci} = {default};")
            self.w(f"switch ({ci}) {{")
            for i, (_, body) in enumerate(s["cases"]):
                self.w(f"case {i}:")
                self.ind += 1
                for b in body:
                    self.stmt(b)
                self.ind -= 1
            self.w("default: break;")
            self.w("}")
            self.ind -= 1
            self.w("}")
        elif k == "break":
            self.w("break;")
        elif k == "continue":
            self.w("continue;")
        elif k == "exit":
            self.w("return gm::Value();" if self.kind == "script" else "return;")
        elif k == "return":
            if self.kind == "script":
                self.w(f"return {self.expr(s['e'])};" if s["e"] else "return gm::Value();")
            else:
                if s["e"]:
                    self.w(f"(void){self.expr(s['e'])};")
                self.w("return;")
        else:
            raise EmitError(f"unknown statement {k}")

    def guarded(self, s):
        """Loop body with a runaway-loop guard (see gm::loop_guard)."""
        self.w("{")
        self.ind += 1
        self.w("gm::loop_guard();")
        self.stmt(s)
        self.ind -= 1
        self.w("}")

    def sub(self, s):
        if s["k"] == "block":
            self.stmt(s)
        else:
            self.w("{")
            self.ind += 1
            self.stmt(s)
            self.ind -= 1
            self.w("}")

    # ---------------------------------------------------------------- unit
    def function(self, ast, signature, origin):
        self.collect_locals(ast)
        body_start = len(self.lines)
        for st in ast["body"]:
            self.stmt(st)
        body = self.lines[body_start:]
        head = [f"// {origin}", signature + " {", "    (void)self; (void)other;"]
        if self.kind == "script":
            head.append("    (void)args;")
        for n in sorted(self.locals):
            head.append(f"    gm::Value l_{n};")
        tail = ["    return gm::Value();"] if self.kind == "script" else []
        return "\n".join(head + body + tail + ["}", ""])
