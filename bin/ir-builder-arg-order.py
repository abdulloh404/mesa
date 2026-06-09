#!/usr/bin/env python3
#
# Copyright © 2026 Valve Corporation
# SPDX-License-Identifier: MIT

"""Make IR builder calls evaluate their arguments from left to right.

C and C++ do not define the order in which function arguments are
evaluated. If two arguments emit IR instructions, for example
build_add(b, build_mov(b, x), build_mov(b, y)), the order of the
emitted instructions can change between compilers.

This script finds builder functions and wraps each one in
MESA_CALL_WITH_LTR_ARGS, which forces left-to-right evaluation.

A function is a builder function if:
  - its name does not start with "_",
  - it has an argument that matches the builder pattern of the profile,
  - it has two or more pointer arguments to operand types of the profile.

Before:

  /* Emit an add. */
  struct instr *
  build_add(struct builder *b, struct instr *x, struct instr *y);

After:

  #define build_add(...) MESA_CALL_WITH_LTR_ARGS(_build_add, __VA_ARGS__)
  /* Emit an add. */
  struct instr *
  _build_add(struct builder *b, struct instr *x, struct instr *y);

The define goes above the declaration in the header. If no header
declares the function, the define goes above the definition.

The script uses universal-ctags to find function declarations. Ctags
can read a macro call without a semicolon as an old-style function
definition. The false function then hides the real function after it:

  DEFINE_FOO(bar)               <- ctags sees "DEFINE_FOO(bar)" function

  static struct instr *         <- ctags does not see build_sub
  build_sub(struct builder *b, struct instr *x, struct instr *y)
  {
     ...
  }

The parameters of the false function are names without types. When the
script finds such a function, it replaces the macro calls with spaces in
a temporary copy of the file and runs ctags on that copy again:

                                <- macro call is blank

  static struct instr *         <- ctags sees build_sub
  build_sub(struct builder *b, struct instr *x, struct instr *y)
  {
     ...
  }

Run the script with no arguments to update all profiles. The CI job
runs the script and fails if the source tree changes.
"""

import argparse
import dataclasses
import json
import os
import re
import subprocess
import tempfile
from collections.abc import Iterable, Sequence
from typing import Any


@dataclasses.dataclass(frozen=True)
class Profile:
    default_paths: tuple[str, ...]
    builder_pattern: str
    operand_patterns: tuple[str, ...]
    excluded_directories: tuple[str, ...] = ()


NIR_BUILDER_PATTERN = r"\b(?:struct\s+)?nir_builder\s*\*"
NIR_OPERAND_PATTERNS = (
    r"\bnir_def\b",
    r"\bnir_deref_instr\b",
    r"\bnir_variable\b",
)

PROFILES: dict[str, Profile] = {
    "nir": Profile(
        default_paths=(
            "src/compiler/nir",
            "src/compiler/spirv",
            "src/freedreno/ir3",
        ),
        builder_pattern=NIR_BUILDER_PATTERN,
        operand_patterns=NIR_OPERAND_PATTERNS,
        excluded_directories=("tests",),
    ),
    "tu-nir": Profile(
        default_paths=("src/freedreno/vulkan",),
        builder_pattern=NIR_BUILDER_PATTERN,
        operand_patterns=NIR_OPERAND_PATTERNS,
    ),
    "ir3": Profile(
        default_paths=("src/freedreno/ir3",),
        builder_pattern=r"\bstruct\s+ir3_(?:builder|context)\s*\*",
        operand_patterns=(r"\bstruct\s+ir3_instruction\b",),
    ),
    "spirv": Profile(
        default_paths=("src/compiler/spirv",),
        builder_pattern=r"\b(?:struct\s+)?vtn_builder\s*\*",
        operand_patterns=(
            r"\bstruct\s+vtn_ssa_value\b",
            r"\bnir_def\b",
            r"\bnir_deref_instr\b",
        ),
    ),
}


@dataclasses.dataclass(frozen=True)
class Candidate:
    file: str
    decl_line: int
    name_line: int
    name: str
    args: tuple[str, ...]


WRAPPER_MACRO = "MESA_CALL_WITH_LTR_ARGS"
SOURCE_SUFFIXES = (".c", ".h", ".cc", ".cpp")

Tag = dict[str, Any]

IDENTIFIER_PATTERN = re.compile(r"[A-Za-z_]\w*")
CTAGS_COMMAND = (
    "ctags",
    "--output-format=json",
    "--sort=no",
    "--kinds-C=+p",
    "--kinds-C++=+p",
    "--fields=+nS",
    "--extras=-q",
    "-o", "-",
)


def source_files(paths: Iterable[str],
                 excluded_directories: Sequence[str] = ()) -> list[str]:
    files: list[str] = []

    for path in paths:
        if os.path.isfile(path):
            files.append(path)
            continue

        for root, directories, names in os.walk(path):
            directories[:] = [
                directory for directory in directories
                if directory not in excluded_directories
            ]
            for name in names:
                if name.endswith(SOURCE_SUFFIXES):
                    files.append(os.path.join(root, name))

    return sorted(files)


def run_ctags(files: Sequence[str]) -> list[Tag]:
    proc = subprocess.run(CTAGS_COMMAND + ("-L", "-"), input="\n".join(files),
                          text=True, stdout=subprocess.PIPE, check=True)

    tags: list[Tag] = []
    for line in proc.stdout.splitlines():
        tag = json.loads(line)
        if tag.get("_type") == "tag":
            tags.append(tag)
    return tags


def tag_parameters(tag: Tag) -> tuple[str, ...]:
    return split_parameters(tag.get("signature", "()")[1:-1])


def is_untyped_function(tag: Tag) -> bool:
    args = tag_parameters(tag)
    if tag["kind"] != "function" or not args:
        return False
    return all(IDENTIFIER_PATTERN.fullmatch(arg) for arg in args)


def blank_macro_calls(text: str, name: str) -> str:
    pattern = re.compile(r"^[ \t]*" + re.escape(name) + r"\s*\(", re.M)

    for match in pattern.finditer(text):
        level = 0
        for end in range(match.end() - 1, len(text)):
            if text[end] == "(":
                level += 1
            elif text[end] == ")":
                level -= 1
                if level == 0:
                    break

        blank = re.sub(r"[^\n]", " ", text[match.start():end + 1])
        text = text[:match.start()] + blank + text[end + 1:]

    return text


def retag_file(file_name: str, text: str, tags: list[Tag],
               directory: str) -> list[Tag]:
    copy = os.path.join(directory, os.path.basename(file_name))
    blanked_names: set[str] = set()

    while True:
        names = {tag["name"] for tag in tags if is_untyped_function(tag)}
        names -= blanked_names

        blanked = text
        for name in names:
            blanked = blank_macro_calls(blanked, name)
        if blanked == text:
            return tags

        blanked_names |= names
        text = blanked
        with open(copy, "w", encoding="utf-8") as f:
            f.write(text)
        tags = run_ctags([copy])
        for tag in tags:
            tag["path"] = file_name


def declaration_start_line(lines: Sequence[str], name_line: int) -> int:
    line = name_line
    while line > 1:
        prev = lines[line - 2].strip()
        if (not prev or prev.startswith(("#", "//", "/*", "*")) or
                prev.endswith((";", "{", "}", ")", "*/"))):
            break
        line -= 1
    return line


def find_declarations(paths: Iterable[str],
                      excluded_directories: Sequence[str]) -> list[Candidate]:
    files = source_files(paths, excluded_directories)
    if not files:
        return []

    tags_by_file: dict[str, list[Tag]] = {file_name: [] for file_name in files}
    for tag in run_ctags(files):
        tags_by_file[tag["path"]].append(tag)

    candidates: list[Candidate] = []
    with tempfile.TemporaryDirectory() as directory:
        for file_name, tags in tags_by_file.items():
            with open(file_name, encoding="utf-8") as f:
                text = f.read()

            if any(is_untyped_function(tag) for tag in tags):
                tags = retag_file(file_name, text, tags, directory)

            lines = text.split("\n")
            for tag in tags:
                if tag["kind"] not in ("function", "prototype"):
                    continue
                if tag.get("scopeKind", "namespace") != "namespace":
                    continue

                candidates.append(Candidate(
                    file=file_name,
                    decl_line=declaration_start_line(lines, tag["line"]),
                    name_line=tag["line"],
                    name=tag["name"],
                    args=tag_parameters(tag),
                ))

    return candidates


def split_parameters(text: str) -> tuple[str, ...]:
    args: list[str] = []
    current: list[str] = []
    depth = 0

    for ch in text:
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1

        if ch == "," and depth == 0:
            arg = "".join(current).strip()
            if arg:
                args.append(arg)
            current = []
        else:
            current.append(ch)

    arg = "".join(current).strip()
    if arg and arg != "void":
        args.append(arg)

    return tuple(args)


def has_builder_arg(args: Iterable[str], profile: Profile) -> bool:
    return any(re.search(profile.builder_pattern, arg) for arg in args)


def count_operands(args: Iterable[str], profile: Profile) -> int:
    operands = 0

    for arg in args:
        compact = re.sub(r"\s+", " ", arg)
        if re.search(r"\(\s*\*", compact):
            continue

        for pattern in profile.operand_patterns:
            match = re.search(pattern, compact)
            if not match:
                continue

            after = compact[match.end():]
            if after.count("*") == 1 and "[" not in after:
                operands += 1
            break

    return operands


def is_header(file_name: str) -> bool:
    return os.path.splitext(file_name)[1] == ".h"


def wrapper_text(name: str, real_name: str) -> str:
    return f"#define {name}(...) {WRAPPER_MACRO}({real_name}, __VA_ARGS__)\n"


def collect(paths: Iterable[str], profile: Profile) -> list[Candidate]:
    candidates: list[Candidate] = []

    for candidate in find_declarations(paths, profile.excluded_directories):
        if candidate.name.startswith("_"):
            continue
        if not has_builder_arg(candidate.args, profile):
            continue
        if count_operands(candidate.args, profile) < 2:
            continue

        candidates.append(candidate)

    return candidates


def rename_function_line(line: str, name: str, real_name: str) -> str:
    pattern = re.compile(r"\b" + re.escape(name) + r"\s*\(")
    return pattern.sub(real_name + "(", line, count=1)


def comment_start_index(lines: Sequence[str], idx: int) -> int:
    while idx > 0:
        prev = lines[idx - 1].strip()
        if prev.startswith("//"):
            idx -= 1
            continue
        if not prev.endswith("*/"):
            break

        start = idx - 1
        while start > 0 and "/*" not in lines[start]:
            start -= 1
        if not lines[start].lstrip().startswith("/*"):
            break
        idx = start

    return idx


def function_insert_index(lines: Sequence[str], decl_line: int) -> int:
    idx = decl_line - 1
    while idx < len(lines) and not lines[idx].strip():
        idx += 1
    return comment_start_index(lines, idx)


def add_wrapper_insert(inserts: dict[int, list[str]], lines: Sequence[str],
                       idx: int, text: str) -> None:
    entries = inserts.setdefault(idx, [])

    if not entries and idx > 0 and lines[idx - 1].strip():
        entries.append("\n")

    entries.append(text)


def write_file(file_name: str, candidates: Iterable[Candidate],
               header_wrapped_names: set[str]) -> None:
    with open(file_name, encoding="utf-8") as f:
        lines = f.readlines()

    inserts: dict[int, list[str]] = {}
    renamed_lines: dict[int, str] = {}
    macros_added: set[str] = set()

    for candidate in sorted(candidates, key=lambda c: c.decl_line):
        real_name = "_" + candidate.name
        line_idx = candidate.name_line - 1
        renamed_lines[line_idx] = rename_function_line(
            renamed_lines.get(line_idx, lines[line_idx]),
            candidate.name, real_name)

        if candidate.name in macros_added:
            continue
        if is_header(file_name) or candidate.name not in header_wrapped_names:
            add_wrapper_insert(
                inserts, lines,
                function_insert_index(lines, candidate.decl_line),
                wrapper_text(candidate.name, real_name))
            macros_added.add(candidate.name)

    out: list[str] = []
    for idx, line in enumerate(lines):
        out.extend(inserts.get(idx, ()))
        out.append(renamed_lines.get(idx, line))
    out.extend(inserts.get(len(lines), ()))

    with open(file_name, "w", encoding="utf-8") as f:
        f.writelines(out)

    print(f"updated {file_name}")


def write_changes(candidates: Sequence[Candidate]) -> None:
    by_file: dict[str, list[Candidate]] = {}
    for candidate in candidates:
        by_file.setdefault(candidate.file, []).append(candidate)

    header_wrapped_names = {
        candidate.name
        for candidate in candidates
        if is_header(candidate.file)
    }

    for file_name, file_candidates in sorted(by_file.items()):
        write_file(file_name, file_candidates, header_wrapped_names)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--profile",
        choices=sorted(PROFILES),
        help="profile to process (default: all profiles)",
    )
    parser.add_argument("paths", nargs="*")
    args = parser.parse_args()

    profile_names = (args.profile,) if args.profile else PROFILES
    for profile_name in profile_names:
        profile = PROFILES[profile_name]
        write_changes(collect(args.paths or profile.default_paths, profile))


if __name__ == "__main__":
    main()
