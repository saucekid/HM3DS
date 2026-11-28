"""GML (GameMaker 8 / Studio 1.4) lexer."""
from dataclasses import dataclass

KEYWORDS = {
    "var", "globalvar", "if", "then", "else", "while", "do", "until", "for", "repeat", "with",
    "switch", "case", "default", "break", "continue", "exit", "return", "begin", "end",
    "and", "or", "xor", "not", "div", "mod",
}

# Longest first.
PUNCT = [
    "[|", "[?", "[#", "[@",
    "<<=", ">>=",
    ":=", "+=", "-=", "*=", "/=", "|=", "&=", "^=", "%=",
    "==", "!=", "<>", "<=", ">=", "&&", "||", "^^", "<<", ">>", "++", "--",
    "{", "}", "(", ")", "[", "]", ";", ",", ".", ":", "?",
    "=", "+", "-", "*", "/", "%", "<", ">", "!", "~", "&", "|", "^",
]


@dataclass
class Tok:
    kind: str    # num, str, id, kw, op, eof
    text: str
    line: int
    value: object = None


class LexError(Exception):
    pass


def tokenize(src):
    toks, i, line, n = [], 0, 1, len(src)
    while i < n:
        c = src[i]
        if c == "\n":
            line += 1
            i += 1
            continue
        if c in " \t\r\f\v":
            i += 1
            continue
        if src.startswith("//", i):
            j = src.find("\n", i)
            i = n if j < 0 else j
            continue
        if src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            line += src.count("\n", i, j)
            i = j
            continue
        if c.isdigit() or (c == "." and i + 1 < n and src[i + 1].isdigit()):
            j = i
            while j < n and (src[j].isdigit() or src[j] == "."):
                j += 1
            text = src[i:j]
            if text.count(".") > 1:  # "1.2.3" never valid; keep first number
                text = text[: text.index(".", text.index(".") + 1)]
                j = i + len(text)
            toks.append(Tok("num", text, line, float(text)))
            i = j
            continue
        if c == "$":
            j = i + 1
            while j < n and src[j] in "0123456789abcdefABCDEF":
                j += 1
            toks.append(Tok("num", src[i:j], line, float(int(src[i + 1:j] or "0", 16))))
            i = j
            continue
        if c in "\"'":
            j = src.find(c, i + 1)
            if j < 0:
                raise LexError(f"line {line}: unterminated string")
            s = src[i + 1:j]
            toks.append(Tok("str", src[i:j + 1], line, s))
            line += s.count("\n")
            i = j + 1
            continue
        if c.isalpha() or c == "_":
            j = i
            while j < n and (src[j].isalnum() or src[j] == "_"):
                j += 1
            w = src[i:j]
            toks.append(Tok("kw" if w in KEYWORDS else "id", w, line))
            i = j
            continue
        for p in PUNCT:
            if src.startswith(p, i):
                toks.append(Tok("op", p, line))
                i += len(p)
                break
        else:
            raise LexError(f"line {line}: unexpected character {c!r}")
    toks.append(Tok("eof", "", line))
    return toks
