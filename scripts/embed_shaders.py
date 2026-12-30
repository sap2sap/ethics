#!/usr/bin/env python3
import os
import re
import sys


def c_escape(value):
    out = []
    for ch in value:
        code = ord(ch)
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        elif code < 0x20 or code == 0x7f:
            out.append("\\%03o" % code)
        else:
            out.append(ch)
    return "".join(out)


def shader_identifier(path):
    rel = path.replace("\\", "/")
    while rel.startswith("./"):
        rel = rel[2:]
    if rel.startswith("shaders/"):
        rel = rel[len("shaders/"):]
    stem, ext = os.path.splitext(rel)
    parts = [p for p in re.split(r"[^A-Za-z0-9]+", stem) if p]
    name = "k" + "".join(p[:1].upper() + p[1:] for p in parts)
    ext_name = ext.lstrip(".")
    if ext_name:
        name += ext_name[:1].upper() + ext_name[1:]
    return name


def read_shader(path):
    try:
        with open(path, "r", encoding="utf-8") as f:
            return f.read(), None
    except (OSError, UnicodeDecodeError) as exc:
        return None, "%s: cannot read shader: %s" % (path, exc)


def render_header(entries):
    lines = [
        "#pragma once",
        "",
        "#include <cstddef>",
        "",
        "namespace wm::shaders {",
        "",
    ]
    for ident, path, text in entries:
        lines.append("inline constexpr char %s[] =" % ident)
        chunks = text.splitlines(keepends=True)
        if not chunks:
            lines.append('    "";')
        else:
            for chunk in chunks:
                lines.append('    "%s"' % c_escape(chunk))
            lines[-1] += ";"
        lines.append("")
    lines.extend([
        "struct ShaderSource {",
        "    const char *name;",
        "    const char *source;",
        "    std::size_t size;",
        "};",
        "",
        "inline constexpr ShaderSource kShaderSources[] = {",
    ])
    for ident, path, _ in entries:
        lines.append(
            '    {"%s", %s, sizeof(%s) - 1},' % (c_escape(path), ident, ident)
        )
    lines.extend([
        "};",
        "",
        "inline constexpr std::size_t kShaderCount =",
        "    sizeof(kShaderSources) / sizeof(kShaderSources[0]);",
        "",
        "} // namespace wm::shaders",
        "",
    ])
    return "\n".join(lines)


def write_output(dst, content):
    parent = os.path.dirname(dst)
    if parent:
        try:
            os.makedirs(parent, exist_ok=True)
        except OSError as exc:
            return "%s: cannot create output directory: %s" % (dst, exc)
    tmp = "%s.tmp.%d" % (dst, os.getpid())
    try:
        with open(tmp, "w", encoding="utf-8") as out:
            out.write(content)
        os.replace(tmp, dst)
    except OSError as exc:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        return "%s: cannot write output: %s" % (dst, exc)
    return None


def main(argv):
    if len(argv) < 3:
        sys.stderr.write("usage: embed_shaders.py OUTPUT_HEADER SHADER [SHADER...]\n")
        return 2
    dst = argv[1]
    entries = []
    errors = []
    seen_idents = {}
    for path in argv[2:]:
        text, err = read_shader(path)
        if err:
            errors.append(err)
            continue
        ident = shader_identifier(path)
        if ident in seen_idents:
            errors.append(
                "%s: shader identifier %s collides with %s"
                % (path, ident, seen_idents[ident])
            )
            continue
        seen_idents[ident] = path
        entries.append((ident, path, text))
    if errors:
        for err in errors:
            sys.stderr.write("embed_shaders.py: %s\n" % err)
        return 1
    content = render_header(entries)
    err = write_output(dst, content)
    if err:
        sys.stderr.write("embed_shaders.py: %s\n" % err)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
