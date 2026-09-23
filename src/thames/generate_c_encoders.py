#!/usr/bin/env python3
# Copyright 2025 Texas Instruments Incorporated
# SPDX-License-Identifier: MIT

"""Generate C encoder macros from XML bit layout files."""

from __future__ import annotations

import argparse
import os
import re
from dataclasses import dataclass
from typing import Dict, List, Optional, Tuple

from encode.xml_layout import default_xml_path, load_xml_root


@dataclass
class ModField:
    name: str
    start: int
    size: int
    default: int


@dataclass
class Instruction:
    name: str
    exact: int
    mods: List[ModField]


@dataclass
class EnumEntry:
    display: str
    text: str
    value: int


def _sanitize_ident(name: str) -> str:
    return re.sub(r"[^a-zA-Z0-9_]", "_", name)


def _parse_int(value: Optional[str]) -> Optional[int]:
    if value is None:
        return None
    text = value.strip()
    if text.startswith(("0x", "0X", "-0x", "-0X")):
        return int(text, 16)
    if text.lstrip("-").isdigit():
        return int(text, 10)
    return None


def _collect_enums(root) -> Dict[str, List[EnumEntry]]:
    enums: Dict[str, List[EnumEntry]] = {}
    for enum in root.findall(".//enum"):
        name = enum.get("name")
        if not name:
            continue
        values: List[EnumEntry] = []
        for value in enum.findall("./value"):
            val_text = value.get("val")
            display = value.get("display", "")
            if val_text is None:
                continue
            values.append(EnumEntry(display=display, text=(value.text or ""), value=int(val_text, 0)))
        enums[name] = values
    return enums


def _default_for_mod(mod, enums: Dict[str, List[EnumEntry]]) -> int:
    default_attr = mod.get("default")
    parsed = _parse_int(default_attr)
    if parsed is not None:
        return parsed

    enum_name = mod.get("enum")
    if enum_name and default_attr:
        values = enums.get(enum_name, [])
        for entry in values:
            if entry.display == default_attr:
                return entry.value
        opts = [opt.text for opt in mod.findall("./opt") if opt.text]
        if opts and values:
            try:
                idx = opts.index(default_attr)
            except ValueError:
                idx = -1
            if 0 <= idx < len(values):
                return values[idx].value

    return 0


def _collect_instructions(root, enums: Dict[str, List[EnumEntry]]) -> List[Instruction]:
    instructions: List[Instruction] = []
    for ins in root.findall(".//ins"):
        name = ins.get("name")
        exact_text = ins.get("exact", "0")
        if not name:
            continue
        exact = int(exact_text, 0)
        mods: List[ModField] = []
        for mod in ins.findall("./mod"):
            mod_name = mod.get("name")
            start = _parse_int(mod.get("start"))
            size = _parse_int(mod.get("size"))
            if mod_name is None or start is None or size is None:
                continue
            default = _default_for_mod(mod, enums)
            mods.append(ModField(mod_name, start, size, default))
        instructions.append(Instruction(name=name, exact=exact, mods=mods))
    return instructions


def _has_alnum(value: str) -> bool:
    return any(ch.isalnum() for ch in value)


def _enum_value_ident(entry: EnumEntry, fallback: str) -> str:
    display_ident = _sanitize_ident(entry.display)
    if entry.display and _has_alnum(display_ident):
        return display_ident.upper()
    text_ident = _sanitize_ident(entry.text)
    if entry.text and _has_alnum(text_ident):
        return text_ident.upper()
    return _sanitize_ident(fallback).upper()


def _emit_enums(lines: List[str], enums: Dict[str, List[EnumEntry]]) -> None:
    if not enums:
        return
    lines.append("// Enum values from XML.\n")
    for enum_name in sorted(enums.keys()):
        base = _sanitize_ident(enum_name).lstrip("_")
        if not base:
            continue
        type_name = f"c7x_enum_{base.lower()}"
        prefix = f"C7X_{base.upper()}"
        lines.append(f"typedef enum {type_name} {{")
        used: set[str] = set()
        for idx, entry in enumerate(enums[enum_name]):
            value_fallback = f"VALUE_{entry.value}"
            ident = _enum_value_ident(entry, value_fallback)
            full = f"{prefix}_{ident}"
            if full in used:
                full = f"{full}_{idx}"
            used.add(full)
            lines.append(f"    {full} = {entry.value},")
        lines.append(f"}} {type_name};\n")


def _mask_for_size(size: int) -> str:
    if size >= 32:
        return "0xffffffffu"
    return f"0x{(1 << size) - 1:x}u"


def _clear_mod_bits(exact: int, mods: List[ModField]) -> int:
    value = exact
    for mod in mods:
        if mod.size >= 32:
            value = 0
            continue
        mask = ((1 << mod.size) - 1) << mod.start
        value &= ~mask
    return value


def _emit_header(instructions: List[Instruction], enums: Dict[str, List[EnumEntry]], out_path: str) -> None:
    guard = "C7X_ENCODER_H"
    lines: List[str] = []
    lines.append("// Auto-generated from XML. Do not edit.\n")
    lines.append(f"#ifndef {guard}")
    lines.append(f"#define {guard}\n")
    lines.append("#include <stdint.h>\n")

    _emit_enums(lines, enums)

    for ins in instructions:
        struct_name = f"c7x_{_sanitize_ident(ins.name).lower()}_fields"
        func_name = f"c7x_encode_{_sanitize_ident(ins.name).lower()}"

        lines.append(f"typedef struct {struct_name} {{")
        for mod in ins.mods:
            lines.append(f"    uint32_t {mod.name};")
        lines.append(f"}} {struct_name};\n")

        lines.append(f"static inline uint32_t {func_name}({struct_name} f) {{")
        base = _clear_mod_bits(ins.exact, ins.mods)
        lines.append(f"    uint32_t v = 0x{base:08x}u;")
        for mod in ins.mods:
            mask = _mask_for_size(mod.size)
            lines.append(
                f"    v |= ((f.{mod.name} & {mask}) << {mod.start});"
            )
        lines.append("    return v;")
        lines.append("}\n")

    lines.append(f"#endif // {guard}\n")

    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


def _emit_source(header_name: str, out_path: str) -> None:
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("// Auto-generated from XML. Do not edit.\n")
        f.write(f"#include \"{header_name}\"\n")


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate C encoder macros from XML.")
    parser.add_argument("--xml", default=None, help="Path to XML file or directory (default: isa/)")
    parser.add_argument("--out-dir", default=".", help="Output directory for c7x_encoder.[hc]")
    parser.add_argument("--header", default="c7x_encoder.h", help="Header filename")
    parser.add_argument("--source", default="c7x_encoder.c", help="Source filename")
    args = parser.parse_args()

    xml_path = args.xml or default_xml_path()
    root = load_xml_root(xml_path)
    enums = _collect_enums(root)
    instructions = _collect_instructions(root, enums)

    out_dir = os.path.abspath(args.out_dir)
    os.makedirs(out_dir, exist_ok=True)
    header_path = os.path.join(out_dir, args.header)
    source_path = os.path.join(out_dir, args.source)

    _emit_header(instructions, enums, header_path)
    _emit_source(os.path.basename(header_path), source_path)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
