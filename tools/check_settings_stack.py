#!/usr/bin/env python3
"""T228: refuse a qmx_settings_t on a task stack (4376 bytes, 2026-12-13).

Use SETTINGS_ON_HEAP(name) (storage/settings.h). A `static` buffer or a struct
member is not on the stack and is accepted.
"""
import pathlib
import re
import sys

MAIN = pathlib.Path(__file__).resolve().parent.parent / "main"
TOKENS = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
DECL = re.compile(r"\bqmx_settings_t[ \t]+\w+[ \t]*(?:\[[^\]]*\][ \t]*)?[;=,]")


def open_brace(text, pos):
    level = 0
    for k in range(pos - 1, -1, -1):
        if text[k] == "}":
            level += 1
        elif text[k] == "{":
            if level == 0:
                return k
            level -= 1
    return -1


bad = []
for path in sorted(MAIN.rglob("*.c")):
    text = TOKENS.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)),
                      path.read_text(encoding="utf-8", errors="replace"))
    for d in DECL.finditer(text):
        brace = open_brace(text, d.start())
        line_start = text.rfind("\n", 0, d.start()) + 1
        if brace < 0 or re.search(r"\b(static|typedef|extern)\b", text[line_start:d.start()]):
            continue
        if re.search(r"\b(struct|union)\b[ \t\w]*\s*$", text[max(0, brace - 80):brace]):
            continue
        bad.append(f"{path.relative_to(MAIN.parent).as_posix()}:{text[:d.start()].count(chr(10)) + 1}")

if bad:
    print("check_settings_stack: qmx_settings_t on the stack, use SETTINGS_ON_HEAP:")
    print("\n".join("  " + b for b in bad))
    sys.exit(1)
print("check_settings_stack: no settings copy on a task stack")
