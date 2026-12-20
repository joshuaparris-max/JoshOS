#!/usr/bin/env python3
"""Generate or query a compact symbol map for the Josh C sources.

The map is deliberately heuristic: it indexes file paths, quoted includes,
preprocessor macros, struct names and likely function definitions. It is a
navigation aid, not a compiler. It never writes outside the requested output.
"""
import argparse
import json
import re
import sys
import tempfile
from pathlib import Path

SCHEMA = 1
EXCLUDE_DIRS = {".git", "build", "out", "work", "dist", "node_modules", ".github"}
COMMENT_RE = re.compile(r"//[^\n]*|/\*.*?\*/", re.DOTALL)
INCLUDE_RE = re.compile(r'^\s*#include\s+"([^"]+)"', re.MULTILINE)
MACRO_RE = re.compile(r"^\s*#define\s+([A-Za-z_]\w*)", re.MULTILINE)
NAMED_STRUCT_RE = re.compile(r"\bstruct\s+([A-Za-z_]\w*)\s*\{")
TYPEDEF_STRUCT_RE = re.compile(
    r"\btypedef\s+struct(?:\s+[A-Za-z_]\w*)?\s*\{(?:[^{}]|\{[^{}]*\})*\}\s*([A-Za-z_]\w*)\s*;",
    re.DOTALL,
)
FUNCTION_RE = re.compile(
    r"^(?!typedef\b)(?:static\s+)?(?:inline\s+)?[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\([^;{}]*\)\s*\{",
    re.MULTILINE | re.DOTALL,
)
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "do", "else"}


def strip_comments(text):
    return COMMENT_RE.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)


def line_of(text, offset):
    return text.count("\n", 0, offset) + 1


def named_entries(patterns, clean):
    found = {}
    for pattern in patterns:
        for match in pattern.finditer(clean):
            found.setdefault(match.group(1), line_of(clean, match.start(1)))
    return [{"name": name, "line": found[name]}
            for name in sorted(found, key=lambda n: (found[n], n))]


def symbols_for(text):
    clean = strip_comments(text)
    includes = sorted(set(INCLUDE_RE.findall(clean)))
    macros = named_entries([MACRO_RE], clean)
    structs = named_entries([NAMED_STRUCT_RE, TYPEDEF_STRUCT_RE], clean)
    functions = []
    for match in FUNCTION_RE.finditer(clean):
        name = match.group(1)
        if name in KEYWORDS:
            continue
        functions.append({"name": name, "line": line_of(clean, match.start(1))})
    deduped = {(item["name"], item["line"]): item for item in functions}
    return {
        "includes": includes,
        "macros": macros,
        "structs": structs,
        "functions": [deduped[key] for key in sorted(deduped, key=lambda k: (k[1], k[0]))],
    }


def build_map(root):
    root = Path(root).resolve()
    files = []
    for path in sorted(root.rglob("*")):
        if not path.is_file() or path.suffix not in {".c", ".h"}:
            continue
        if any(part in EXCLUDE_DIRS for part in path.relative_to(root).parts):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        entry = {"path": str(path.relative_to(root)), "lines": text.count("\n") + 1}
        entry.update(symbols_for(text))
        files.append(entry)
    return {"schema": SCHEMA, "files": files}


def query(map_data, term):
    term = term.lower()
    rows = []
    for entry in map_data["files"]:
        for kind, values in (
            ("function", entry["functions"]),
            ("struct", entry["structs"]),
            ("macro", entry["macros"]),
        ):
            for value in values:
                if isinstance(value, dict):
                    name, line = value["name"], value["line"]
                else:
                    name, line = value, None
                if term in name.lower():
                    rows.append((entry["path"], line or 0, kind, name))
    for path, line, kind, name in sorted(rows):
        print(f"{path}:{line} {kind} {name}")


def self_test():
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "src").mkdir()
        (root / "src/example.c").write_text(
            '#include "example.h"\n'
            "#define FOO 1\n"
            "typedef struct { int x; } Thing;\n"
            "struct Named { int y; };\n"
            "static int add(int a, int b) {\n"
            "    return a + b;\n"
            "}\n"
            "int (*callback)(int);\n",
            encoding="utf-8",
        )
        data = build_map(root)
        assert data["schema"] == SCHEMA
        assert data["files"][0]["path"] == "src/example.c"
        assert "example.h" in data["files"][0]["includes"]
        assert [m["name"] for m in data["files"][0]["macros"]] == ["FOO"]
        assert {"Thing", "Named"} <= {s["name"] for s in data["files"][0]["structs"]}
        assert [f["name"] for f in data["files"][0]["functions"]] == ["add"]
    print("repo map self-test passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", default=".", help="repository root to scan")
    parser.add_argument("--out", help="write JSON map to this path")
    parser.add_argument("--query", help="print matching functions, structs or macros")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return
    data = build_map(args.root)
    if args.query:
        query(data, args.query)
        return
    text = json.dumps(data, indent=2) + "\n"
    if args.out:
        Path(args.out).write_text(text, encoding="utf-8")
        print(f"wrote {args.out} ({len(data['files'])} files)")
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
