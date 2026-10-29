/*
 * Copyright 2026 Imagination Technologies Ltd.
 * Copyright 2021 Alyssa Rosenzweig
 * Copyright 2019-2020 Collabora, Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "pco_internal.h"
#include "util/sparse_bitset.h"
#include "util/u_worklist.h"

/* Liveness analysis is a backwards-may dataflow analysis pass. Within a block,
 * we compute live_out from live_in. The intrablock pass is linear-time. It
 * returns whether progress was made. */

/* live_in[s] = GEN[s] + (live_out[s] - KILL[s]) */

static void
pco_liveness_ins_update(struct u_sparse_bitset *live, pco_instr *I)
{
   pco_foreach_instr_dest_ssa(d, I)
      u_sparse_bitset_clear(live, d->val);

   pco_foreach_instr_src_ssa(s, I) {
      /* If the source is not live after this instruction, but becomes live
       * at this instruction, this is the use that kills the source
       */
      s->kill = !u_sparse_bitset_test(live, s->val);
      u_sparse_bitset_set(live, s->val);
   }
}

static void pco_func_liveness(pco_func *f)
{
   u_worklist worklist;
   u_worklist_init(&worklist, f->next_block, NULL);

   /* Free any previous liveness, and allocate */
   pco_foreach_block_in_func(block, f) {
      u_sparse_bitset_free(&block->live_in);
      u_sparse_bitset_free(&block->live_out);

      u_sparse_bitset_init(&block->live_in, f->next_ssa, block);
      u_sparse_bitset_init(&block->live_out, f->next_ssa, block);

      pco_worklist_push_head(&worklist, block);
   }

   /* Iterate the work list */
   while (!u_worklist_is_empty(&worklist)) {
      /* Pop in reverse order since liveness is a backwards pass */
      pco_block *blk = pco_worklist_pop_head(&worklist);

      /* Update its liveness information */
      u_sparse_bitset_dup(&blk->live_in, &blk->live_out);

      pco_foreach_instr_in_block_rev(I, blk) {
         if (I->op != PCO_OP_PHI)
            pco_liveness_ins_update(&blk->live_in, I);
      }

      /* Propagate the live in of the successor (blk) to the live out of
       * predecessors.
       *
       * Phi nodes are logically on the control flow edge and act in parallel.
       * To handle when propagating, we kill writes from phis and make live the
       * corresponding sources.
       */
      pco_foreach_block_pred(pred, blk) {
         struct u_sparse_bitset live;
         u_sparse_bitset_dup(&live, &blk->live_in);

         /* Kill write */
         pco_foreach_instr_in_block(phi, blk) {
            if (phi->op != PCO_OP_PHI)
               continue;

            assert(phi->dest->type == PCO_REF_TYPE_SSA);
            u_sparse_bitset_clear(&live, phi->dest[0].val);
         }

         /* Make live the corresponding source */
         pco_foreach_instr_in_block(phi, blk) {
            if (phi->op != PCO_OP_PHI)
               continue;

            pco_foreach_phi_src_in_instr(phi_src, phi) {
               if (phi_src->pred != *pred)
                  continue;

               if (pco_ref_is_ssa(phi_src->ref)) {
                  u_sparse_bitset_set(&live, phi_src->ref.val);
                  phi_src->ref.kill = false;
               }
               break;
            }
         }

         if (u_sparse_bitset_merge(&(*pred)->live_out, &live))
            pco_worklist_push_tail(&worklist, *pred);
      }
   }
}

bool pco_liveness(pco_shader *shader)
{
   pco_index(shader, false);

   pco_foreach_func_in_shader(func, shader)
      pco_func_liveness(func);

   return true;
}
