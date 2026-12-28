#!/usr/bin/env python3
# Copyright 2025 Texas Instruments Incorporated
# SPDX-License-Identifier: MIT
"""Fill in the encoding column of encodings.txt from TI's tools.

Each line of encodings.txt names one execute packet three times: as the
expression that assembles it with this driver's macros, as the assembly TI's
tools take, and as the words that assembly encodes to.  This script re-derives
the third from the second, so the words the test compares against are never
written by hand.

The tools are not available where Mesa is built, so this is run by hand and the
file it rewrites is what gets checked in:

    generate_encodings.py [--tool-dir DIR]

Most cases go through asm7x.  The few instructions it will not spell at all
have no assembly form to give it, and reach the corpus as compiler intrinsics
in INTRINSIC_SOURCES instead, compiled with cl7x.
"""
from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_CORPUS = HERE / "encodings.txt"

# dis7x prints one line per word: address, encoding, and -- for the second and
# later words of an execute packet -- a '||' before the mnemonic.
DIS_LINE = re.compile(
    r"^\s*0x(?P<addr>[0-9a-f]+)\s+(?P<word>[0-9a-f]{8})\s+(?P<cont>\|\|)?\s*(?P<text>.+?)\s*$")

# What cl7x has to be given to reach the instructions asm7x will not assemble.
# The compiler may schedule one with a partner, in which case it comes back
# with its packet-continue bit set; every case here is a packet of one, so that
# bit is cleared to get the word a lone instruction encodes to.
INTRINSIC_SOURCES = {
    "saopen_c2_vbm0": """#include <c7x.h>
void gen_saopen(void) {
    __SA_TEMPLATE_v1 tmpl = __gen_SA_TEMPLATE_v1();
    tmpl.ICNT0 = 32;
    __SA3_OPEN(tmpl);
}
""",
    "hwaopen_l2": """#include <c7x.h>
void gen_hwaopen(void) {
    __HWA_CONFIG_REG_v1 cfg = __gen_HWA_CONFIG_REG_v1();
    __HWA_OFFSET_REG off = __gen_HWA_OFFSET_REG();
    __HWAOPEN(cfg, off, 3);
}
""",
}


class Case:
    def __init__(self, name: str, words: list[str], expr: str, asm: str):
        self.name = name
        self.words = words
        self.expr = expr
        self.asm = asm

    @property
    def statements(self) -> list[str]:
        return [s.strip() for s in self.asm.split(";")]

    def line(self) -> str:
        return f"{self.name} | {' '.join(self.words)} | {self.expr} | {self.asm}\n"


def read_corpus(path: Path) -> list:
    """The corpus in order: a comment or blank line as a str, a case as a Case.
    Comments are kept in place so the section layout survives a rewrite."""
    entries: list = []
    for raw in path.read_text().splitlines():
        if not raw.strip() or raw.startswith("#"):
            entries.append(raw)
            continue
        name, words, expr, asm = (f.strip() for f in raw.split("|", 3))
        entries.append(Case(name, words.split(), expr, asm))
    return entries


def tool_paths(tool_dir: str | None) -> tuple[str, str, str, str]:
    root = Path(tool_dir or os.environ.get(
        "THAMES_TI_CGT", Path.home() / "ti" / "ti-cgt-c7000_5.0.0.LTS"))
    tools = {name: root / "bin" / name for name in ("asm7x", "cl7x", "dis7x")}
    missing = [str(p) for p in tools.values() if not p.exists()]
    if missing:
        sys.exit("Not found: %s\nPass --tool-dir or set THAMES_TI_CGT."
                 % ", ".join(missing))
    return (str(tools["asm7x"]), str(tools["cl7x"]), str(tools["dis7x"]),
            str(root / "include"))


def disassemble(dis7x: str, obj: Path) -> list[list[tuple[int, str, str]]]:
    """Split dis7x output into execute packets of (addr, word, text) triples."""
    out = subprocess.run([dis7x, str(obj)], capture_output=True, text=True,
                         timeout=60).stdout
    packets: list[list[tuple[int, str, str]]] = []
    for line in out.splitlines():
        m = DIS_LINE.match(line)
        if not m:
            continue
        triple = (int(m.group("addr"), 16), m.group("word"), m.group("text"))
        if m.group("cont") and packets:
            packets[-1].append(triple)
        else:
            packets.append([triple])
    return packets


# A statement's byte length when it is layout in front of a positioned case: a
# label reserves nothing, a directive reserves what it names, and any
# instruction is one 32-bit word.
SPACE_DIRECTIVE = re.compile(r"^\.space\s+(0x[0-9a-f]+|\d+)$")


def statement_bytes(stmt: str) -> int:
    if stmt.endswith(":"):
        return 0
    m = SPACE_DIRECTIVE.match(stmt)
    if m:
        return int(m.group(1), 0)
    return 4


def assemble(case: Case, work: Path, asm7x: str, dis7x: str):
    """One case, one section.

    A branch encodes its target relative to the fetch packet it sits in, so
    where the packet starts decides the word: giving every case a section of
    its own puts it at zero, and what a case encodes to does not depend on
    what the file happens to hold before it.  A case that must sit somewhere
    other than zero -- a branch at its reference offset inside its fetch
    packet, or one whose target precedes it -- marks its packet with a leading
    '>' statement; the statements before the marker are layout (.space,
    labels, padding) that place the marked packet, and its words, not the
    section's first packet's, are the ones taken.
    """
    src = work / f"{case.name}.asm"
    obj = work / f"{case.name}.obj"
    obj.unlink(missing_ok=True)

    stmts = case.statements
    marked_addr = None
    marker = next((i for i, s in enumerate(stmts) if s.startswith(">")), None)
    if marker is not None:
        marked_addr = sum(statement_bytes(s) for s in stmts[:marker])
        stmts = [s[1:].strip() if i == marker else s
                 for i, s in enumerate(stmts)]

    body = "".join((s if s.endswith(":") else "\t" + s) + "\n" for s in stmts)
    # A mnemonic is a reserved identifier, and most case names are one.
    label = f"case_{case.name}"
    src.write_text(f'\t.sect ".text:{label}"\n\t.global {label}\n'
                   f'{label}:\n{body}')
    # Without -mv7524 asm7x assembles for an older C7x and rejects the whole
    # MMA, streaming-engine and interpolated-LUT part of the instruction set.
    # It encodes everything else identically either way.
    result = subprocess.run([asm7x, "-mv7524", str(src), "-o", str(obj)],
                            capture_output=True, text=True, timeout=60)
    if not obj.exists():
        error = next((l.strip() for l in result.stdout.splitlines()
                      if "ERROR" in l), result.stdout.strip())
        return None, f"asm7x rejected it: {error}"

    packets = disassemble(dis7x, obj)
    if not packets:
        return None, "asm7x produced no instructions"
    if marked_addr is not None:
        packet = next((p for p in packets if p[0][0] == marked_addr), None)
        if packet is None:
            return None, f"no packet at marked offset 0x{marked_addr:x}"
        return [word for _, word, _ in packet], None
    # asm7x pads the section out to a fetch packet; the case is the first one.
    return [word for _, word, _ in packets[0]], None


def compile_intrinsic(case: Case, work: Path, cl7x: str, dis7x: str,
                      include_dir: str):
    src = work / f"{case.name}.c"
    obj = work / f"{case.name}.obj"
    obj.unlink(missing_ok=True)
    src.write_text(INTRINSIC_SOURCES[case.name])
    result = subprocess.run(
        [cl7x, "-O2", "-c", f"-I{include_dir}",
         f"--obj_directory={work}", f"--asm_directory={work}",
         "--mma_version=2", "--silicon_version=7120", str(src)],
        capture_output=True, text=True, timeout=120)
    if not obj.exists():
        return None, f"cl7x failed: {result.stderr.strip()[:200]}"

    for packet in disassemble(dis7x, obj):
        for _, word, text in packet:
            if text == case.asm:
                return ["%08x" % (int(word, 16) & ~1)], None
    return None, f"cl7x did not emit {case.asm!r}"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tool-dir", help="TI C7000 code generation tools")
    ap.add_argument("--corpus", type=Path, default=DEFAULT_CORPUS)
    ap.add_argument("--refusals", type=Path,
                    default=DEFAULT_CORPUS.parent / "refusals.txt",
                    help="forms the assembler refuses; asm7x must refuse them too")
    ap.add_argument("--work-dir", type=Path,
                    help="keep the .asm and .obj files here")
    args = ap.parse_args()

    asm7x, cl7x, dis7x, include_dir = tool_paths(args.tool_dir)
    entries = read_corpus(args.corpus)
    cases = [e for e in entries if isinstance(e, Case)]

    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        work = args.work_dir or Path(tmp)
        work.mkdir(parents=True, exist_ok=True)

        def derive(case: Case):
            if case.name in INTRINSIC_SOURCES:
                return case, *compile_intrinsic(case, work, cl7x, dis7x,
                                                include_dir)
            return case, *assemble(case, work, asm7x, dis7x)

        with ThreadPoolExecutor(max_workers=os.cpu_count()) as pool:
            results = list(pool.map(derive, cases))

        # A form the driver refuses must be one TI's assembler refuses too:
        # if asm7x accepts it, the refusal is wrong and the run fails.
        accepted = []
        if args.refusals.exists():
            for raw in args.refusals.read_text().splitlines():
                if not raw.strip() or raw.startswith("#"):
                    continue
                name, expr, asm = (f.strip() for f in raw.split("|", 2))
                words, _ = assemble(Case(name, [], expr, asm), work, asm7x, dis7x)
                if words is not None:
                    accepted.append(name)
        if accepted:
            print("asm7x accepts forms we refuse: %s" % ", ".join(accepted),
                  file=sys.stderr)
            return 1

    failed = [(c, err) for c, words, err in results if words is None]
    for case, err in failed:
        print(f"{case.name}: {err}", file=sys.stderr)
    if failed:
        print(f"{len(failed)} of {len(cases)} cases could not be encoded; "
              f"{args.corpus.name} left alone", file=sys.stderr)
        return 1

    changed = sum(1 for c, words, _ in results if words != c.words)
    new_words = {id(c): words for c, words, _ in results}
    with args.corpus.open("w") as f:
        for entry in entries:
            if isinstance(entry, Case):
                entry.words = new_words[id(entry)]
                f.write(entry.line())
            else:
                f.write(entry + "\n")
    print(f"{len(cases)} cases, {changed} changed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
