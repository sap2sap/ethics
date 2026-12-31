#!/usr/bin/env python3
import re
import sys

KNOWN_MODULES = (
    "MOD_LAYOUT_DWINDLE",
    "MOD_LAYOUT_CANVAS",
    "MOD_LAYOUT_MONOCLE",
    "MOD_ANIMATIONS",
    "MOD_ROUNDING",
    "MOD_GRADIENT_BORDER",
    "MOD_SHADOWS",
    "MOD_BLUR",
    "MOD_IPC",
    "MOD_XWAYLAND",
)

DEFINE_RE = re.compile(r"^\s*#\s*define\s+(MOD_[A-Za-z0-9_]+)(?:\s+(.*?))?\s*$")
DEFINE_PREFIX_RE = re.compile(r"^\s*#\s*define\s+MOD_")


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
    errors = []
    entries = {}
    lines_seen = {}
    in_block = False
    try:
        f = open(path, "r", encoding="utf-8")
    except OSError as exc:
        return [], ["%s:1: cannot read input: %s" % (path, exc)]
    with f:
        for lineno, raw in enumerate(f, 1):
            line, in_block = strip_comments(raw.rstrip("\n"), in_block)
            stripped = line.strip()
            if not stripped:
                continue
            m = DEFINE_RE.match(line)
            if m:
                name = m.group(1)
                value = (m.group(2) or "").strip()
                if name not in KNOWN_MODULES:
                    errors.append("%s:%d: unknown module macro %s" % (path, lineno, name))
                    continue
                if name in lines_seen:
                    errors.append(
                        "%s:%d: duplicate definition of %s (first defined at line %d)"
                        % (path, lineno, name, lines_seen[name])
                    )
                    continue
                lines_seen[name] = lineno
                if value not in ("0", "1"):
                    errors.append(
                        "%s:%d: invalid value for %s: expected 0 or 1, got '%s'"
                        % (path, lineno, name, value)
                    )
                    continue
                entries[name] = value
                continue
            if DEFINE_PREFIX_RE.match(line):
                errors.append("%s:%d: malformed MOD_ define" % (path, lineno))
    if in_block:
        errors.append("%s:%d: unterminated block comment" % (path, 1))
    for name in KNOWN_MODULES:
        if name not in lines_seen:
            errors.append("%s:1: missing macro %s" % (path, name))
    return entries, errors


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: gen_modules_mk.py INPUT_HEADER OUTPUT_MK\n")
        return 2
    src, dst = argv[1], argv[2]
    entries, errors = parse(src)
    if errors:
        for err in errors:
            sys.stderr.write(err + "\n")
        return 1
    with open(dst, "w", encoding="utf-8") as out:
        for name in KNOWN_MODULES:
            out.write("%s := %s\n" % (name, entries[name]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
