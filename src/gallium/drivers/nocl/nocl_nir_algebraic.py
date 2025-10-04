# Copyright © 2025 Karol Herbst
# SPDX-License-Identifier: MIT

import argparse
import sys

a = 'a'
b = 'b'
c = 'c'
s = 's'

late_algebraic = [
    (('ior@32', ('iand', a, b), ('iand', ('inot', a), c)), ('bitfield_select', a, b, c)),
    (('iadd@32', ('iand', a, b), ('iand', ('inot', a), c)), ('bitfield_select', a, b, c)),
    (('ixor@32', ('iand', a, b), ('iand', ('inot', a), c)), ('bitfield_select', a, b, c)),
    (('ixor@32', ('iand', a, ('ixor', b, c)), c), ('bitfield_select', a, b, c)),

    (('fcsel', ('sge', a, 0), b, c), ('fcsel_ge', a, b, c)),
    (('fcsel', ('sge', 0, a), b, c), ('fcsel_ge', ('fneg', a), b, c)),
    (('bcsel', ('ilt', 'a@32', 0), 'b@32', 'c@32'), ('i32csel_ge', a, c, b)),
    (('bcsel', ('ige', 'a@32', 0), 'b@32', 'c@32'), ('i32csel_ge', a, b, c)),
    (('bcsel', ('fge', 'a@32', 0), 'b@32', 'c@32'), ('fcsel_ge', a, b, c)),
    (('bcsel', ('fge', 0, 'a@32'), 'b@32', 'c@32'), ('fcsel_ge', ('fneg', a), b, c)),
]

late_algebraic_lowering = [
    (('b2i8', a), ('u2u8', ('b2i16', a))),
]

for bit_size in [16, 32, 64]:
    late_algebraic_lowering += [
        ((f'ishl@{bit_size}', a, b), ('ishl', a, ('iand', b, bit_size - 1))),
        ((f'ishr@{bit_size}', a, b), ('ishr', a, ('iand', b, bit_size - 1))),
        ((f'ushr@{bit_size}', a, b), ('ushr', a, ('iand', b, bit_size - 1))),
    ]

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--out', required=True, help='Output file.')
    parser.add_argument('-p', '--import-path', required=True)
    args = parser.parse_args()
    sys.path.insert(0, args.import_path)

    import nir_algebraic  # pylint: disable=import-error

    try:
        with open(args.out, 'w', encoding='utf-8') as f:
            f.write('#include "nocl_private.h"')
            f.write(nir_algebraic.AlgebraicPass(
                "nocl_nir_opt_algebraic_late",
                late_algebraic,
                [
                    ("const struct nocl_screen *", "nocl"),
                ]).render())
            f.write(nir_algebraic.AlgebraicPass(
                "nocl_nir_lower_algebraic_late",
                late_algebraic_lowering,
                [
                    ("const struct nocl_screen *", "nocl"),
                ]).render())
    except Exception:
        sys.exit(1)

if __name__ == '__main__':
    main()
