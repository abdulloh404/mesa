#!/usr/bin/env python3
# Copyright 2025 Texas Instruments Incorporated
# SPDX-License-Identifier: MIT
"""Compose multi-instruction packets from the single-instruction cases.

The single-instruction part of encodings.txt covers one operand form per line;
what it does not reach is the packet header logic -- the CCEXT predicate word
and the CSTX constant-extension word that appear only when several
instructions, some predicated, some carrying a wide constant, share one
execute packet.  This draws from the single-instruction cases with a fixed
seed, groups instructions that use distinct functional units into packets of
two to eight, predicates and extends a share of them, and keeps every packet
TI's asm7x assembles.  It appends them to encodings.txt as its own section;
generate_encodings.py then fills in the words, and the suite checks the
driver against them.

Run by hand, like generate_encodings.py:

    compose_packets.py [--tool-dir DIR] [--seed N] [--count N]
"""
from __future__ import annotations
import argparse, os, random, re, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
SECTION = "# Part three: composed packets"

# The pool draws only lone, non-branch instructions: a branch needs a target
# and a placed fetch packet, which does not compose.
def split_top(s, sep):
    out = []; d = 0; cur = ''
    for ch in s:
        if ch in '([':
            d += 1
        elif ch in ')]':
            d -= 1
        if ch == sep and d == 0:
            out.append(cur); cur = ''
        else:
            cur += ch
    out.append(cur); return out

def unit_of(asm):
    m = re.search(r'\.([A-Z])([12])(X?)', asm)
    return (m.group(1), m.group(2)) if m else None

def macro_arities(asm_dir):
    """Map each dispatchable macro name to the argument counts its headers
    define a variant for (from `#define NAME_<n>(`).  A NAME with n arguments
    can carry a packet-continue argument only if NAME_<n+1> exists, and can be
    predicated only if NAME_P_<n+1> (last) or NAME_P_<n+2> (non-last) exists."""
    ar = {}
    for h in Path(asm_dir).glob("*.h"):
        for m in re.finditer(r'#define\s+([A-Z][A-Z0-9_]*)_(\d+)\(', h.read_text()):
            ar.setdefault(m.group(1), set()).add(int(m.group(2)))
    return ar

def nargs(expr):
    return len(split_top(expr[expr.index('(')+1:expr.rindex(')')], ','))

def macro(expr):
    return expr[:expr.index('(')]

def predicate(expr, asm, preg, neg):
    """Rewrite a lone-instruction expression and assembly into a predicated
    one: the _P macro takes the predicate as its first argument, the assembly
    a [An]/[!An] prefix."""
    head = expr[:expr.index('(')]
    rest = expr[expr.index('('):]
    p = f"PRED_NOT(A{preg})" if neg else f"PRED(A{preg})"
    pexpr = f"{head}_P({p}, {rest[1:]}"
    pasm = f"[{'!' if neg else ''}A{preg}] {asm}"
    return pexpr, pasm

def add_pc(expr):
    return expr[:-1] + ", 1u)"

def assemble_ok(asm7x, work, packet_asm, tag):
    src = work / f"{tag}.asm"; obj = work / f"{tag}.obj"
    obj.unlink(missing_ok=True)
    body = "".join("\t" + s.strip() + "\n" for s in packet_asm.split(";"))
    src.write_text(f'\t.sect ".text:c"\n\t.global c\nc:\n{body}')
    subprocess.run([asm7x, "-mv7524", str(src), "-o", str(obj)],
                   capture_output=True, text=True, timeout=60)
    return obj.exists()

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tool-dir")
    ap.add_argument("--corpus", type=Path, default=HERE / "encodings.txt")
    ap.add_argument("--seed", type=int, default=20260917)
    ap.add_argument("--count", type=int, default=150)
    args = ap.parse_args()

    root = Path(args.tool_dir or os.environ.get(
        "THAMES_TI_CGT", Path.home() / "ti" / "ti-cgt-c7000_5.0.0.LTS"))
    asm7x = str(root / "bin" / "asm7x")
    if not Path(asm7x).exists():
        sys.exit(f"Not found: {asm7x}\nPass --tool-dir or set THAMES_TI_CGT.")

    # read the single-instruction pool (skip comments, the composed section,
    # multi-instruction lines and branches)
    pool = []
    composed_start = None
    lines = args.corpus.read_text().splitlines()
    for i, raw in enumerate(lines):
        if raw.startswith(SECTION):
            composed_start = i; break
        if not raw.strip() or raw.startswith("#"):
            continue
        name, words, expr, asm = (f.strip() for f in raw.split("|", 3))
        if ";" in asm or ":" in asm or "$" in asm:
            continue                       # multi-instruction, or a branch
        # asm7x moves a control-flow instruction to the end of the fetch
        # packet; the driver keeps slot order, so a composed packet with one
        # anywhere but last would diverge.  Branch placement is a part-one
        # concern; leave it out of the composed data-path packets.
        if asm.split()[0] in ("B", "BA", "BNL", "BDEC", "BPOS", "CALL",
                               "CALLA", "RET", "RETA"):
            continue
        u = unit_of(asm)
        if u is None:
            continue                       # no addressable unit to deconflict
        pool.append((u, expr, asm))

    ar = macro_arities(HERE.parent.parent / "asm")
    def has(name, n): return n in ar.get(name, ())
    rng = random.Random(args.seed)
    packets = []
    seen = set()
    tries = 0

    # The move and move-constant instructions carry their predicate inline;
    # when any CCEXT header is present the driver promotes that inline
    # predicate into the header (board-required, so the header's slot count is
    # right), where asm7x leaves it inline.  Predicating one in a composed
    # packet would therefore diverge from the driver on purpose, so leave them
    # unpredicated; they still appear as plain slots.
    INLINE_PRED = re.compile(r'^(MV|VMV|MVK|MVKU|MVKH|VMVK)')

    def maybe_predicate(expr, asm, need):
        """Predicate ~a third of the instructions, but only where the driver
        defines a predicated variant of the needed arity."""
        n = nargs(expr)
        if (not INLINE_PRED.match(macro(expr)) and has(macro(expr) + "_P", n + need)
                and rng.random() < 0.34):
            return predicate(expr, asm, rng.randint(0, 5), rng.random() < 0.5)
        return expr, asm

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        while len(packets) < args.count and tries < args.count * 80:
            tries += 1
            size = rng.randint(2, 8)
            used = set()
            # last slot: any instruction (no packet-continue argument)
            u, expr, asm = rng.choice(pool)
            used.add(u)
            expr, asm = maybe_predicate(expr, asm, 1)
            picks = [(expr, asm)]                       # built tail-first
            for _ in range(size * 5):
                if len(picks) == size:
                    break
                u, expr, asm = rng.choice(pool)
                if u in used or not has(macro(expr), nargs(expr) + 1):
                    continue                            # needs a pc variant
                used.add(u)
                expr, asm = maybe_predicate(expr, asm, 2)
                picks.append((add_pc(expr), asm))
            if len(picks) < 2:
                continue
            picks = picks[1:][::-1] + [picks[0]]        # non-last..., last
            key = tuple(sorted(a for _, a in picks))
            if key in seen:
                continue
            asm_join = " ; ".join(
                (a if k == 0 else "|| " + a) for k, (_, a) in enumerate(picks))
            if not assemble_ok(asm7x, work, asm_join, f"c{len(packets)}"):
                continue
            seen.add(key)
            expr_join = "(" + ", ".join(e for e, _ in picks) + ")"
            packets.append((f"composed_{len(packets):03d}", expr_join, asm_join))

    # rewrite the corpus: keep everything up to the composed section, replace it
    head = lines[:composed_start] if composed_start is not None else lines
    while head and not head[-1].strip():
        head.pop()
    with args.corpus.open("w") as f:
        f.write("\n".join(head) + "\n\n")
        f.write(SECTION + "\n")
        f.write("# Two to eight instructions on distinct functional units, a "
                "share predicated and\n# constant-extended, drawn with a fixed "
                "seed and kept where asm7x assembled\n# the packet.\n")
        for name, expr, asm in packets:
            f.write(f"{name} | 0 | {expr} | {asm}\n")
    print(f"composed {len(packets)} packets in {tries} tries")

if __name__ == "__main__":
    sys.exit(main())
