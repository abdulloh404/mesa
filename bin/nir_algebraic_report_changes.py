#!/usr/bin/env python3
"""Report per-opcode pattern changes (added / removed / reordered) between two
commits of src/compiler/nir/nir_opt_algebraic.py.

Because nir_opt_algebraic.py is a generator, the two versions are each rendered
through nir_algebraic.AlgebraicPass (exactly as the build does), and the
generated .c pattern listings are compared per search opcode:

  - patterns ADDED or REMOVED, and
  - the relative ORDER of the patterns common to both renders.

Usage (run from inside the Mesa checkout):

    bin/nir_algebraic_report_changes.py <baseline-hash> <tip-hash>

Examples:

    bin/nir_algebraic_report_changes.py 66b820bb9a0 HEAD
    bin/nir_algebraic_report_changes.py HEAD~1 HEAD
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
from collections import OrderedDict

MESA_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NIR_ALG = "src/compiler/nir/nir_opt_algebraic.py"
DEPS = ("src/compiler/nir/nir_algebraic.py", "src/compiler/nir/nir_opcodes.py")

PATTERN_RE = re.compile(r"^\s*\*\s+(\(.+\))\s*=>")


def git_show(rev, path):
    """Return the file content of `path` at `rev`."""
    out = subprocess.run(["git", "show", f"{rev}:{path}"],
                         cwd=MESA_DIR, capture_output=True, text=True)
    if out.returncode != 0:
        raise SystemExit(f"error: cannot read {path} at {rev!r}: "
                         f"{out.stderr.strip() or out.stdout.strip()}")
    return out.stdout


def render(rev):
    """Extract nir_opt_algebraic.py + deps at `rev` into a temp dir, run the
    generator, and return the path to the produced .c file."""
    d = tempfile.mkdtemp(prefix="nir_algebraic_report_")
    for rel in (NIR_ALG, *DEPS):
        content = git_show(rev, rel)
        with open(os.path.join(d, os.path.basename(rel)), "w") as f:
            f.write(content)
    out_c = os.path.join(d, "out.c")
    proc = subprocess.run(
        [sys.executable, os.path.basename(NIR_ALG), "--out", "out.c",
         "--out-tests", "out.cpp"],
        cwd=d, capture_output=True, text=True)
    if proc.returncode != 0 or not os.path.exists(out_c):
        shutil.rmtree(d, ignore_errors=True)
        raise SystemExit(f"error: render of {rev!r} failed:\n{proc.stderr}"
                         f"{proc.stdout}")
    return out_c


def parse(fn):
    pats = []
    inh = False
    with open(fn) as f:
        for line in f:
            s = line.lstrip()
            if not inh:
                if s.startswith("/* What follows is NIR algebraic transform"):
                    inh = True
                continue
            if s.startswith("*/"):
                break
            m = PATTERN_RE.match(line)
            if not m:
                continue
            pats.append((extract_opcode(m.group(1)), m.group(1).strip()))
    return pats


def extract_opcode(t):
    s = t.lstrip()
    if s.startswith("("):
        s = s[1:]
    s = s.lstrip("'")
    m = re.match(r"[~!]?[\w.]*", s)
    return m.group(0) if m else s


def group(pats):
    d = OrderedDict()
    for op, t in pats:
        d.setdefault(op, []).append(t)
    return d


def report(prev, cur):
    ops = set(prev) | set(cur)
    total_reordered_ops = 0
    total_add_rem_ops = 0
    total_added = 0
    total_removed = 0

    for op in sorted(ops):
        pp = prev.get(op, [])
        cc = cur.get(op, [])
        pset = set(pp)
        cset = set(cc)
        pcommon = [t for t in pp if t in cset]
        ccommon = [t for t in cc if t in pset]

        removed = [t for t in pp if t not in cset]
        added = [t for t in cc if t not in pset]
        order_changed = (pcommon != ccommon)

        if not order_changed and not added and not removed:
            continue

        total_added += len(added)
        total_removed += len(removed)
        if removed:
            total_add_rem_ops += 1

        print(f"### op [{op}]  (common: {len(pcommon)})")

        if added:
            print(f"  + {len(added)} pattern(s) ADDED:")
            for t in added:
                print(f"      {t[:120]}")
        if removed:
            print(f"  - {len(removed)} pattern(s) REMOVED:")
            for t in removed:
                print(f"      {t[:120]}")

        if order_changed:
            total_reordered_ops += 1
            prev_order = {t: k for k, t in enumerate(pcommon)}
            seen_max = -1
            moved = []
            for k, t in enumerate(ccommon):
                r = prev_order[t]
                if r < seen_max:
                    moved.append((k, r, t))
                else:
                    seen_max = r

            if moved:
                moved.sort(key=lambda x: x[1])
                print(f"  {len(moved)} pattern(s) moved earlier than a predecessor:")
                for k, r, t in moved:
                    print(f"    cur-pos {k} (baseline-pos {r}): {t[:120]}")
            else:
                print("  (order differs but no strict inversion detected)")

    print("\n==== SUMMARY ====")
    print(f"opcodes with relative-order differences: {total_reordered_ops}")
    print(f"opcodes with patterns added/removed:     {total_add_rem_ops}")
    print(f"patterns added: {total_added}, removed: {total_removed}")


def main():
    parser = argparse.ArgumentParser(
        description="Report per-opcode pattern changes between two commits of "
                    "src/compiler/nir/nir_opt_algebraic.py.")
    parser.add_argument("baseline", help="baseline (prev) commit hash")
    parser.add_argument("tip", help="tip (cur) commit hash")
    args = parser.parse_args()

    print(f"baseline: {args.baseline}")
    print(f"tip     : {args.tip}")

    try:
        base_out = render(args.baseline)
        tip_out = render(args.tip)
    except SystemExit:
        raise
    finally:
        pass

    try:
        prev = group(parse(base_out))
        cur = group(parse(tip_out))
        print(f"patterns: prev={sum(len(v) for v in prev.values())} "
              f"cur={sum(len(v) for v in cur.values())}")
        report(prev, cur)
    finally:
        for p in (base_out, tip_out):
            d = os.path.dirname(p)
            shutil.rmtree(d, ignore_errors=True)


if __name__ == "__main__":
    main()
