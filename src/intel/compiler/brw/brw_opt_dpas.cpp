/*
 * Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "brw_shader.h"
#include "brw_builder.h"
#include "brw_cfg.h"

/** @file
 *
 */

/**
 * Make a DPAS instruction use src0 as the destination.
 *
 * Many applications, like llama.cpp, have code like:
 *
 *    load_payload(32) v4:UD, 0u, 0u
 *    ...
 *    do
 *        ...
 *        dpas(16) v590:HF, v4:HF, %588:HF, %589:HF NoMask group0
 *        ...
 *        dpas(16) v4:HF, v590:HF, %614:HF, %615:HF NoMask group0
 *        ...
 *    while
 *
 * This case can be detected, and both instructions can be modified to use v4
 * as src0 and destination.
 */
bool
brw_opt_dpas_dst_src0_coalesce(brw_shader &s)
{
   brw_live_variables &live = s.live_analysis.require();
   bool progress = false;
   int next_block_first_ip = 0;

   foreach_block(block, s.cfg) {
      next_block_first_ip += block->num_instructions;

      int ip = next_block_first_ip;
      foreach_inst_in_block_reverse(brw_inst, inst, block) {
         --ip;

         if (inst->opcode != BRW_OPCODE_DPAS)
            continue;

         if (inst->dst.file != VGRF || inst->src[0].file != VGRF)
            continue;

         if (inst->dst.nr == inst->src[0].nr)
            continue;

         /* If the DPAS is the end of the live range of src0, the optimization
          * may be able to proceed.
          */
         assert(live.vgrf_range[inst->src[0].nr].contains(ip));
         if (live.vgrf_range[inst->src[0].nr].last() != ip)
            continue;

         const unsigned src0_size_read = inst->size_read(s.devinfo, 0);

         bool bad_source = false;

         /* If some other source of inst also reads the same register as src0, do
          * not perform the optimization.
          */
         for (unsigned i = 1; i < inst->sources; i++) {
            if (regions_overlap(inst->src[i],
                                inst->size_read(s.devinfo, i),
                                inst->src[0],
                                src0_size_read)) {
               bad_source = true;
               break;
            }
         }

         if (bad_source)
            continue;

         /* Walk backwards looking for an instruction that writes all of src0. If
          * a read of dst is found along the way, the optimization cannot
          * proceed.
          */
         foreach_inst_in_block_reverse_starting_from(brw_inst, scan_inst, inst) {
            if (regions_overlap(scan_inst->dst, scan_inst->size_written,
                                inst->src[0], src0_size_read)) {
               if (scan_inst->dst.offset != inst->src[0].offset ||
                   scan_inst->size_written != src0_size_read ||
                   !scan_inst->dst.is_contiguous() ||
                   scan_inst->predicate)
                  break;

               /* Modify scan_inst to write inst->dst. */
               scan_inst->dst.nr = inst->dst.nr;

               /* Modify every instruction from scan_inst to inst (including
                * inst) that reads src0 to instead read inst->dst.
                */
               foreach_inst_in_block_starting_from(brw_inst, fix_inst, scan_inst) {
                  for (unsigned i = 0; i < fix_inst->sources; i++) {
                     if (regions_overlap(fix_inst->src[i],
                                         fix_inst->size_read(s.devinfo, i),
                                         inst->src[0],
                                         src0_size_read)) {
                        fix_inst->src[i].nr = inst->dst.nr;
                     }

                     if (fix_inst == inst)
                        break;
                  }
               }

               progress = true;
            }

            for (unsigned i = 0; i < scan_inst->sources; i++) {
               if (regions_overlap(scan_inst->src[i],
                                   scan_inst->size_read(s.devinfo, i),
                                   inst->src[0],
                                   src0_size_read)) {
                  bad_source = true;
                  break;
               }
            }

            if (bad_source)
               break;
         }
      }
   }

   if (progress)
      s.invalidate_analysis(BRW_DEPENDENCY_INSTRUCTIONS);

   return progress;
}
