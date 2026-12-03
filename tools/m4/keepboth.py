#!/usr/bin/env python3
"""keepboth.py FILE: resolve git conflict blocks by keeping ours then theirs.

Only safe for pure append hunks (new test functions, notes lines). It refuses,
exits non-zero and leaves FILE untouched when any hunk looks like dict entries,
tuple entries or an if/elif/else chain (keeping both would give duplicate keys
where the older value silently wins, or a dead branch), or when the markers are
malformed or diff3 style. A refusal means: read that hunk by hand.
"""
import re
import sys

BLOCK = re.compile(
    r"^<<<<<<< [^\n]*\n(.*?)^=======\n(.*?)^>>>>>>> [^\n]*\n",
    re.S | re.M)
DICT_ENTRY = re.compile(r"""^\s*(['"]?)[\w.\-]+\1\s*:\s*\S.*,\s*$""")
TUPLE_ENTRY = re.compile(r"^\s*\(.*\)\s*,\s*$")
IF_CHAIN = re.compile(r"^\s*(if|elif|else)\b[^\n]*:\s*$")
CLASSES = (("dict", DICT_ENTRY), ("tuple", TUPLE_ENTRY),
           ("if-chain", IF_CHAIN))


def classify(side):
    for line in side.splitlines():
        for name, rx in CLASSES:
            if rx.match(line):
                return name, line.strip()
    return None


def main(argv):
    if len(argv) != 2:
        print("usage: keepboth.py FILE", file=sys.stderr)
        return 2
    try:
        with open(argv[1]) as fh:
            s = fh.read()
    except OSError as e:
        print("keepboth: %s" % e, file=sys.stderr)
        return 2
    if re.search(r"^\|{7}", s, re.M):
        print("keepboth: refusing, diff3 conflict markers; read it by hand",
              file=sys.stderr)
        return 1
    if re.search(r"^(<{8,}|={8,}|>{8,})", s, re.M):
        print("keepboth: refusing, unusual conflict marker length; "
              "read it by hand", file=sys.stderr)
        return 1
    blocks = list(BLOCK.finditer(s))
    opens = len(re.findall(r"^<<<<<<< ", s, re.M))
    seps = len(re.findall(r"^=======$", s, re.M))
    closes = len(re.findall(r"^>>>>>>> ", s, re.M))
    if not (opens == seps == closes == len(blocks)):
        print("keepboth: refusing, malformed conflict markers "
              "(%d open, %d sep, %d close, %d parsed)"
              % (opens, seps, closes, len(blocks)), file=sys.stderr)
        return 1
    for n, m in enumerate(blocks, 1):
        for side in (m.group(1), m.group(2)):
            hit = classify(side)
            if hit:
                print("keepboth: refusing, hunk %d looks like %s code (%r); "
                      "read it by hand" % (n, hit[0], hit[1]),
                      file=sys.stderr)
                return 1

    def r(m):
        return m.group(1).rstrip("\n") + "\n\n" + m.group(2).lstrip("\n")

    out = BLOCK.sub(r, s)
    if out != s:
        with open(argv[1], "w") as fh:
            fh.write(out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
