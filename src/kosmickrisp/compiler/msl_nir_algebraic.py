# Copyright 2025 LunarG, Inc.
# Copyright 2025 Google LLC
# Copyright 2022 Alyssa Rosenzweig
# Copyright 2021 Collabora, Ltd.
# Copyright 2016 Intel Corporation
# SPDX-License-Identifier: MIT

import argparse
import sys
import math

a = 'a'
b = 'b'
c = 'c'

lower = [
  # Based on the VIR lowering
  (('f2f16_rtz', 'a@32'),
   ('bcsel', ('flt', ('fabs', a), ('fabs', ('f2f32', ('f2f16_rtne', a)))),
    ('isub', ('f2f16_rtne', a), 1), ('f2f16_rtne', a))),

  # Handle imod behavior with negative values using lowering
  (('imod', a, b),
   ('bcsel', ('ior', ('ieq', ('irem', a, b), 0), ('ieq', ('isign', a), ('isign', b))),
    ('irem', a, b), ('iadd', ('irem', a, b), b))),

  # Subtract a sum from a constant instead of its terms one by one. Shaders
  # rebuild the z of a unit vector with sqrt(1 - x * x - y * y): with x = 1
  # and the smallest y a 16-bit UNORM can hold, only the grouped form gives 0.
  # The other one is a little below 0 and its square root a NAN. The
  # subtraction is exact, or Metal's backend splits the sum again.
  (('~fadd', ('~fadd', '#a', ('fneg', b)), ('fneg', c)),
   ('!fadd', a, ('!fneg', ('fadd', b, c)))),
]



def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('-p', '--import-path', required=True)
    args = parser.parse_args()
    sys.path.insert(0, args.import_path)
    run()

def run():
    import nir_algebraic  # pylint: disable=import-error

    print('#include "msl_private.h"')

    print(nir_algebraic.AlgebraicPass("msl_nir_lower_algebraic_late", lower).render())

if __name__ == '__main__':
    main()
