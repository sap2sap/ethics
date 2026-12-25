#!/usr/bin/env python3
import re
import sys

DEFINE_RE = re.compile(r"^\s*#\s*define\s+(MOD_[A-Za-z0-9_]+)\s+([01])\s*(?://.*|/\*.*\*/)?\s*$")


def strip_comments(line, in_block):
    out = []
    i = 0
    n = len(line)
    quote = None
    while i < n:
        if in_block:
            end = line.find("*/", i)
            if end == -1:
                break
            in_block = False
            i = end + 2
            out.append(" ")
            continue
        c = line[i]
        if quote:
            out.append(c)
            if c == "\\" and i + 1 < n:
                out.append(line[i + 1])
                i += 2
                continue
            if c == quote:
                quote = None
            i += 1
            continue
        if c in ("'", '"'):
            quote = c
            out.append(c)
            i += 1
            continue
        if c == "/" and i + 1 < n and line[i + 1] == "*":
            in_block = True
            i += 2
            out.append(" ")
            continue
        if c == "/" and i + 1 < n and line[i + 1] == "/":
            break
        out.append(c)
        i += 1
    return "".join(out), in_block


def parse(path):
    entries = []
    in_block = False
    with open(path, "r", encoding="utf-8") as f:
        for lineno, raw in enumerate(f, 1):
            line, in_block = strip_comments(raw.rstrip("\n"), in_block)
            stripped = line.strip()
            if not stripped or stripped.startswith("#") and not re.match(r"^\s*#\s*define\b", line):
                continue
            m = DEFINE_RE.match(line)
            if m:
                entries.append((m.group(1), m.group(2)))
                continue
            if re.match(r"^\s*#\s*define\s+MOD_", line):
                sys.stderr.write("%s:%d: invalid MOD_ define\n" % (path, lineno))
                sys.exit(1)
    return entries


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: gen_modules_mk.py INPUT_HEADER OUTPUT_MK\n")
        return 2
    src, dst = argv[1], argv[2]
    entries = parse(src)
    with open(dst, "w", encoding="utf-8") as out:
        for name, value in entries:
            out.write("%s := %s\n" % (name, value))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
