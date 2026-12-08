# Copyright © 2026 Igalia, S.L.
# SPDX-License-Identifier: MIT
"""Generates the table of NIR ALU opcode hardware test cases.

Each case is one (opcode, unsized bit size) pair.  Rather than emitting every
test vector (which would be tens of megabytes of tables), we emit a set of
candidate values for each source component ("slot"), and the runtime expands
them into vectors: the full cross product when it's small enough, otherwise a
deterministic sample of it.

The generic value sets are boundary values for the slot's bit size plus a few
random values.  Opcodes whose interesting behavior lives in a narrow range of
some source (shift counts, bitfield offsets, byte indices) get custom sets
from CUSTOM_SETS below.
"""

import argparse
import os
import random
import re
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
from nir_opcodes import opcodes, type_has_size, type_size, type_base_type  # noqa: E402

# Suffixes of opcodes that are only produced by (and only expected to be
# supported by) one backend.  A backend opts in to running them by listing the
# vendor.
VENDORS = ['agx', 'amd', 'dxil', 'etna', 'intel', 'ir3', 'nv', 'pan', 'pco',
           'v3d', 'vc4']
VENDOR_RE = re.compile(r'_(' + '|'.join(VENDORS) + r')$')

# Opcodes that are only produced by some backends, in their own libraries
# rather than by NIR passes, for opcodes without a vendor suffix or whose
# suffix names more than the backends that handle them.
VENDOR_OPS = {
    # libagx and usclib (OpenCL)
    'interleave': ['agx', 'pco'],
    # Conversions to 1-bit integers, which only DXIL (with its i1 type) has.
    'b2i1': ['dxil'],
    'i2i1': ['dxil'],
    'u2u1': ['dxil'],
    # ac_nir_lower_ps_late's fragment output packing
    'pack_sint_2x16': ['amd'],
    'pack_uint_2x16': ['amd'],
    # 64-bit address math built from 32-bit halves by pco/pvr lowering.
    'uadd64_32': ['pco'],
    'umad64_32': ['pco'],
    # Only made by nir_lower_int64's lowering of 64-bit imad, which only
    # NAK's image address lowering creates.
    'umad_2x32_64': ['nak'],
    # Integer _intel opcodes that only jay's algebraic passes create and only
    # jay handles; brw doesn't.
    'isub_sat_intel': ['jay'],
    'imad_32x16_intel': ['jay'],
    'umad_32x16_intel': ['jay'],
    'ishl_intel': ['jay'],
    'ishr_intel': ['jay'],
    'ushr_intel': ['jay'],
}

# Opcodes with integer-typed sources/destinations that actually implement
# floating-point math on the bits (bfloat16).  Skipped along with the
# float-typed opcodes.
FLOAT_BITS_RE = re.compile(r'^bf(dot|fma|mul)')

# Unsized integer opcodes that are meaningful on 1-bit (boolean) values.
BIT1_OPS = {'iand', 'ior', 'ixor', 'inot', 'ieq', 'ine', 'mov', 'bcsel',
            'vec2', 'vec3', 'vec4', 'vec5', 'vec8', 'vec16'}

INT_SIZES = [8, 16, 32, 64]

# Per-opcode restrictions on the unsized bit size that nir_validate enforces
# beyond nir_opcodes.py's types.
VALID_SIZES = {
    'ufind_msb': [32, 64],
    'ufind_msb_rev': [32, 64],
    # Narrowing must use u2uN.
    'i2i8': [1, 8],
    'i2i16': [1, 8, 16],
    'i2i32': [1, 8, 16, 32],
    # Not validation, but a 16-bit field of an 8-bit value is always poison.
    'extract_u16': [16, 32, 64],
    'extract_i16': [16, 32, 64],
    'insert_u16': [16, 32, 64],
    # Not validation, but amul only comes from address calculations, which
    # are 32-bit unless they're 64-bit pointer math in a deref chain, which
    # nir_lower_amul() turns into imul.
    'amul': [32],
    # Not validation, but udiv_aligned_4 only comes from address
    # calculations, which are never 8-bit.
    'udiv_aligned_4': [16, 32, 64],
}


def mask(bits):
    return (1 << bits) - 1


def generic_values(bits):
    """Boundary values for an integer of the given size, as raw unsigned.

    The random values are seeded by the bit size alone, so that every slot of
    a given size shares one table.
    """
    rng = random.Random(bits)
    if bits == 1:
        return [0, 1]
    m = mask(bits)
    vals = [
        0, 1, m, m - 1, 2, 3,
        # Every byte and nibble distinct (and almost all nonzero), so that
        # using the wrong half or byte of a value changes the result.  The
        # first is negative at every size below 64 bits and the second
        # positive, the other way around at 64.  They come early so that
        # they're in the enumerated part for cases with many sources.
        0x0123456789abcdef & m,
        0xf6e5d4c34b5a6978 & m,
        1 << (bits - 1),            # INT_MIN
        (1 << (bits - 1)) - 1,      # INT_MAX
        (1 << (bits - 1)) + 1,      # INT_MIN + 1
        7, m - 6,                   # small odd values of either sign
        0x5555555555555555 & m,
        0xaaaaaaaaaaaaaaaa & m,
        1 << (bits // 2),
        (1 << (bits // 2)) - 1,
    ]
    # Boundaries of the narrower types, both zero- and sign-extended, which
    # catch backends that compute in a narrower width or don't extend
    # correctly.
    for b in (8, 16, 24, 32):
        if b < bits:
            vals += [mask(b), 1 << b, mask(b - 1), 1 << (b - 1),
                     -(1 << (b - 1)), -(1 << (b - 1)) - 1, -(1 << b)]
    vals += [rng.getrandbits(bits) for _ in range(4)]
    return dedup([v & m for v in vals])


def dedup(vals):
    seen = set()
    out = []
    for v in vals:
        if v not in seen:
            seen.add(v)
            out.append(v)
    return out


# Custom value sets, called as f(slot_bits, bit_size) where slot_bits is the
# size of the source being generated and bit_size is the case's unsized bit
# size (0 if the opcode has no unsized types).

def shift_counts(slot_bits, bit_size):
    """uint32 shift counts: every in-range count, plus out-of-range ones that
    the opcodes define by masking."""
    return dedup(list(range(0, bit_size + 2)) +
                 [31, 32, 33, 63, 64, 65, 0x7fffffff, 0x80000000, 0xffffffff])


def bitfield_args(slot_bits, bit_size):
    """int32 bitfield offsets/counts for the unsized-base opcodes: in-range
    values, plus negative and too-large ones (which those opcodes poison)."""
    return dedup(list(range(0, min(bit_size or 32, 32) + 1)) +
                 [33, mask(32), 0x7fffffff, 0x80000000])


def bitfield32_args(slot_bits, bit_size):
    """Like bitfield_args, for opcodes with an int32 base."""
    return bitfield_args(slot_bits, 32)


def byte_index(width):
    """Every index of a width-bit field in the base, plus one out-of-range
    index (which is poison)."""
    return lambda slot_bits, bit_size: list(range(0, bit_size // width + 1))


def divisors(slot_bits, bit_size):
    m = mask(slot_bits)
    vals = [1, 2, 3, 7, 0x10, 1 << (slot_bits - 2), m, m - 1, m - 2, m - 6,
            -0x10, 0]
    return dedup([v & m for v in vals] + generic_values(slot_bits))


def u24_values(slot_bits, bit_size):
    vals = [0x7fffff, 0x800000, 0xffffff, 0x1000000, 0xff800000, 0xff7fffff]
    return dedup([v & mask(slot_bits) for v in vals] +
                 generic_values(slot_bits))


def aligned4(slot_bits, bit_size):
    g = generic_values(slot_bits)
    return dedup([v & ~3 & mask(slot_bits) for v in g] + g)


def small_products(slot_bits, bit_size):
    """amul's result is undefined on overflow of the address it computes,
    which allows backends to use a 24-bit multiply.  Keep the operands small
    enough that the product fits in 24 signed bits."""
    m = mask(slot_bits)
    vals = [0, 1, 2, 3, 7, 0x7ff, 0x400, -1, -2, -7, -0x800, -0x401]
    return dedup([v & m for v in vals])


# opcode -> {src index: value set function}
CUSTOM_SETS = {
    'ishl': {1: shift_counts},
    'ishr': {1: shift_counts},
    'ushr': {1: shift_counts},
    'urol': {1: shift_counts},
    'uror': {1: shift_counts},
    'bitnz': {1: shift_counts},
    'bitz': {1: shift_counts},
    'shfr': {2: shift_counts},
    'ibfe': {1: bitfield32_args, 2: bitfield32_args},
    'ubfe': {1: bitfield32_args, 2: bitfield32_args},
    'ibitfield_extract': {1: bitfield_args, 2: bitfield_args},
    'ubitfield_extract': {1: bitfield_args, 2: bitfield_args},
    'bitfield_insert': {2: bitfield32_args, 3: bitfield32_args},
    'bfm': {0: bitfield32_args, 1: bitfield32_args},
    'extract_u8': {1: byte_index(8)},
    'extract_i8': {1: byte_index(8)},
    'extract_u16': {1: byte_index(16)},
    'extract_i16': {1: byte_index(16)},
    'insert_u8': {1: byte_index(8)},
    'insert_u16': {1: byte_index(16)},
    'idiv': {1: divisors},
    'udiv': {1: divisors},
    'imod': {1: divisors},
    'irem': {1: divisors},
    'umod': {1: divisors},
    'udiv_aligned_4': {0: aligned4},
    'imul24': {0: u24_values, 1: u24_values},
    'umul24': {0: u24_values, 1: u24_values},
    'umad24': {0: u24_values, 1: u24_values},
    'imul24_relaxed': {0: u24_values, 1: u24_values},
    'umul24_relaxed': {0: u24_values, 1: u24_values},
    'umad24_relaxed': {0: u24_values, 1: u24_values},
    'imad24_ir3': {0: u24_values, 1: u24_values},
    'amul': {0: small_products, 1: small_products},
}


# Sources that NIR only ever produces as constants, and that lowering passes
# assume are constant (e.g. nir_lower_int64's lower_extract()).  These are
# tested with one shader per distinct value, using immediates.
CONST_SRCS = {
    'extract_u8': [1],
    'extract_i8': [1],
    'extract_u16': [1],
    'extract_i16': [1],
    'insert_u8': [1],
    'insert_u16': [1],
}


def is_skipped_float(op):
    types = [op.output_type] + op.input_types
    return (any(type_base_type(t) == 'float' for t in types) or
            FLOAT_BITS_RE.match(op.name) is not None)


def unsized_sizes(op):
    """The bit sizes to test for the op's unsized types, or [0] if it has
    none."""
    types = [op.output_type] + op.input_types
    unsized = [t for t in types if not type_has_size(t)]
    if not unsized:
        return [0]
    base = {type_base_type(t) for t in unsized}
    if base == {'bool'}:
        return [1, 32]
    assert 'bool' not in base, op.name
    sizes = list(INT_SIZES)
    if op.name in BIT1_OPS:
        sizes = [1] + sizes
    if op.name in VALID_SIZES:
        sizes = [s for s in sizes if s in VALID_SIZES[op.name]]
    return sizes


def slot_bits(t, bit_size):
    return type_size(t) if type_has_size(t) else bit_size


def slot_values(op, src, t, bit_size):
    bits = slot_bits(t, bit_size)
    if type_base_type(t) == 'bool':
        # Only canonical booleans are valid NIR values.
        return [0, 1] if bits == 1 else [0, mask(bits)]
    custom = CUSTOM_SETS.get(op.name, {}).get(src)
    if custom:
        return [v & mask(bits) for v in custom(bits, bit_size)]
    return generic_values(bits)


class Case:
    def __init__(self, op, bit_size):
        self.op = op
        self.bit_size = bit_size
        m = VENDOR_RE.search(op.name)
        self.vendors = VENDOR_OPS.get(op.name, [m.group(1)] if m else [])
        self.name = op.name + ('@{}'.format(bit_size) if bit_size else '')
        # Booleans are either 1-bit or (after nir_lower_bool_to_int32)
        # 32-bit throughout a shader, so cases using one kind are only run
        # on backends using that kind.
        self.bool_size = 0
        for t in [op.output_type] + op.input_types:
            if type_base_type(t) == 'bool':
                self.bool_size = slot_bits(t, bit_size)
        self.slots = []
        self.const_slots = 0
        for i, t in enumerate(op.input_types):
            ncomp = op.input_sizes[i] if op.input_sizes[i] else 1
            for _ in range(ncomp):
                if i in CONST_SRCS.get(op.name, []):
                    self.const_slots |= 1 << len(self.slots)
                self.slots.append(slot_values(op, i, t, bit_size))


def all_cases():
    cases = []
    for name, op in sorted(opcodes.items()):
        if is_skipped_float(op):
            continue
        for bit_size in unsized_sizes(op):
            cases.append(Case(op, bit_size))
    return cases


TEMPLATE = """\
/* Generated by nir_optest_cases.py.  Do not edit. */

#include "nir_optest.h"

% for i, s in enumerate(sets):
static const uint64_t set${i}[] = {
% for chunk in chunks(s, 4):
   ${', '.join('0x{:x}ull'.format(v) for v in chunk)},
% endfor
};
% endfor

const struct nir_optest_case nir_optest_cases[] = {
% for c in cases:
   {
      .name = "${c.name}",
      .op = nir_op_${c.op.name},
      .bit_size = ${c.bit_size},
      .vendors = ${'(const char *const[]){' + ''.join('"{}", '.format(v) for v in c.vendors) + 'NULL}' if c.vendors else 'NULL'},
      .bool_size = ${c.bool_size},
      .num_slots = ${len(c.slots)},
      .const_slots = ${hex(c.const_slots)},
      .slots = {
% for s in c.slots:
         { ${len(s)}, set${set_index[tuple(s)]} },
% endfor
      },
   },
% endfor
};

const unsigned nir_optest_num_cases = ${len(cases)};
"""


def chunks(lst, n):
    for i in range(0, len(lst), n):
        yield lst[i:i + n]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--out', required=True)
    args = parser.parse_args()

    from mako.template import Template
    cases = all_cases()
    sets = []
    set_index = {}
    for c in cases:
        assert len(c.slots) <= 32, c.name
        for s in c.slots:
            if tuple(s) not in set_index:
                set_index[tuple(s)] = len(sets)
                sets.append(s)
    with open(args.out, 'w', encoding='utf-8') as f:
        f.write(Template(TEMPLATE).render(cases=cases, sets=sets,
                                          set_index=set_index,
                                          chunks=chunks))


if __name__ == '__main__':
    main()
