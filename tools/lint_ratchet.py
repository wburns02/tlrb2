#!/usr/bin/env python3
"""Lint ratchet: per-rule ruff error counts may fall but never rise.

usage: lint_ratchet.py [--baseline FILE] [--config FILE] [--update] [PATH ...]
  default PATHs: tools web (relative to the repo root); default baseline: tools/lint_baseline.json.
  exit 0  every rule count is at or under its ceiling (a rule missing from the baseline has ceiling 0)
  exit 1  a rule count rose, or a new rule appeared
  exit 2  ruff missing or failed to run, or the baseline file is missing
  --update  rewrite the baseline from the current counts, but only if no count rose
            (use after fixing violations to lower the ceiling; also creates a missing baseline)
"""
import argparse
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_BASELINE = os.path.join(ROOT, "tools", "lint_baseline.json")


def ruff_cmd():
    exe = shutil.which("ruff")
    if exe:
        return [exe]
    r = subprocess.run([sys.executable, "-m", "ruff", "--version"], capture_output=True)
    return [sys.executable, "-m", "ruff"] if r.returncode == 0 else None


def count_rules(paths, config=None, cwd=ROOT):
    cmd = ruff_cmd()
    if cmd is None:
        raise RuntimeError("ruff not found")
    cmd = cmd + ["check", "--no-cache", "--output-format", "json", "--exit-zero"]
    if config:
        cmd += ["--config", config]
    p = subprocess.run(cmd + list(paths), capture_output=True, text=True, cwd=cwd)
    if p.returncode != 0:
        raise RuntimeError("ruff failed: " + p.stderr.strip())
    counts = {}
    for item in json.loads(p.stdout or "[]"):
        code = item.get("code") or "SYNTAX"
        counts[code] = counts.get(code, 0) + 1
    return counts


def compare(counts, ceiling):
    """Return a list of (rule, ceiling, now) for every rule over its ceiling."""
    return [(r, ceiling.get(r, 0), n) for r, n in sorted(counts.items()) if n > ceiling.get(r, 0)]


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--baseline", default=DEFAULT_BASELINE)
    ap.add_argument("--config")
    ap.add_argument("--update", action="store_true")
    ap.add_argument("paths", nargs="*", default=["tools", "web"])
    a = ap.parse_args(argv)
    try:
        counts = count_rules(a.paths, a.config)
    except RuntimeError as e:
        print("lint_ratchet: " + str(e), file=sys.stderr)
        return 2
    try:
        with open(a.baseline) as f:
            ceiling = json.load(f)
    except FileNotFoundError:
        if not a.update:
            print("lint_ratchet: no baseline at %s (create it with --update)" % a.baseline, file=sys.stderr)
            return 2
        ceiling = dict(counts)  # first write: freeze the current counts
    over = compare(counts, ceiling)
    for rule, cap, now in over:
        print("FAIL %s: %d now, ceiling %d" % (rule, now, cap))
    if over:
        return 1
    if a.update:
        with open(a.baseline, "w") as f:
            json.dump(dict(sorted(counts.items())), f, indent=1)
            f.write("\n")
        print("baseline written: %d rules, %d errors" % (len(counts), sum(counts.values())))
        return 0
    lower = sorted(r for r in ceiling if counts.get(r, 0) < ceiling[r])
    print("ok: %d errors, ceiling %d%s" % (sum(counts.values()), sum(ceiling.values()),
          "; lower the ceiling with --update (%s)" % ", ".join(lower) if lower else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
