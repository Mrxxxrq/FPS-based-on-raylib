#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
update_glyphs.py — rebuild resources/fonts/ui_glyphs.txt.

The pixel font atlas only contains the code points listed in ui_glyphs.txt
(ASCII 32..126 is always included by BuildGlyphList). UI copy now lives in
resources/locale/*.json and resources/defs/*.json, so scan both the source
files (string literals & comments are fine: extra glyphs only cost atlas space)
and every UTF-8 JSON resource, then write the sorted unique non-ASCII set.

Run from the project root:  python tools/update_glyphs.py
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


def main():
    chars = set()
    # 1) C string literals in src/ (comments are stripped: only literals can be rendered)
    for path in list((ROOT / "src").glob("*.c")) + list((ROOT / "src").glob("*.h")):
        text = path.read_text(encoding="utf-8")
        text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        text = re.sub(r"//[^\n]*", "", text)
        for lit in re.findall(r'"((?:[^"\\]|\\.)*)"', text):
            for ch in lit:
                if ord(ch) > 126 and not ch.isspace():
                    chars.add(ch)

    # 2) every string *value* in the JSON resources (skip "comment" documentation fields/keys)
    def walk(v, under_comment=False):
        if under_comment:
            return
        if isinstance(v, str):
            for ch in v:
                if ord(ch) > 126 and not ch.isspace():
                    chars.add(ch)
        elif isinstance(v, dict):
            for k, val in v.items():
                walk(val, k == "comment")
        elif isinstance(v, list):
            for x in v:
                walk(x)

    for path in (ROOT / "resources").rglob("*.json"):
        walk(json.loads(path.read_text(encoding="utf-8")))
    ordered = "".join(sorted(chars, key=ord))
    out = ROOT / "resources" / "fonts" / "ui_glyphs.txt"
    out.write_text(ordered + "\n", encoding="utf-8")
    print(f"ui_glyphs.txt: {len(chars)} non-ASCII glyphs")
    if len(chars) + 95 > 1024:
        print("WARNING: exceeds BuildGlyphList's 1024 code point budget", file=sys.stderr)


if __name__ == "__main__":
    main()
