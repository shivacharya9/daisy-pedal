#!/usr/bin/env python3
"""Create effects/<name>/ from tools/effect_template/.

    python3 tools/new_effect.py fuzz
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    name = sys.argv[1]
    if not re.fullmatch(r"[a-z][a-z0-9_]*", name):
        print("name must be snake_case: lowercase letters, digits, underscores")
        return 2
    dest = ROOT / "effects" / name
    if dest.exists():
        print(f"{dest} already exists")
        return 1
    dest.mkdir(parents=True)
    for src in sorted((ROOT / "tools" / "effect_template").iterdir()):
        text = src.read_text().replace("__NAME__", name)
        (dest / src.name).write_text(text)
        print(f"created effects/{name}/{src.name}")
    print("next: make test   (the new effect is picked up automatically)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
