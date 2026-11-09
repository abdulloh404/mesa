/*
 * Copyright © 2026 Aldo Eliacim
 * SPDX-License-Identifier: MIT
 */

#include "test_helpers.h"
#include "brw_builder.h"

class scheduler_test : public brw_shader_pass_test {};

static void
schedule_pre_ra(brw_shader &s, brw_instruction_scheduler_mode mode)
{
   brw_calculate_cfg(s);
   brw_validate(s);
   void *sched_ctx = ralloc_context(NULL);
   brw_instruction_scheduler *sched = brw_prepare_scheduler(s, sched_ctx);
   brw_schedule_instructions_pre_ra(s, sched, mode);
   ralloc_free(sched_ctx);
   brw_validate(s);
}

/* A value written to the address register that no instruction reads (its
 * reader was eliminated) used to keep that part of the register busy for the
 * rest of the block: once scheduled, every later write to it waited forever
 * and choose_instruction_to_schedule() returned NULL.
 */
TEST_F(scheduler_test, unread_address_register_write)
{
   set_gfx_verx10(200);
   brw_builder bld = make_shader(MESA_SHADER_FRAGMENT, 16);
   const brw_builder ubld = bld.scalar_group();

   brw_reg base = ubld.vgrf(BRW_TYPE_UD);
   ubld.MOV(base, brw_imm_ud(0x1000));

   brw_reg unread = ubld.vaddr(BRW_TYPE_UD, 4);
   ubld.ADD(unread, base, brw_imm_ud(320));

   brw_reg addr = ubld.vaddr(BRW_TYPE_UD, 4);
   ubld.ADD(addr, base, brw_imm_ud(1344));
   brw_reg dst = ubld.vgrf(BRW_TYPE_UD);
   ubld.MOV(dst, addr);

   for (const brw_instruction_scheduler_mode mode :
        {BRW_SCHEDULE_PRE, BRW_SCHEDULE_PRE_NON_LIFO, BRW_SCHEDULE_PRE_LIFO,
         BRW_SCHEDULE_PRE_LATENCY}) {
      schedule_pre_ra(*bld.shader, mode);

      /* The unread write may go anywhere but between the write of the value
       * that is read and its read.
       */
      unsigned written_nr = 0;
      foreach_block_and_inst(block, brw_inst, inst, bld.shader->cfg) {
         if (inst->dst.is_address()) {
            EXPECT_EQ(written_nr, 0u) << "address register overwritten before it was read";
            if (inst->dst.nr == addr.nr)
               written_nr = addr.nr;
         }
         for (unsigned i = 0; i < inst->sources; i++) {
            if (inst->src[i].is_address() && inst->src[i].nr == written_nr)
               written_nr = 0;
         }
      }
   }
}
