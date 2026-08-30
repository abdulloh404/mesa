/*
 * Copyright © 2026 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#include "pco_internal.h"
#include "util/sparse_bitset.h"

bool pco_liveness(pco_shader *shader)
{
   /* TODO: handle control flow */
   struct u_sparse_bitset live;
   pco_foreach_func_in_shader(func, shader) {
      u_sparse_bitset_init(&live, func->next_ssa, func);

      pco_foreach_block_in_func_rev(block, func) {
         u_sparse_bitset_dup(&block->live_out, &live);

         pco_foreach_instr_in_block_rev(instr, block) {
            pco_foreach_instr_src_ssa(src, instr) {
               src->kill = !u_sparse_bitset_test(&live, src->val);
               u_sparse_bitset_set(&live, src->val);
            }

            pco_foreach_instr_dest_ssa(dest, instr) {
               u_sparse_bitset_clear(&live, dest->val);
            }
         }
         u_sparse_bitset_dup(&block->live_in, &live);
      }
      u_sparse_bitset_free(&live);
   }

   return true;
}
