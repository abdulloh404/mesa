#!/usr/bin/python3
#
# Copyright © 2026 Igalia, S.L.
#
# SPDX-License-Identifier: MIT

"""Generate C header defines from etnaviv rules-ng-ng XML register definitions."""

import xml.etree.ElementTree as ET
import sys
import os
import argparse
import datetime

NS = '{http://nouveau.freedesktop.org/}'

# Global state populated during parsing
enums = {}          # name -> [(value_name, value_int), ...]
bitsets = {}        # name -> {"inline": bool, "fields": [...]}
file_items = {}     # filename -> [item, ...] ordered list
imported_files = []  # ordered list of all parsed files (for header comment)


def parse_int(s):
    """Parse an integer from a string (hex 0x... or decimal)."""
    if s is None:
        return None
    s = s.strip()
    if s.startswith('0x') or s.startswith('0X'):
        return int(s, 16)
    return int(s)


def collect_values(elem):
    """Collect (name, int_value) pairs from <value> children of an element."""
    values = []
    for child in elem:
        if child.tag == NS + 'value':
            vv = child.get('value')
            if vv is not None:
                values.append((child.get('name'), parse_int(vv)))
    return values


def parse_bitfield(elem):
    """Parse a <bitfield> element into a dict."""
    high = parse_int(elem.get('high'))
    low = parse_int(elem.get('low'))
    pos = parse_int(elem.get('pos'))
    if pos is not None:
        high = low = pos
    return {
        "name": elem.get('name'),
        "high": high,
        "low": low,
        "type": elem.get('type'),
        "shr": parse_int(elem.get('shr')),
        "values": collect_values(elem),
    }


def parse_enum_elem(elem):
    """Parse an <enum> element into the global enums dict."""
    name = elem.get('name')
    inline = elem.get('inline') == 'yes'
    enums[name] = {"inline": inline, "values": collect_values(elem)}


def parse_bitset_elem(elem):
    """Parse a <bitset> element into the global bitsets dict."""
    name = elem.get('name')
    inline = elem.get('inline') == 'yes'
    fields = []
    for child in elem:
        if child.tag == NS + 'bitfield':
            fields.append(parse_bitfield(child))
    bitsets[name] = {"inline": inline, "fields": fields}


def parse_children(elem, items, prefix_parts, base_offset, index_strides):
    """Parse children of a domain, stripe, or array element."""
    for child in elem:
        tag = child.tag
        if tag == NS + 'stripe':
            parse_stripe(child, items, prefix_parts,
                         base_offset, index_strides)
        elif tag == NS + 'reg32':
            parse_reg(child, items, prefix_parts, base_offset, index_strides)
        elif tag == NS + 'array':
            parse_array(child, items, prefix_parts, base_offset, index_strides)
        elif tag == NS + 'enum':
            parse_enum_elem(child)
            items.append(("enum", child.get('name')))
        elif tag == NS + 'bitset':
            parse_bitset_elem(child)
            if child.get('inline') != 'yes':
                items.append(("bitset_standalone", child.get('name')))


def parse_stripe(elem, items, prefix_parts, base_offset, index_strides):
    """Parse a <stripe> element."""
    name = elem.get('name')
    offset = parse_int(elem.get('offset')) or 0
    stride = parse_int(elem.get('stride'))
    length = parse_int(elem.get('length'))

    new_prefix = prefix_parts + ([name] if name else [])
    new_base = base_offset + offset

    if stride and length:
        new_strides = index_strides + [stride]
    else:
        new_strides = index_strides
        stride = None
        length = None

    if name:
        items.append(("stripe_header", {
            "name": "_".join(new_prefix),
            "offset": new_base,
            "stride": stride,
            "length": length,
            "index_strides": new_strides,
        }))

    parse_children(elem, items, new_prefix, new_base, new_strides)


def parse_array(elem, items, prefix_parts, base_offset, index_strides):
    """Parse an <array> element. Arrays reset the index stride list."""
    name = elem.get('name')
    offset = parse_int(elem.get('offset')) or 0
    stride = parse_int(elem.get('stride'))
    length = parse_int(elem.get('length'))

    new_prefix = prefix_parts + [name]
    new_base = base_offset + offset
    full_name = "_".join(new_prefix)

    # Arrays RESET index strides to just their own
    new_strides = [stride]

    items.append(("stripe_header", {
        "name": full_name,
        "offset": new_base,
        "stride": stride,
        "length": length,
        "index_strides": new_strides,
    }))

    parse_children(elem, items, new_prefix, new_base, new_strides)


def parse_reg(elem, items, prefix_parts, base_offset, index_strides):
    """Parse a <reg32> element."""
    name = elem.get('name')
    offset = parse_int(elem.get('offset')) or 0
    stride = parse_int(elem.get('stride'))
    length = parse_int(elem.get('length'))

    # Default stride for reg32 when length is set but stride is not
    if length and not stride:
        stride = 4

    # Register may add its own index
    reg_strides = (index_strides + [stride]
                   if (stride and length) else index_strides)

    # Collect inline fields
    fields = [parse_bitfield(child) for child in elem
              if child.tag == NS + 'bitfield']

    items.append(("reg", {
        "name": "_".join(prefix_parts + [name]),
        "offset": base_offset + offset,
        "stride": stride if length else None,
        "length": length,
        "type": elem.get('type'),
        "shr": parse_int(elem.get('shr')),
        "fields": fields,
        "values": collect_values(elem),
        "index_strides": reg_strides,
    }))


def parse_file(filename, rnn_path, imported_set):
    """Parse an XML file and its imports recursively."""
    if filename in imported_set:
        return
    imported_set.add(filename)
    imported_files.append(filename)

    tree = ET.parse(os.path.join(rnn_path, filename))
    root = tree.getroot()

    items = []

    for elem in root:
        tag = elem.tag
        if tag == NS + 'import':
            parse_file(elem.get('file'), rnn_path, imported_set)
        elif tag == NS + 'enum':
            parse_enum_elem(elem)
            items.append(("enum", elem.get('name')))
        elif tag == NS + 'bitset':
            parse_bitset_elem(elem)
            if elem.get('inline') != 'yes':
                items.append(("bitset_standalone", elem.get('name')))
        elif tag == NS + 'domain':
            domain_name = elem.get('name')
            prefix = [domain_name] if domain_name else []
            # Skip empty domains (e.g. <domain name="VIVS"/>)
            if any(c.tag not in (NS + 'doc', NS + 'brief') for c in elem):
                parse_children(elem, items, prefix, 0, [])

    file_items[filename] = items


def parse_copyright(rnn_path):
    """Parse copyright.xml for header boilerplate."""
    filepath = os.path.join(rnn_path, 'copyright.xml')
    if not os.path.exists(filepath):
        return None, None, []

    tree = ET.parse(filepath)
    root = tree.getroot()

    year = None
    authors = []
    license_text = None

    for elem in root:
        if elem.tag == NS + 'copyright':
            year = elem.get('year')
            for child in elem:
                if child.tag == NS + 'author':
                    authors.append((child.get('name'), child.get('email')))
                elif child.tag == NS + 'license':
                    license_text = (child.text or '').strip()

    return year, license_text, authors


def tab_to(name, value):
    """Print a #define with tab-aligned value (target column ~56)."""
    col = len(name)
    tab_count = max(1, (56 - col + 7) // 8)
    print(name + '\t' * tab_count + value)


def emit_address(name, offset, index_strides):
    """Emit an address define, with index parameters if needed."""
    if not index_strides:
        tab_to("#define %s" % name, "0x%08x" % offset)
    else:
        params = ", ".join("i%d" % i for i in range(len(index_strides)))
        parts = ["0x%08x" % offset]
        for i, s in enumerate(index_strides):
            parts.append("0x%x*(i%d)" % (s, i))
        formula = " + ".join(parts)
        tab_to("#define %s(%s)" % (name, params), "(%s)" % formula)


def emit_field(reg_name, field):
    """Emit defines for a single bitfield under a register/bitset name."""
    fname = field["name"]
    high = field["high"]
    low = field["low"]
    shr = field.get("shr")
    values = field.get("values", [])

    if not fname:
        return

    full = "%s_%s" % (reg_name, fname)
    is_single_bit = (high == low)

    ftype = field.get("type")
    if is_single_bit and not values and not ftype:
        tab_to("#define %s" % full, "0x%08x" % (1 << low))
    else:
        mask_val = ((2 << high) - 1) & ~((1 << low) - 1)
        tab_to("#define %s__MASK" % full, "0x%08x" % mask_val)
        tab_to("#define %s__SHIFT" % full, "%d" % low)
        if not values:
            tab_to("#define %s(x)" % full,
                   "(((x) << %s__SHIFT) & %s__MASK)" % (full, full))
        if shr:
            tab_to("#define %s__SHR" % full, "%d" % shr)

    for vname, vval in values:
        tab_to("#define %s_%s" % (full, vname), "0x%08x" % (vval << low))


def emit_enum(enum_name):
    """Emit defines for an enum's values."""
    e = enums.get(enum_name)
    if not e or e["inline"]:
        return
    for vname, vval in e["values"]:
        tab_to("#define %s_%s" % (enum_name, vname), "0x%08x" % vval)


def emit_bitset_standalone(bs_name):
    """Emit defines for a non-inline bitset's fields."""
    bs = bitsets.get(bs_name)
    if not bs:
        return
    for field in bs["fields"]:
        emit_field(bs_name, field)


def emit_stripe_header(sh):
    """Emit defines for a stripe/array header."""
    name = sh["name"]
    offset = sh["offset"]
    stride = sh["stride"]
    length = sh["length"]

    if stride and length:
        emit_address(name, offset, sh["index_strides"])
        tab_to("#define %s__ESIZE" % name, "0x%08x" % stride)
        tab_to("#define %s__LEN" % name, "0x%08x" % length)
    else:
        tab_to("#define %s" % name, "0x%08x" % offset)


def get_reg_fields(reg):
    """Get fields for a register, resolving inline bitset types."""
    fields = reg["fields"]
    rtype = reg.get("type")

    if not fields and rtype and rtype in bitsets:
        bs = bitsets[rtype]
        if bs["inline"]:
            fields = bs["fields"]

    return fields


def emit_reg(reg):
    """Emit all defines for a register."""
    name = reg["name"]
    offset = reg["offset"]
    stride = reg["stride"]
    length = reg["length"]

    emit_address(name, offset, reg["index_strides"])

    if stride and length:
        tab_to("#define %s__ESIZE" % name, "0x%08x" % stride)
        tab_to("#define %s__LEN" % name, "0x%08x" % length)

    for vname, vval in reg.get("values", []):
        tab_to("#define %s_%s" % (name, vname), "0x%08x" % vval)

    for field in get_reg_fields(reg):
        emit_field(name, field)


def emit_file(target_xml, rnn_path):
    """Emit the complete C header file for a target XML."""
    items = file_items.get(target_xml, [])

    # Copyright info
    year, license_text, authors = parse_copyright(rnn_path)
    current_year = datetime.datetime.now().year

    print("#pragma once")
    print()
    print("/* Autogenerated file, DO NOT EDIT manually! */")
    print()
    print("/*")

    # File listing
    max_name = max((len(f) for f in imported_files), default=0)
    print("The rules-ng-ng source files this header was generated from are:")
    for fname in imported_files:
        fpath = os.path.join(rnn_path, fname)
        try:
            fsize = os.path.getsize(fpath)
            fmtime = datetime.datetime.fromtimestamp(os.path.getmtime(fpath))
            fdate = fmtime.strftime('%Y-%m-%d %H:%M:%S')
        except OSError:
            fsize = 0
            fdate = "unknown"
        padding = ' ' * (max_name - len(fname))
        print("- %s%s (%7d bytes, from %s)" % (fname, padding, fsize, fdate))
    print()

    if year and authors:
        print("Copyright (C) %s-%d by the following authors:"
              % (year, current_year))
        for aname, aemail in authors:
            print("- %s <%s>" % (aname, aemail))
        print()

    if license_text:
        print(license_text)

    print("*/")
    print()

    # Emit all items for the target file
    for item_type, item_data in items:
        if item_type == "enum":
            emit_enum(item_data)
        elif item_type == "bitset_standalone":
            emit_bitset_standalone(item_data)
        elif item_type == "stripe_header":
            print()
            emit_stripe_header(item_data)
        elif item_type == "reg":
            print()
            emit_reg(item_data)


def validate_xml(xml_path, rnn_path):
    """Validate an XML file against the rules-ng-ng XSD schema."""
    try:
        from lxml import etree
    except ImportError:
        print("WARNING: lxml not installed, skipping XML validation",
              file=sys.stderr)
        return

    schema_path = os.path.join(rnn_path, 'rules-ng.xsd')
    try:
        schema = etree.XMLSchema(etree.parse(schema_path))
        doc = etree.parse(xml_path)
    except (etree.XMLSyntaxError, OSError) as e:
        raise SystemExit("XML validation error: %s" % e)
    if not schema.validate(doc):
        for err in schema.error_log:
            print(err, file=sys.stderr)
        raise SystemExit("XML validation failed: %s" % xml_path)


def main():
    parser = argparse.ArgumentParser(
        description='Generate C header defines from etnaviv rules-ng-ng XML')
    parser.add_argument('--rnn', type=str, required=True,
                        help='Path to directory containing XML files')
    parser.add_argument('--xml', type=str, required=True,
                        help='Target XML file to generate header for')
    parser.add_argument('--validate', default=False, action='store_true',
                        help='Validate XML against rules-ng.xsd schema')
    parser.add_argument('--no-validate', dest='validate',
                        action='store_false')

    subparsers = parser.add_subparsers(dest='command')
    subparsers.required = True
    subparsers.add_parser('c-defines')

    args = parser.parse_args()

    if args.validate:
        validate_xml(args.xml, args.rnn)

    target_xml = os.path.basename(args.xml)
    imported_set = set()
    # Always parse common files for shared type definitions (enums, bitsets)
    for dep in ['common.xml', 'common_3d.xml']:
        dep_path = os.path.join(args.rnn, dep)
        if os.path.exists(dep_path):
            parse_file(dep, args.rnn, imported_set)
    parse_file(target_xml, args.rnn, imported_set)
    emit_file(target_xml, args.rnn)


if __name__ == '__main__':
    main()
