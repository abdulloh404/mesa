/*
 * Copyright © 2025 Valve Corporation
 * Copyright © 2019 Google LLC
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Karmjit Mahil <karmjit.mahil@igalia.com>
 */

#ifndef TU_CS_OPS_HPP
#define TU_CS_OPS_HPP

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

#include "common/freedreno_pm4.h"
#include "tu_cs.h"
#include "util/bitset.h"

#include "adreno_pm4.xml.h"
#include "adreno-pm4-pack.xml.h"

namespace tu_cs_op {

struct rmv_dst {
   uint32_t value;
   enum class type { scratch, reg, };
   type type;
};

struct rmv_src {
   uint32_t value;
   enum class type { scratch, reg, imm, };
   type type;
};

struct mem_src {
   uint64_t value;
   enum class type { mem, reg, };
   type type;
};

struct mem_dst {
   uint64_t value;
   enum class type { mem, reg, };
   type type;
};

struct mem_op_src {
   uint64_t value;
   enum class type { mem, };
   type type;
   bool negate;
};

struct mem_op_dst {
   uint64_t value;
   enum class type { mem, };
   type type;
};

struct cond_state {
   uint32_t stack_depth;
   uint32_t *stack[TU_COND_EXEC_STACK_SIZE];
   DECLARE_BITSET_T(bool_bitset, TU_COND_EXEC_STACK_SIZE) is_else_branch;

   cond_state(): stack_depth(0)
   {
      is_else_branch = 0;
   }

   ~cond_state()
   {
      assert(stack_depth == 0);
   }
};

struct loop_state {
   bool looping;
   uint64_t begin_iova;
   uint32_t *cond_exec_dwords;

   ~loop_state()
   {
      assert(!looping);
   }
};

static struct rmv_dst
rmv_dst_scratch(uint32_t offset)
{
   return { offset, rmv_dst::type::scratch };
}

static struct rmv_dst
rmv_dst_reg(uint32_t offset)
{
   return { offset, rmv_dst::type::reg };
}

static struct rmv_src
rmv_src_scratch(uint32_t imm)
{
   return { imm, rmv_src::type::scratch };
}

static struct rmv_src
rmv_src_reg(uint32_t offset)
{
   return { offset, rmv_src::type::reg };
}

static struct rmv_src
rmv_src_imm(uint32_t imm)
{
   return { imm, rmv_src::type::imm };
}

static struct mem_src
mem_src_mem(uint64_t offset)
{
   return { offset, mem_src::type::mem };
}

static struct mem_src
mem_src_reg(uint32_t offset)
{
   return { offset, mem_src::type::reg };
}

static struct mem_dst
mem_dst_mem(uint64_t offset)
{
   return { offset, mem_dst::type::mem };
}

static struct mem_dst
mem_dst_reg(uint32_t offset)
{
   return { offset, mem_dst::type::reg };
}

static struct mem_op_src
mem_op_src_mem(uint64_t offset)
{
   return { offset, mem_op_src::type::mem };
}

static struct mem_op_src
mem_op_src_mem_neg(uint64_t offset)
{
   return { offset, mem_op_src::type::mem, true };
}

static struct mem_op_dst
mem_op_dst_mem(uint64_t offset)
{
   return { offset, mem_op_dst::type::mem };
}

static void
reg_copy(struct tu_cs *cs,
         const struct rmv_dst dst,
         const struct rmv_src src,
         uint32_t count)
{
   assert(count > 0);

   /* For an imm->reg just use CP_REG_WRITE, or a PKT4.
    * For an imm->scratch just use CP_SCRATCH_WRITE.
    */
   assert(src.type != rmv_src::type::imm);

   if (dst.type == rmv_dst::type::scratch) {
      /* No way to copy a scratch to another scratch register directly */
      assert(src.type != rmv_src::type::scratch);

      assert(src.type == rmv_src::type::reg);
      tu_cs_emit_pkt7(cs, CP_REG_TO_SCRATCH, 1);
      tu_cs_emit(cs, CP_REG_TO_SCRATCH_0(
         .reg = src.value,
         .scratch = dst.value,
         .cnt = count - 1,
         .skip_wait_for_me = true,
      ).value);
   } else {
      assert(dst.type == rmv_dst::type::reg);

      if (src.type == rmv_src::type::scratch) {
         tu_cs_emit_pkt7(cs, CP_SCRATCH_TO_REG, 1);
         tu_cs_emit(cs, CP_SCRATCH_TO_REG_0(
            .reg = dst.value,
            .scratch = src.value,
            .cnt = count - 1,
         ).value);
      } else {
         /* No burst copy for REG->REG. And we don't loop here so that the
          * caller is aware of this.
          */
         assert(count == 1);

         tu_cs_emit_pkt7(cs, CP_REG_RMW, 3);
         tu_cs_emit(cs, CP_REG_RMW_0(
            .dst_reg = dst.value,
            .skip_wait_for_me = true,
            .src1_is_reg = true,
         ).value);
         tu_cs_emit(cs, 0);
         tu_cs_emit(cs, src.value);
      }
   }
}

static void
reg_copy(struct tu_cs *cs, const struct rmv_dst dst, const struct rmv_src src)
{
   reg_copy(cs, dst, src, 1);
}

static void
reg_add(struct tu_cs *cs, const struct rmv_dst dst, const struct rmv_src src)
{
   assert(src.type != rmv_src::type::scratch);

   if (src.type == rmv_src::type::imm && src.value == 0)
      return;

   tu_cs_emit_pkt7(cs, CP_REG_RMW, 3);
   tu_cs_emit(cs, CP_REG_RMW_0(
      .dst_reg = dst.value,
      .dst_scratch = dst.type == rmv_dst::type::scratch,
      .skip_wait_for_me = true,
      .src1_add = true,
      .src1_is_reg = src.type == rmv_src::type::reg,
   ).value);
   tu_cs_emit(cs, ~0);
   tu_cs_emit(cs, src.value);
}

static void
reg_logic_and(struct tu_cs *cs,
              const struct rmv_dst dst,
              const struct rmv_src src)
{
   assert(src.type != rmv_src::type::scratch);

   if (src.type == rmv_src::type::imm && src.value == ~0)
      return;

   tu_cs_emit_pkt7(cs, CP_REG_RMW, 3);
   tu_cs_emit(cs, CP_REG_RMW_0(
      .dst_reg = dst.value,
      .dst_scratch = dst.type == rmv_dst::type::scratch,
      .skip_wait_for_me = true,
      .src0_is_reg = src.type == rmv_src::type::reg,
   ).value);
   tu_cs_emit(cs, src.value);
   tu_cs_emit(cs, 0);
}

static void
reg_logic_or(struct tu_cs *cs,
             const struct rmv_dst dst,
             const struct rmv_src src)
{
   assert(src.type != rmv_src::type::scratch);

   if (src.type == rmv_src::type::imm && src.value == 0)
      return;

   tu_cs_emit_pkt7(cs, CP_REG_RMW, 3);
   tu_cs_emit(cs, CP_REG_RMW_0(
      .dst_reg = dst.value,
      .dst_scratch = dst.type == rmv_dst::type::scratch,
      .skip_wait_for_me = true,
      .src1_is_reg = src.type == rmv_src::type::reg,
   ).value);
   tu_cs_emit(cs, UINT32_C(~0));
   tu_cs_emit(cs, src.value);
}

static void
reg_shift_right(struct tu_cs *cs, const struct rmv_dst dst, uint32_t shift)
{
   if (shift == 0)
      return;

   const uint32_t rot_left = 32 - shift;
   const uint32_t clear_mask = ~((1 << shift) - 1);

   tu_cs_emit_pkt7(cs, CP_REG_RMW, 3);
   tu_cs_emit(cs, CP_REG_RMW_0(
      .dst_reg = dst.value,
      .dst_scratch = dst.type == rmv_dst::type::scratch,
      .skip_wait_for_me = true,
      .rotate = rot_left,
   ).value);
   tu_cs_emit(cs, clear_mask);
   tu_cs_emit(cs, 0);
}

static void
reg_shift_left(struct tu_cs *cs, const struct rmv_dst dst, uint32_t shift)
{
   if (shift == 0)
      return;

   const uint32_t clear_mask = (1 << (32 - shift)) - 1;

   tu_cs_emit_pkt7(cs, CP_REG_RMW, 3);
   tu_cs_emit(cs, CP_REG_RMW_0(
      .dst_reg = dst.value,
      .dst_scratch = dst.type == rmv_dst::type::scratch,
      .skip_wait_for_me = true,
      .rotate = shift,
   ).value);
   tu_cs_emit(cs, clear_mask);
   tu_cs_emit(cs, 0);
}

static void
reg_masked_write(struct tu_cs *cs,
                 const struct rmv_dst dst,
                 const struct rmv_src mask,
                 const struct rmv_src src)
{
   assert(mask.type != rmv_src::type::scratch);
   assert(src.type != rmv_src::type::scratch);

   tu_cs_emit_pkt7(cs, CP_REG_RMW, 3);
   tu_cs_emit(cs, CP_REG_RMW_0(
      .dst_reg = dst.value,
      .dst_scratch = dst.type == rmv_dst::type::scratch,
      .skip_wait_for_me = true,
      .src1_is_reg = src.type == rmv_src::type::reg,
      .src0_is_reg = mask.type == rmv_src::type::reg,
   ).value);
   tu_cs_emit(cs, mask.value);
   tu_cs_emit(cs, src.value);
}

static void
reg_tst(struct tu_cs *cs, const struct rmv_src src, uint32_t bit)
{
   assert(src.type == rmv_src::type::reg);

   tu_cs_emit_pkt7(cs, CP_REG_TEST, 1);
   tu_cs_emit(cs, A6XX_CP_REG_TEST_0(
      .reg = src.value,
      .source = SOURCE_REG,
      .bit = bit,
      .skip_wait_for_me = true,
   ).value);
}

static void
mem_copy(struct tu_cs *cs,
         const struct mem_dst dst,
         const struct mem_src src,
         uint32_t count)
{
   assert(count > 0);

   if (dst.type == mem_dst::type::reg) {
      /* If src is not from memory, you likely want reg_copy() */
      assert(src.type == mem_src::type::mem);

      tu_cs_emit_pkt7(cs, CP_MEM_TO_REG, 3);
      tu_cs_emit(cs, CP_MEM_TO_REG_0(
         .reg = dst.value,
         .cnt = count,
      ).value);
      tu_cs_emit_qw(cs, src.value);
   } else {
      assert(dst.type == mem_dst::type::mem);

      if (src.type == mem_src::type::reg) {
         tu_cs_emit_pkt7(cs, CP_REG_TO_MEM, 3);
         tu_cs_emit(cs, CP_REG_TO_MEM_0(
            .reg = src.value,
            .cnt = count,
            .is_64b = count % 2 == 0,
         ).value);
         tu_cs_emit_qw(cs, dst.value);
      } else {
         assert(src.type == mem_src::type::mem);

         tu_cs_emit_pkt7(cs, CP_MEMCPY, 5);
         tu_cs_emit(cs, CP_MEMCPY_0_DWORDS(count));
         tu_cs_emit_qw(cs, src.value);
         tu_cs_emit_qw(cs, dst.value);
      }
   }
}

static void
mem_copy(struct tu_cs *cs, const struct mem_dst dst, const struct mem_src src)
{
   mem_copy(cs, dst, src, 1);
}

static void
mem_add_reg(struct tu_cs *cs,
            const struct mem_dst dst,
            const struct mem_src src,
            uint32_t count)
{
   assert(dst.type == mem_dst::type::mem);
   assert(src.type == mem_src::type::reg);

   tu_cs_emit_pkt7(cs, CP_REG_TO_MEM, 3);
   tu_cs_emit(cs, CP_REG_TO_MEM_0(
      .reg = src.value,
      .cnt = count,
      .is_64b = count % 2 == 0,
      .accumulate = true,
   ).value);
   tu_cs_emit_qw(cs, dst.value);
}

static void
mem_add_reg(struct tu_cs *cs,
            const struct mem_dst dst,
            const struct mem_src src)
{
   mem_add_reg(cs, dst, src, 1);
}

static void
_mem_op(struct tu_cs *cs,
        const struct mem_op_dst dst,
        const struct mem_op_src src_a,
        const struct mem_op_src src_b,
        const struct mem_op_src src_c,
        bool _64b,
        bool wait_for_mem_writes)
{
   tu_cs_emit_pkt7(cs, CP_MEM_TO_MEM, 9);
   tu_cs_emit(cs, CP_MEM_TO_MEM_0(
      .neg_a = src_a.negate,
      .neg_b = src_b.negate,
      .neg_c = src_c.negate,
      ._double = _64b,
      .wait_for_mem_writes = wait_for_mem_writes,
   ).value);
   tu_cs_emit_qw(cs, dst.value);
   tu_cs_emit_qw(cs, src_a.value);
   tu_cs_emit_qw(cs, src_b.value);
   tu_cs_emit_qw(cs, src_c.value);
}

static void
mem_op_32b(struct tu_cs *cs,
           const struct mem_op_dst dst,
           const struct mem_op_src src_a,
           const struct mem_op_src src_b,
           const struct mem_op_src src_c,
           bool wait_for_mem_writes)
{
   _mem_op(cs, dst, src_a, src_b, src_c, false, wait_for_mem_writes);
}

static void
mem_op_64b(struct tu_cs *cs,
           const struct mem_op_dst dst,
           const struct mem_op_src src_a,
           const struct mem_op_src src_b,
           const struct mem_op_src src_c,
           bool wait_for_mem_writes)
{
   _mem_op(cs, dst, src_a, src_b, src_c, true, wait_for_mem_writes);
}

/* Helpers for bracketing a large sequence of commands of unknown size inside
 * a CP_COND_REG_EXEC packet.
 *
 * The branch is executed: `if (pred_bit)`
 */
/* TODO: Use enum tu_predicate_bit ? But we'll have to include tu_common.h. */
static inline void
cond_reg_exec_pred_start(struct cond_state *state,
                         struct tu_cs *cs,
                         uint32_t pred_bit)
{
   assert(state->stack_depth < TU_COND_EXEC_STACK_SIZE);

   tu_cs_emit_pkt7(cs, CP_COND_REG_EXEC, 2);
   tu_cs_emit(cs, CP_COND_REG_EXEC_0(
      .pred_bit = pred_bit,
      .skip_wait_for_me = true,
      .mode = PRED_TEST,
   ).value);

   state->stack[state->stack_depth] = cs->cur;

   /* Emit dummy DWORD field here */
   tu_cs_emit(cs, RENDER_MODE_CP_COND_REG_EXEC_1_DWORDS(0));

   state->stack_depth++;
}

/* Helpers for bracketing a large sequence of commands of unknown size inside
 * a CP_COND_REG_EXEC packet.
 *
 * The branch is executed: `if (reg == immediate)`
 */
static inline void
cond_reg_exec_cmp_imm_start(struct cond_state *state,
                            struct tu_cs *cs,
                            uint32_t reg,
                            uint32_t immediate)
{
   assert(state->stack_depth < TU_COND_EXEC_STACK_SIZE);

   tu_cs_emit_pkt7(cs, CP_COND_REG_EXEC, 3);
   tu_cs_emit(cs, CP_COND_REG_EXEC_0(
      .reg0 = reg,
      .skip_wait_for_me = true,
      .mode = REG_COMPARE_IMM,
   ).value);
   tu_cs_emit(cs, immediate);

   state->stack[state->stack_depth] = cs->cur;

   /* Emit dummy DWORD field here */
   tu_cs_emit(cs, RENDER_MODE_CP_COND_REG_EXEC_1_DWORDS(0));

   state->stack_depth++;
}

static inline void
cond_else(struct cond_state *state, struct tu_cs *cs)
{
   /* In the `true` branch this will allow us to skip over the else branch. */
   uint32_t *nop_patchpoint = cs->cur;
   tu_cs_emit_pkt7(cs, CP_NOP, 0);

   assert(state->stack_depth > 0);
   state->stack_depth--;

   /* Subtract one here to account for the DWORD field itself. */
   uint32_t cond_len = cs->cur - state->stack[state->stack_depth] - 1;
   *state->stack[state->stack_depth] = cond_len;

   state->stack[state->stack_depth] = nop_patchpoint;
   state->is_else_branch.set(state->stack_depth);
   state->stack_depth++;
}

static inline void
cond_end(struct cond_state *state, const struct tu_cs *cs)
{
   assert(state->stack_depth > 0);
   state->stack_depth--;

   /* Subtract one here to account for the DWORD field itself. */
   uint32_t cond_len = cs->cur - state->stack[state->stack_depth] - 1;

   if (state->is_else_branch.test(state->stack_depth)) {
      *state->stack[state->stack_depth] = pm4_pkt7_hdr(CP_NOP, cond_len);
      state->is_else_branch.clear(state->stack_depth);
   } else {
      *state->stack[state->stack_depth] = cond_len;
   }
}

static inline void
loop_cond_exec_start(struct loop_state *state,
                     struct tu_cs *cs,
                     uint64_t bool_address,
                     uint32_t active_timestamp,
                     uint64_t timestamp_address)
{
   assert(!state->looping);

   state->begin_iova = tu_cs_get_cur_iova(cs);

   tu_cs_emit_pkt7(cs, CP_COND_EXEC, 6);
   tu_cs_emit_qw(cs, bool_address);
   tu_cs_emit_qw(cs, timestamp_address);
   tu_cs_emit(cs, active_timestamp);

   state->cond_exec_dwords = cs->cur;

   /* Emit dummy DWORD field here */
   tu_cs_emit(cs, 0);

   state->looping = true;
}

/* Note: this must be placed at the end of an IB. Not sure if there's a way
 * to work around this restriction.
 */
static inline void
loop_end(struct loop_state *state, struct tu_cs *cs)
{
   assert(state->looping);

   tu_cs_emit_pkt7(cs, CP_INDIRECT_BUFFER_CHAIN, 3);
   tu_cs_emit_qw(cs, state->begin_iova);

   /* Add 1 to include the IB_SIZE dword. Subtract 6 to include the
    * CP_COND_EXEC dwords prior to the DWORD field.
    */
   uint32_t loop_size_in_dwords = cs->cur + 1 - (state->cond_exec_dwords - 6);

   tu_cs_emit(cs, A5XX_CP_INDIRECT_BUFFER_2_IB_SIZE(loop_size_in_dwords));

   /* `7` is the size of the CP_COND_EXEC itself, so it shouldn't be included
    * in the DWORD field.
    */
   assert(cs->cur - state->cond_exec_dwords - 1 == loop_size_in_dwords - 7);
   *state->cond_exec_dwords = loop_size_in_dwords - 7;

   state->looping = false;
}

} /* namespace tu_cs_op */
#endif /* TU_CS_OPS_HPP */
