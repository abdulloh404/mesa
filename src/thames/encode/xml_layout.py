#!/usr/bin/env python3
# Copyright 2025 Texas Instruments Incorporated
# SPDX-License-Identifier: MIT

"""XML layout helpers for instruction encoders."""

from __future__ import annotations

import os
import xml.etree.ElementTree as ET
from typing import Dict, Iterable, Tuple

_XML_TREE: ET.ElementTree | None = None
_XML_PATH: str | None = None


def default_xml_path() -> str:
    return os.path.abspath(os.path.join(os.path.dirname(__file__), '..', 'isa'))


def _normalize_text(value: str | None) -> str:
    return (value or '').strip()


def _elements_equal(left: ET.Element, right: ET.Element) -> bool:
    if left.tag != right.tag or left.attrib != right.attrib:
        return False
    if _normalize_text(left.text) != _normalize_text(right.text):
        return False
    if len(left) != len(right):
        return False
    for left_child, right_child in zip(left, right):
        if not _elements_equal(left_child, right_child):
            return False
    return True


def _clone_element(element: ET.Element) -> ET.Element:
    return ET.fromstring(ET.tostring(element, encoding='unicode'))


def _collect_xml_paths(xml_path: str) -> list[str]:
    if os.path.isdir(xml_path):
        paths = [
            os.path.join(xml_path, name)
            for name in sorted(os.listdir(xml_path))
            if name.lower().endswith('.xml')
        ]
        return [path for path in paths if os.path.isfile(path)]
    return [xml_path]


def _load_xml_tree(xml_path: str) -> ET.ElementTree:
    xml_paths = _collect_xml_paths(xml_path)
    if not xml_paths:
        raise FileNotFoundError(xml_path)

    if len(xml_paths) == 1:
        return ET.parse(xml_paths[0])

    merged_root = ET.Element('isa')
    enums_by_name: dict[str, ET.Element] = {}
    ins_names: set[str] = set()

    for path in xml_paths:
        tree = ET.parse(path)
        root = tree.getroot()
        for child in list(root):
            if child.tag == 'enum':
                enum_name = child.get('name')
                if enum_name:
                    if enum_name in enums_by_name:
                        if not _elements_equal(enums_by_name[enum_name], child):
                            raise ValueError(f'Conflicting enum definition for {enum_name} in {path}')
                        continue
                    enums_by_name[enum_name] = child
            if child.tag == 'ins':
                ins_name = child.get('name')
                if ins_name and ins_name in ins_names:
                    raise ValueError(f'Duplicate instruction definition for {ins_name} in {path}')
                if ins_name:
                    ins_names.add(ins_name)
            merged_root.append(_clone_element(child))

    return ET.ElementTree(merged_root)


def load_xml_root(xml_path: str | None = None) -> ET.Element:
    global _XML_TREE, _XML_PATH
    if xml_path is None:
        xml_path = default_xml_path()
    if not os.path.exists(xml_path):
        raise FileNotFoundError(xml_path)

    if _XML_TREE is None or _XML_PATH != xml_path:
        _XML_TREE = _load_xml_tree(xml_path)
        _XML_PATH = xml_path

    return _XML_TREE.getroot()


def load_ins_mods(
    ins_name: str,
    xml_path: str | None = None,
    required_mods: Iterable[str] | None = None,
) -> Dict[str, Tuple[int, int]]:
    root = load_xml_root(xml_path)
    nodes = [ins for ins in root.findall('.//ins') if ins.get('name') == ins_name]
    if not nodes:
        raise ValueError(f'XML missing <ins name="{ins_name}"> entry')

    ins = nodes[0]
    mods: Dict[str, Tuple[int, int]] = {}
    for mod in ins.findall('./mod'):
        name = mod.get('name')
        start = mod.get('start')
        size = mod.get('size')
        if name and start and size:
            mods[name] = (int(start), int(size))

    if required_mods:
        missing = set(required_mods) - set(mods.keys())
        if missing:
            raise ValueError(f'{ins_name} entry missing required mods: {sorted(missing)}')

    return mods


def build_encoding(mods: Dict[str, Tuple[int, int]], values: Dict[str, int]) -> int:
    encoding = 0
    for name, value in values.items():
        if name not in mods:
            raise KeyError(f'Unknown mod field: {name}')
        start, size = mods[name]
        mask = (1 << size) - 1
        encoding |= (value & mask) << start
    return encoding