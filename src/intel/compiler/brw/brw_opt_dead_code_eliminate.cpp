/*
 * Copyright © 2014 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "brw_shader.h"
#include "brw_analysis.h"
#include "brw_cfg.h"

/** @file
 *
 * Dataflow-aware dead code elimination.
 *
 * Walks the instruction list from the bottom, removing instructions that
 * have results that both aren't used in later blocks and haven't been read
 * yet in the tail end of this block.
 */

/**
 * Is it safe to eliminate the instruction?
 */
static bool
can_eliminate(const intel_device_info *devinfo, const brw_inst *inst,
              uint32_t flag_live)
{
    return !inst->is_control_flow() &&
           !inst->has_side_effects() &&
           !(flag_live & inst->flags_written(devinfo)) &&
           !inst->writes_accumulator;
}

/**
 * Is it safe to omit the write, making the destination ARF null?
 */
static bool
can_omit_write(const brw_compiler *compiler, const brw_inst *inst, bool late)
{
   switch (inst->opcode) {
   case SHADER_OPCODE_MEMORY_ATOMIC_LOGICAL:
      return true;
   default:
      /* Dead code elimination that occurs once after brw_lower_3src_null_dest
       * should not generate more NULL destinations.
       */
      if (inst->is_3src(compiler) && late)
         return false;

      /* We can eliminate the destination write for ordinary instructions,
       * but not most SENDs.
       */
      const brw_send_inst *send = inst->as_send();
      if (inst->opcode < NUM_BRW_OPCODES &&
          (!send || send->mlen == 0))
         return true;

      /* It might not be safe for other virtual opcodes. */
      return false;
   }
}

static bool
can_eliminate_conditional_mod(const intel_device_info *devinfo,
                              const brw_inst *inst, uint32_t flag_live)
{
   /* CMP, CMPN, and CSEL must have a conditional modifier because the
    * modifier determines what the instruction does. SEL with a conditional
    * modifier has a special meaning (i.e., makes the instruction behave as
    * MIN or MAX), so those cannot be eliminated either.
    */
   if (inst->conditional_mod == BRW_CONDITIONAL_NONE ||
       inst->opcode == BRW_OPCODE_CMP ||
       inst->opcode == BRW_OPCODE_CMPN ||
       inst->opcode == BRW_OPCODE_SEL ||
       inst->opcode == BRW_OPCODE_CSEL) {
      return false;
   }

   /* The conditional modifier can be eliminated if none of the flags written
    * are read.
    */
   const uint32_t flags_written = inst->flags_written(devinfo);

   assert(flags_written != 0);
   return (flag_live & flags_written) == 0;
}

bool
brw_opt_dead_code_eliminate(brw_shader &s)
{
   const intel_device_info *devinfo = s.devinfo;
   const bool late = s.phase >= BRW_SHADER_PHASE_AFTER_LATE_LOWERING;

   bool progress = false;

   const brw_live_variables &live_vars = s.live_analysis.require();
   int num_vars = live_vars.num_vars;
   BITSET_WORD *live = rzalloc_array(NULL, BITSET_WORD, BITSET_WORDS(num_vars));

   foreach_block_reverse(block, s.cfg) {
      memcpy(live, live_vars.block_data[block->num].liveout,
             sizeof(BITSET_WORD) * BITSET_WORDS(num_vars));
      uint32_t flag_live = live_vars.block_data[block->num].flag_liveout;

      foreach_inst_in_block_reverse_safe(brw_inst, inst, block) {
         if (inst->dst.file == VGRF) {
            const unsigned var = live_vars.var_from_reg(inst->dst);
            if (!BITSET_TEST_COUNT(live, var, regs_written(inst)) &&
                (can_omit_write(s.compiler, inst, late) ||
                 can_eliminate(devinfo, inst, flag_live))) {
               inst->dst = brw_reg(spread(retype(brw_null_reg(), inst->dst.type),
                                          inst->dst.stride));
               progress = true;
            }
         }

         if (can_eliminate_conditional_mod(devinfo, inst, flag_live))
            inst->conditional_mod = BRW_CONDITIONAL_NONE;

         if (inst->dst.is_null() && can_eliminate(devinfo, inst, flag_live) &&
             !(inst->opcode == BRW_OPCODE_NOP &&
               brw_exec_list_is_singular(&block->instructions))) {
            inst = brw_transform_inst(s, inst, BRW_OPCODE_NOP);
            progress = true;
         }

         if (inst->dst.file == VGRF) {
            if (!inst->is_partial_write()) {
               const unsigned var = live_vars.var_from_reg(inst->dst);
               BITSET_CLEAR_COUNT(live, var, regs_written(inst));
            }
         }

         if (!inst->predicate && inst->exec_size >= 8)
            flag_live &= ~inst->flags_written(devinfo);

         if (inst->opcode == BRW_OPCODE_NOP) {
            inst->remove();
            continue;
         }

         for (int i = 0; i < inst->sources; i++) {
            if (inst->src[i].file == VGRF) {
               const unsigned var = live_vars.var_from_reg(inst->src[i]);
               BITSET_SET_COUNT(live, var, regs_read(devinfo, inst, i));
            }
         }

         flag_live |= inst->flags_read(devinfo);
      }
   }

   ralloc_free(live);

   if (progress)
      s.invalidate_analysis(BRW_DEPENDENCY_INSTRUCTIONS);

   return progress;
}

static bool
need_special_src_handling(enum opcode opcode)
{
   switch (opcode) {
   case SHADER_OPCODE_SEND:
   case SHADER_OPCODE_LSC_FILL:
   case SHADER_OPCODE_LSC_SPILL:
   case SHADER_OPCODE_SEND_GATHER:
   case BRW_OPCODE_PLN:
   case SHADER_OPCODE_LOAD_PAYLOAD:
   case SHADER_OPCODE_BARRIER:
   case SHADER_OPCODE_BROADCAST:
   case SHADER_OPCODE_MOV_INDIRECT:
   case BRW_OPCODE_DPAS:
   case SHADER_OPCODE_LOAD_REG:
      return true;

   default:
      return false;
   }
}

enum live_byte_action {
   set,
   reset,
   test
};

/* Passing -1 for \c src requests that the destination be processed.
 */
static bool
process_per_byte_liveness(const intel_device_info *devinfo,
                          const brw_reg &r, const brw_inst *inst, int src,
                          uint8_t *live_bytes, enum live_byte_action how)
{
   assert(r.offset == 0);
   assert(r.vstride != BRW_VERTICAL_STRIDE_ONE_DIMENSIONAL);

   const unsigned first_byte = r.nr * REG_SIZE + r.subnr;
   unsigned type_bytes = brw_type_size_bytes(r.type);
   unsigned exec_size = inst->exec_size;

   unsigned hstride_bytes = r.hstride == BRW_HORIZONTAL_STRIDE_0 ?
      0 : type_bytes << (r.hstride - 1);
   unsigned width = 1 << r.width;
   unsigned vstride_bytes = r.vstride == BRW_VERTICAL_STRIDE_0 ?
      0 : type_bytes << (r.vstride - 1);

   if (need_special_src_handling(inst->opcode)) {
      type_bytes = src < 0 ? inst->size_written : inst->size_read(devinfo, src);
      exec_size = 1;
      hstride_bytes = 0;
      width = 1;
      vstride_bytes = 0;
   }

   const unsigned rows = exec_size / width;
   const unsigned last_row = first_byte + (rows * vstride_bytes);

   unsigned curr_byte = first_byte;
   unsigned curr_group = inst->group / 8;
   unsigned remain_exec_size = exec_size;
   unsigned remain_bytes = type_bytes;
   unsigned remain_width = width;

   assert(exec_size >= width && (exec_size % width) == 0);


   while (curr_byte != last_row || remain_exec_size != 0) {
      uint8_t mask = inst->force_writemask_all ? 0xf : (1 << curr_group);

      switch (how) {
      case set:
         live_bytes[curr_byte] |= mask;
         break;
      case reset:
         live_bytes[curr_byte] &= ~mask;
         break;
      case test:
         if ((live_bytes[curr_byte] & mask) != 0)
            return true;
         break;
      }

      if (remain_exec_size != 0) {
         curr_byte++;
         remain_bytes--;

         /* No bytes left to process in the channel value, so advance by the
          * horizontal stride.
          */
         if (remain_bytes == 0) {
            curr_byte += hstride_bytes - type_bytes;
            remain_bytes = type_bytes;

            remain_exec_size--;

            if (remain_exec_size % 8 == 0)
               curr_group++;

            remain_width--;

            /* No iterations left for width, so advance by the vertical
             * stride.
             */
            if (remain_width == 0) {
               remain_width = width;
               curr_byte += vstride_bytes - (width * hstride_bytes);
            }
         }
      }
   }

   return false;
}

bool
brw_opt_dead_code_eliminate_post_RA(brw_shader &s)
{
   const intel_device_info *devinfo = s.devinfo;
   bool progress = false;

   uint8_t live_bytes[XE3_MAX_GRF * REG_SIZE];
   BITSET_WORD live_regs[BITSET_WORDS(XE3_MAX_GRF)];
   BITSET_WORD live_no_mask[BITSET_WORDS(XE3_MAX_GRF)];
   uint32_t flag_live;

   foreach_block_reverse(block, s.cfg) {
      /* Since block-to-block liveness is not tracked, assume every byte of
       * every GRF is live after this block.
       */
      memset(live_bytes, 0x0f, sizeof(live_bytes));
      BITSET_ONES(live_regs);
      BITSET_ONES(live_no_mask);
      flag_live = ~0;

      foreach_inst_in_block_reverse_safe(brw_inst, inst, block) {
         brw_reg r = brw_lower_vgrf_to_fixed_grf(devinfo, inst, inst->dst);

         /* Any UNDEF instructions remaining after register allocation do not
          * have accurate information. Just ignore them.
          */
         if (inst->opcode == SHADER_OPCODE_UNDEF)
            continue;

         assert(r.file != VGRF);
         if (r.file == FIXED_GRF) {
            bool result_live = process_per_byte_liveness(devinfo, r, inst, -1,
                                                         live_bytes, test);

            if (result_live) {
               const unsigned regs_wr =
                  DIV_ROUND_UP(inst->size_written, REG_SIZE);

               if (!BITSET_TEST_RANGE(live_regs, r.nr, r.nr + regs_wr - 1) &&
                   !BITSET_TEST_RANGE(live_no_mask, r.nr, r.nr + regs_wr - 1)) {
                  result_live = false;
               }
            }

            if (!result_live &&
                inst->opcode != SHADER_OPCODE_SEND &&
                (can_omit_write(s.compiler, inst, true) ||
                 can_eliminate(devinfo, inst, flag_live))) {
               /* It's unlikely that a fill could be dead code. If it is, the
                * spill_count needs to be updated. This assertion helped find
                * some bugs in other brw_opt_fill_and_spill work. Keep it
                * until it's proven that fills need to be supported.
                */
               assert(inst->opcode != SHADER_OPCODE_LSC_FILL);
               inst->dst = brw_reg(spread(retype(brw_null_reg(), inst->dst.type),
                                          inst->dst.stride));

               r = inst->dst;
               progress = true;
            }
         }

         if (can_eliminate_conditional_mod(devinfo, inst, flag_live))
            inst->conditional_mod = BRW_CONDITIONAL_NONE;

         /* Do not modify the first instruction due to Wa_14015360517. See also
          * brw_workaround_emit_dummy_mov_instruction
          */
         if (inst->dst.is_null() && can_eliminate(devinfo, inst, flag_live) &&
             (!intel_needs_workaround(s.devinfo, 14015360517) ||
              s.cfg->first_block()->start() != inst) &&
             !(inst->opcode == BRW_OPCODE_NOP &&
               brw_exec_list_is_singular(&block->instructions))) {
            inst = brw_transform_inst(s, inst, BRW_OPCODE_NOP);
            progress = true;
         }

         if (r.file == FIXED_GRF &&
             inst->opcode != SHADER_OPCODE_MOV_INDIRECT &&
             (inst->predicate == BRW_PREDICATE_NONE || inst->opcode == BRW_OPCODE_SEL)) {
            /* Bytes are considered live if a lane could possibly read the
             * value, but some lanes may be disabled. Therefore, liveness can
             * only be terminated by a WeAll write.
             */
            if (inst->force_writemask_all)
               process_per_byte_liveness(devinfo, r, inst, -1, live_bytes,
                                         reset);

            if (!inst->is_partial_write()) {
               const unsigned regs_wr =
                  DIV_ROUND_UP(inst->size_written, REG_SIZE);

               if (inst->force_writemask_all) {
                  /* This really wants to be outside this if statement. It is
                   * not possible to know whether this write and a read that
                   * (sequentially) comes after it are in different groups
                   * (i.e., have different channel enables).
                   */
                  BITSET_CLEAR_RANGE(live_regs, r.nr, r.nr + regs_wr - 1);

                  BITSET_CLEAR_RANGE(live_no_mask, r.nr, r.nr + regs_wr - 1);
               }
            }
         }

         if (!inst->predicate && inst->exec_size >= 8 && inst->force_writemask_all)
            flag_live &= ~inst->flags_written(devinfo);

         if (inst->opcode == BRW_OPCODE_NOP) {
            inst->remove();
            continue;
         }

         for (int i = 0; i < inst->sources; i++) {
            brw_reg r = brw_lower_vgrf_to_fixed_grf(devinfo, inst, inst->src[i]);

            assert(r.file != VGRF);
            if (r.file == FIXED_GRF) {
               process_per_byte_liveness(devinfo, r, inst, i, live_bytes, set);

               const unsigned regs_rd =
                  DIV_ROUND_UP(inst->size_read(devinfo, i), REG_SIZE);

               BITSET_SET_RANGE(live_regs, r.nr, r.nr + regs_rd - 1);

               if (inst->force_writemask_all)
                  BITSET_SET_RANGE(live_no_mask, r.nr, r.nr + regs_rd - 1);
            }
         }

         flag_live |= inst->flags_read(devinfo);
      }
   }

   if (progress)
      s.invalidate_analysis(BRW_DEPENDENCY_INSTRUCTIONS);

   return progress;
}
