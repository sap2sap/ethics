#!/usr/bin/env python3
import os
import sys

DEFAULTS = {
    "version": os.environ.get("ETHICS_VERSION", "0.1.0-dev"),
    "repo_url": os.environ.get("ETHICS_REPO_URL", "https://github.com/sap2sap/ethics"),
    "issues_url": os.environ.get("ETHICS_ISSUES_URL", "https://github.com/sap2sap/ethics/issues"),
    "bug_report_url": os.environ.get("ETHICS_BUG_REPORT_URL", "https://github.com/sap2sap/ethics/issues/new"),
}

FLAGS = {
    "--version": "version",
    "--repo-url": "repo_url",
    "--issues-url": "issues_url",
    "--bug-report-url": "bug_report_url",
}

CONSTANTS = (
    ("kVersion", "version"),
    ("kRepoUrl", "repo_url"),
    ("kIssuesUrl", "issues_url"),
    ("kBugReportUrl", "bug_report_url"),
)


def c_escape(value):
    out = []
    for ch in value:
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
        else:
            out.append(ch)
    return "".join(out)


def parse_args(argv):
    values = dict(DEFAULTS)
    i = 0
    while i < len(argv):
        arg = argv[i]
        if arg in FLAGS:
            if i + 1 >= len(argv):
                return None, "missing value for %s" % arg
            values[FLAGS[arg]] = argv[i + 1]
            i += 2
            continue
        return None, "unknown argument: %s" % arg
    return values, None


def main(argv):
    if len(argv) < 2:
        sys.stderr.write("usage: gen_version.py OUTPUT_HEADER [--version V] [--repo-url U] [--issues-url U] [--bug-report-url U]\n")
        return 2
    dst = argv[1]
    values, err = parse_args(argv[2:])
    if err:
        sys.stderr.write("gen_version.py: %s\n" % err)
        return 2
    lines = [
        "#pragma once",
        "",
        "namespace wm {",
        "",
    ]
    for const_name, key in CONSTANTS:
        lines.append('inline constexpr char %s[] = "%s";' % (const_name, c_escape(values[key])))
    lines.extend([
        "",
        "} // namespace wm",
        "",
    ])
    with open(dst, "w", encoding="utf-8") as out:
        out.write("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
