#!/usr/bin/env python3
# The ImGui layout probe (sh build.sh linux layout-probe). Two steps:
#   probe.py gen <preprocessed imgui_internal.h> <out dir>
#       writes <out dir>/probe.cpp (sizeof and offsetof of every member of the structs below, in a data section named
#       .hsmlp) and <out dir>/names.txt (what each value is), from the headers' own text, so a member a new ImGui adds
#       is covered without anyone listing it
#   probe.py cmp <names.txt> <a.bin> <b.bin>
#       prints each value that differs; exit 1 if any, or if a table is empty or shorter than a parse of the headers
#       can plausibly give (a broken parser must not pass)
# Bitfields have no offsetof; the members after them show a shifted layout, so they are covered through those.
import re, sys

STRUCTS = ["ImGuiContext", "ImGuiIO", "ImGuiStyle", "ImGuiWindow", "ImGuiPlatformIO", "ImFont", "ImFontAtlas",
           "ImDrawList", "ImDrawData"]
# fewer members than this means the parser lost track (ImGui 1.91.9 has about 2-3 times as many)
MIN_MEMBERS = {"ImGuiContext": 200, "ImGuiIO": 80, "ImGuiStyle": 30, "ImGuiWindow": 60, "ImGuiPlatformIO": 8,
               "ImFont": 12, "ImFontAtlas": 20, "ImDrawList": 12, "ImDrawData": 6}
IDENT = re.compile(r"^[A-Za-z_]\w*$")


def body_of(text, name):
    m = re.search(r"\b(?:struct|class)\s+" + name + r"\s*(?:final\s*)?(?::[^{;]*)?\{", text)
    if not m:
        sys.exit("no definition of " + name)
    i = m.end(); depth = 1; j = i
    while depth:
        c = text[j]
        depth += (c == "{") - (c == "}")
        j += 1
    return text[i:j - 1]


def members(body):
    out = []
    stmt = ""; i = 0; n = len(body)
    while i < n:
        c = body[i]
        if c in "([":
            close = ")" if c == "(" else "]"; d = 1; j = i + 1
            while d:
                d += (body[j] == c) - (body[j] == close); j += 1
            stmt += body[i:j]; i = j; continue
        if c == "{":
            d = 1; j = i + 1
            while d:
                d += (body[j] == "{") - (body[j] == "}"); j += 1
            inner = body[i + 1:j - 1]; head = stmt.strip()
            if re.fullmatch(r"(union|struct)", head):      # an anonymous union/struct: its members belong to the parent
                out += members(inner); stmt = ""; i = j
                if i < n and body[i] == ";": i += 1
                continue
            if "(" in head and "=" not in head.split("(")[0]:   # a function (or constructor) with a body
                stmt = ""; i = j; continue
            if re.match(r"(typedef|enum|struct|class|union|template|friend|using)\b", head):   # a nested type
                stmt = head + " __nested__"; i = j; continue
            stmt += " {} "; i = j; continue                 # a brace initialiser: part of the member
        if c == ";":
            decl(stmt, out); stmt = ""; i += 1; continue
        stmt += c; i += 1
    return out


def decl(stmt, out):
    s = re.sub(r"^\s*(public|private|protected)\s*:", "", stmt).strip()
    if not s or "__nested__" in s or re.match(r"(typedef|enum|using|friend|template|static|struct\s+\w+\s*$)", s): return
    m = re.search(r"\(\s*\*\s*(\w+)\s*\)\s*\(", s)          # a function pointer member
    if m: out.append(m.group(1)); return
    s = s.split("=")[0] if "=" in s else s
    s = re.sub(r"\[[^\]]*\]", "", s)                         # array sizes may hold parentheses
    if "(" in s or ":" in s: return                          # a method declaration, or a bitfield
    if "{}" in s: s = s.replace("{}", "")
    parts = re.split(r",(?![^<]*>)", s)
    for k, p in enumerate(parts):
        p = re.sub(r"\[[^\]]*\]", "", p).strip()
        t = re.findall(r"[A-Za-z_]\w*", p)
        if not t or (k == 0 and len(t) < 2): continue
        if IDENT.match(t[-1]): out.append(t[-1])


def gen(pre, outdir):
    text = open(pre).read()
    names = []; lines = ["#include \"imgui.h\"", "#include \"imgui_internal.h\"", "#include <stddef.h>",
                         "#define O(T, m) (unsigned)offsetof(T, m)",
                         "extern \"C\" const unsigned hsml_probe[] __attribute__((section(\".hsmlp\"), used)) = {",
                         "    0x4c4d5348u,"]
    for s in STRUCTS:
        ms = list(dict.fromkeys(members(body_of(text, s))))
        if len(ms) < MIN_MEMBERS[s]:
            sys.exit("%s: only %d members found (expected at least %d): the probe's parser lost track" % (s, len(ms), MIN_MEMBERS[s]))
        names.append(s + " sizeof"); lines.append("    (unsigned)sizeof(%s)," % s)
        for m in ms:
            names.append(s + "::" + m); lines.append("    O(%s, %s)," % (s, m))
    lines.append("    0x4c4d5348u,"); lines.append("};")
    open(outdir + "/probe.cpp", "w").write("\n".join(lines) + "\n")
    open(outdir + "/names.txt", "w").write("\n".join(names) + "\n")
    print("probe: %d values for %d structs" % (len(names), len(STRUCTS)))


def cmp(names, a, b):
    nm = open(names).read().split("\n")[:-1]
    MAGIC = (0x4c4d5348).to_bytes(4, "little")

    def table(path):   # the values between the two markers (a COFF section dump may carry padding or more around them)
        d = open(path, "rb").read(); i = d.find(MAGIC)
        if not nm or i < 0 or d[i + 4 + 4 * len(nm):i + 8 + 4 * len(nm)] != MAGIC:
            return None
        return d[i + 4:i + 4 + 4 * len(nm)]
    A = table(a); B = table(b)
    if A is None or B is None:
        print("layout probe: no table of %d values in %s / %s" % (len(nm), a, b)); return 1
    bad = 0
    for k, name in enumerate(nm):
        x = int.from_bytes(A[4 * k:4 * k + 4], "little"); y = int.from_bytes(B[4 * k:4 * k + 4], "little")
        if x != y:
            bad += 1
            if bad <= 12: print("  %s: %d vs %d" % (name, x, y))
    print("layout probe: %d of %d values differ" % (bad, len(nm)))
    return 1 if bad else 0


if __name__ == "__main__":
    if sys.argv[1] == "gen": gen(sys.argv[2], sys.argv[3])
    elif sys.argv[1] == "cmp": sys.exit(cmp(*sys.argv[2:5]))
    else: sys.exit("usage")
