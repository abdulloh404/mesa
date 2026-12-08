/*
 * Copyright © 2026 Igalia, S.L.
 * SPDX-License-Identifier: MIT
 */

#include "ir3_optest.h"

#include "ir3/ir3_compiler.h"
#include "util/macros.h"

const char *const ir3_optest_vendors[] = {"ir3", NULL};

void
ir3_optest_unsupported(struct ir3_compiler *compiler, struct util_dynarray *u)
{
   nir_optest_options_unsupported(ir3_get_compiler_options(compiler), u);
   nir_optest_uadd_carry_unsupported(0, u);

   /* ir3's bitwise triop opcodes are only created by
    * ir3_nir_opt_triops_bitwise, on GPUs that have them, and only at the
    * sizes it has ALU ops for, after 8-bit ALU ops have been lowered to
    * 16-bit.
    */
   static const nir_op ir3_ops[] = {
      nir_op_andg_ir3, nir_op_shlg_ir3, nir_op_shlm_ir3,
      nir_op_shrg_ir3, nir_op_shrm_ir3,
   };
   for (unsigned i = 0; i < ARRAY_SIZE(ir3_ops); i++) {
      if (compiler->has_bitwise_triops) {
         nir_optest_add_unsupported(u, ir3_ops[i],
                                    NIR_OPTEST_BITS(8) | NIR_OPTEST_BITS(64),
                                    "only formed at 16 and 32 bits");
      } else {
         nir_optest_add_unsupported(u, ir3_ops[i], 0,
                                    "only formed with has_bitwise_triops");
      }
   }
}
