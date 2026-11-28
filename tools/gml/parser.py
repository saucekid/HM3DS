"""GML parser -> AST of plain tuples/dicts.

Node shapes (dict with "k" = kind):
  Statements: block{body}, var{names:[(name, expr|None)]}, globalvar{names}, expr{e},
    assign{op, target, value}, if{cond, then, else}, while{cond, body}, do{body, cond},
    for{init, cond, step, body}, repeat{count, body}, with{target, body},
    switch{e, cases:[(expr|None, [stmts])]}, break, continue, exit, return{e}
  Expressions: num{v}, str{v}, ident{name}, call{name, args}, field{obj, name},
    index{target, idx:[e], acc:'['|'[|'|'[?'|'[#'|'[@'}, unop{op, e}, binop{op, l, r},
    incdec{op, prefix, target}, ternary{c, a, b}
"""
from .lexer import Tok, tokenize


class ParseError(Exception):
    pass


BINARY = {  # op -> (precedence, normalised op)
    "||": (1, "||"), "or": (1, "||"),
    "^^": (2, "^^"), "xor": (2, "^^"),
    "&&": (3, "&&"), "and": (3, "&&"),
    "==": (4, "=="), "=": (4, "=="), "!=": (4, "!="), "<>": (4, "!="),
    "<": (5, "<"), "<=": (5, "<="), ">": (5, ">"), ">=": (5, ">="),
    "|": (6, "|"), "^": (7, "^"), "&": (8, "&"),
    "<<": (9, "<<"), ">>": (9, ">>"),
    "+": (10, "+"), "-": (10, "-"),
    "*": (11, "*"), "/": (11, "/"), "div": (11, "div"), "mod": (11, "mod"), "%": (11, "mod"),
}
ASSIGN = {"=", ":=", "+=", "-=", "*=", "/=", "|=", "&=", "^=", "%=", "<<=", ">>="}
ACCESSORS = {"[", "[|", "[?", "[#", "[@"}


class Parser:
    def __init__(self, src):
        self.t = tokenize(src)
        self.i = 0

    # ---- token helpers ----
    @property
    def tok(self):
        return self.t[self.i]

    def peek(self, k=1):
        return self.t[min(self.i + k, len(self.t) - 1)]

    def at(self, text, kind=None):
        tk = self.tok
        return tk.text == text and (kind is None or tk.kind == kind) and tk.kind in ("op", "kw")

    def eat(self, text):
        if self.at(text):
            self.i += 1
            return True
        return False

    def expect(self, text):
        if not self.eat(text):
            raise ParseError(f"line {self.tok.line}: expected {text!r}, got {self.tok.text!r}")

    def skip_semis(self):
        while self.eat(";"):
            pass

    # ---- program ----
    def program(self):
        body = []
        self.skip_semis()
        while self.tok.kind != "eof":
            body.append(self.statement())
            self.skip_semis()
        return {"k": "block", "body": body}

    def block_or_stmt(self):
        st = self.statement()
        self.eat(";")
        return st

    def statement(self):
        tk = self.tok
        if tk.kind == "op" and tk.text == "{" or tk.kind == "kw" and tk.text == "begin":
            close = "}" if tk.text == "{" else "end"
            self.i += 1
            body = []
            self.skip_semis()
            while not (self.at(close) or self.at("}") or self.at("end")):
                if self.tok.kind == "eof":
                    raise ParseError(f"line {tk.line}: unclosed block")
                body.append(self.statement())
                self.skip_semis()
            self.i += 1
            return {"k": "block", "body": body}
        if tk.kind == "kw":
            w = tk.text
            if w in ("var", "globalvar"):
                self.i += 1
                names = []
                while True:
                    if self.tok.kind != "id":
                        raise ParseError(f"line {self.tok.line}: expected name after {w}")
                    name = self.tok.text
                    self.i += 1
                    init = None
                    if self.at("=") or self.at(":="):
                        self.i += 1
                        init = self.expr()
                    names.append((name, init))
                    if not self.eat(","):
                        break
                return {"k": w, "names": names}
            if w == "if":
                self.i += 1
                cond = self.expr()
                self.eat("then")
                then = self.block_or_stmt()
                self.skip_semis()
                els = self.block_or_stmt() if self.eat("else") else None
                return {"k": "if", "cond": cond, "then": then, "else": els}
            if w == "while":
                self.i += 1
                cond = self.expr()
                self.eat("do")
                return {"k": "while", "cond": cond, "body": self.block_or_stmt()}
            if w == "do":
                self.i += 1
                body = self.block_or_stmt()
                self.skip_semis()
                self.expect("until")
                return {"k": "do", "body": body, "cond": self.expr()}
            if w == "for":
                self.i += 1
                self.expect("(")
                init = None if self.at(";") else self.statement()
                self.expect(";")
                cond = None if self.at(";") else self.expr()
                self.expect(";")
                step = None if self.at(")") else self.statement()
                self.expect(")")
                return {"k": "for", "init": init, "cond": cond, "step": step, "body": self.block_or_stmt()}
            if w == "repeat":
                self.i += 1
                count = self.expr()
                return {"k": "repeat", "count": count, "body": self.block_or_stmt()}
            if w == "with":
                self.i += 1
                target = self.expr()
                self.eat("do")
                return {"k": "with", "target": target, "body": self.block_or_stmt()}
            if w == "switch":
                self.i += 1
                e = self.expr()
                if not (self.eat("{") or self.eat("begin")):
                    raise ParseError(f"line {self.tok.line}: expected switch body")
                cases = []
                self.skip_semis()
                while not (self.eat("}") or self.eat("end")):
                    if self.eat("case"):
                        val = self.expr()
                        self.expect(":")
                        cases.append((val, []))
                    elif self.eat("default"):
                        self.expect(":")
                        cases.append((None, []))
                    else:
                        if not cases:
                            raise ParseError(f"line {self.tok.line}: statement before first case")
                        cases[-1][1].append(self.statement())
                    self.skip_semis()
                return {"k": "switch", "e": e, "cases": cases}
            if w in ("break", "continue", "exit"):
                self.i += 1
                return {"k": w}
            if w == "return":
                self.i += 1
                if self.at(";") or self.at("}") or self.tok.kind == "eof":
                    return {"k": "return", "e": None}
                return {"k": "return", "e": self.expr()}
        # expression statement or assignment
        target = self.expr(stmt=True)
        if self.tok.kind == "op" and self.tok.text in ASSIGN:
            op = self.tok.text
            self.i += 1
            value = self.expr()
            return {"k": "assign", "op": "=" if op == ":=" else op, "target": target, "value": value}
        if target["k"] in ("call", "incdec"):
            return {"k": "expr", "e": target}
        raise ParseError(f"line {self.tok.line}: expression is not a statement")

    # ---- expressions ----
    def expr(self, stmt=False, minprec=1):
        left = self.unary(stmt)
        while True:
            tk = self.tok
            if tk.kind not in ("op", "kw") or tk.text not in BINARY:
                break
            # At statement level a bare '=' is an assignment, not comparison.
            if stmt and tk.text == "=":
                break
            prec, op = BINARY[tk.text]
            if prec < minprec:
                break
            self.i += 1
            right = self.expr(False, prec + 1)
            left = {"k": "binop", "op": op, "l": left, "r": right}
        if minprec == 1 and self.at("?"):
            self.i += 1
            a = self.expr()
            self.expect(":")
            b = self.expr()
            left = {"k": "ternary", "c": left, "a": a, "b": b}
        return left

    def unary(self, stmt=False):
        tk = self.tok
        if tk.kind in ("op", "kw") and tk.text in ("-", "+", "!", "~", "not"):
            self.i += 1
            op = {"not": "!"}.get(tk.text, tk.text)
            return {"k": "unop", "op": op, "e": self.unary()}
        if tk.kind == "op" and tk.text in ("++", "--"):
            self.i += 1
            return {"k": "incdec", "op": tk.text, "prefix": True, "target": self.postfix(self.primary())}
        e = self.postfix(self.primary())
        if self.tok.kind == "op" and self.tok.text in ("++", "--"):
            op = self.tok.text
            self.i += 1
            e = {"k": "incdec", "op": op, "prefix": False, "target": e}
        return e

    def primary(self):
        tk = self.tok
        if tk.kind == "num":
            self.i += 1
            return {"k": "num", "v": tk.value}
        if tk.kind == "str":
            self.i += 1
            return {"k": "str", "v": tk.value}
        if tk.kind == "op" and tk.text == "(":
            self.i += 1
            e = self.expr()
            self.expect(")")
            return e
        if tk.kind == "id":
            self.i += 1
            if self.at("("):
                self.i += 1
                args = []
                if not self.eat(")"):
                    while True:
                        args.append(self.expr())
                        if self.eat(")"):
                            break
                        self.expect(",")
                return {"k": "call", "name": tk.text, "args": args}
            return {"k": "ident", "name": tk.text}
        raise ParseError(f"line {tk.line}: unexpected {tk.text!r}")

    def postfix(self, e):
        while True:
            tk = self.tok
            if tk.kind == "op" and tk.text in ACCESSORS:
                self.i += 1
                idx = [self.expr()]
                while self.eat(","):
                    idx.append(self.expr())
                self.expect("]")
                e = {"k": "index", "target": e, "idx": idx, "acc": tk.text}
            elif tk.kind == "op" and tk.text == "." and self.peek().kind == "id":
                self.i += 1
                name = self.tok.text
                self.i += 1
                e = {"k": "field", "obj": e, "name": name}
            else:
                return e


def parse(src):
    return Parser(src).program()
