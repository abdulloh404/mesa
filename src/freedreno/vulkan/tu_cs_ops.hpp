/*
 * Copyright © 2025 Valve Corporation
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

#include "tu_cs.h"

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

struct rmv_dst
rmv_dst_scratch(uint32_t offset)
{
   return { offset, rmv_dst::type::scratch };
}

struct rmv_dst
rmv_dst_reg(uint32_t offset)
{
   return { offset, rmv_dst::type::reg };
}

struct rmv_src
rmv_src_scratch(uint32_t imm)
{
   return { imm, rmv_src::type::scratch };
}

struct rmv_src
rmv_src_reg(uint32_t offset)
{
   return { offset, rmv_src::type::reg };
}

struct rmv_src
rmv_src_imm(uint32_t imm)
{
   return { imm, rmv_src::type::imm };
}

struct mem_src
mem_src_mem(uint64_t offset)
{
   return { offset, mem_src::type::mem };
}

struct mem_src
mem_src_reg(uint32_t offset)
{
   return { offset, mem_src::type::reg };
}

struct mem_dst
mem_dst_mem(uint64_t offset)
{
   return { offset, mem_dst::type::mem };
}

struct mem_dst
mem_dst_reg(uint32_t offset)
{
   return { offset, mem_dst::type::reg };
}

struct mem_op_src
mem_op_src_mem(uint64_t offset)
{
   return { offset, mem_op_src::type::mem };
}

struct mem_op_src
mem_op_src_mem_neg(uint64_t offset)
{
   return { offset, mem_op_src::type::mem, true };
}

struct mem_op_dst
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
            ._64b = count % 2 == 0,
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
      ._64b = count % 2 == 0,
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

} /* namespace tu_cs_op */
#endif /* TU_CS_OPS_HPP */
