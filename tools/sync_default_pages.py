#!/usr/bin/env python3
"""Keep DEFAULT_PAGES_JSON in src/PagesConfig.cpp byte-identical to data/pages.json.

  python3 -I tools/sync_default_pages.py          # check; exit 1 on drift
  python3 -I tools/sync_default_pages.py --write  # rewrite the literal from data/pages.json

data/pages.json is the source of truth. Both must parse as JSON.
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
CPP = ROOT / "src" / "PagesConfig.cpp"
DATA = ROOT / "data" / "pages.json"
LITERAL = re.compile(
    r'(static const char DEFAULT_PAGES_JSON\[\] PROGMEM = R"JSON\()(.*?)(\)JSON";)',
    re.S,
)


def main() -> int:
    data = DATA.read_text(encoding="utf-8")
    json.loads(data)  # fail loudly on invalid JSON
    if ')JSON"' in data:
        print("data/pages.json contains the raw-string delimiter )JSON\"", file=sys.stderr)
        return 2
    src = CPP.read_text(encoding="utf-8")
    m = LITERAL.search(src)
    if not m:
        print("DEFAULT_PAGES_JSON literal not found in src/PagesConfig.cpp", file=sys.stderr)
        return 2
    if m.group(2) == data:
        print("in sync")
        return 0
    if "--write" in sys.argv[1:]:
        CPP.write_text(src[: m.start(2)] + data + src[m.end(2) :], encoding="utf-8")
        print("rewrote DEFAULT_PAGES_JSON from data/pages.json")
        return 0
    print("DRIFT: DEFAULT_PAGES_JSON != data/pages.json (run with --write)", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
