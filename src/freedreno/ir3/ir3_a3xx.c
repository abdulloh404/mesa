/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: MIT
 */

/* GPU >= 500 encodes ldg.a/stg.a. */
#define GPU 300

#include "ir3_context.h"
#include "ir3_image.h"

#include "util/format/u_format.h"
#include "util/u_math.h"

/* IR3_CONST_ALLOC_BINDLESS_BASE_ADDRS holds the plain SSBO iovas.
 * a3xx has no bindless descriptor to put them in.
 */
static struct ir3_instruction *
ssbo_base(struct ir3_context *ctx, unsigned idx)
{
   unsigned cb = ir3_const_reg(ir3_const_state(ctx->so),
                               IR3_CONST_ALLOC_BINDLESS_BASE_ADDRS, idx);
   return create_uniform_typed(&ctx->build, cb, TYPE_U32);
}

static struct ir3_instruction *
ssbo_addr(struct ir3_context *ctx, nir_src *ssbo,
          struct ir3_instruction *byte_offset)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *base;

   if (!ctx->so->num_ssbos) {
      ctx->error = true;
      return NULL;
   }

   /* ESSL 3.10 requires a constant block index. Desktop
    * ARB_shader_storage_buffer_object needs fragment SSBOs, which
    * this screen does not advertise, so a dynamic index cannot
    * arrive here.
    */
   if (!nir_src_is_const(*ssbo) ||
       nir_src_as_uint(*ssbo) >= ctx->so->num_ssbos) {
      ctx->error = true;
      return NULL;
   }
   base = ssbo_base(ctx, nir_src_as_uint(*ssbo));

   return ir3_ADD_U(b, base, 0, byte_offset, 0);
}

static struct ir3_instruction *
global_addr(struct ir3_context *ctx, nir_intrinsic_instr *intr,
            struct ir3_instruction *addr)
{
   struct ir3_builder *b = &ctx->build;

   if (intr->intrinsic == nir_intrinsic_load_global ||
       intr->intrinsic == nir_intrinsic_store_global)
      return addr;

   nir_src *offset_src = nir_get_io_offset_src(intr);
   unsigned shift = nir_intrinsic_offset_shift(intr);
   uint32_t base = nir_intrinsic_base(intr);
   struct ir3_instruction *byte_off;

   if (nir_src_is_const(*offset_src)) {
      byte_off = create_immed(b, (base + nir_src_as_uint(*offset_src)) << shift);
   } else {
      byte_off = ir3_get_src(ctx, offset_src)[0];
      if (shift)
         byte_off = ir3_SHL_B(b, byte_off, 0, create_immed(b, shift), 0);
      if (base)
         byte_off = ir3_ADD_U(b, byte_off, 0, create_immed(b, base << shift), 0);
   }

   return ir3_ADD_U(b, addr, 0, byte_off, 0);
}

/* An address outside the buffer faults and hangs this GPU.
 * u8/u16 ldg/stg use a half register.
 */
static struct ir3_instruction *
as_half(struct ir3_builder *b, struct ir3_instruction *value)
{
   struct ir3_instruction *half = ir3_COV(b, value, TYPE_U32, TYPE_U16);

   half->dsts[0]->flags |= IR3_REG_HALF;
   return half;
}

/* Byte offset immediate is 13 bits signed. NIR offsets are unsigned, so
 * stay inside 12 bits. A larger delta is added to the address register.
 */
static struct ir3_instruction *
ldg_stg_base(struct ir3_builder *b, struct ir3_instruction *addr,
             unsigned *imm)
{
   if (*imm < (1u << 12))
      return addr;

   addr = ir3_ADD_U(b, addr, 0, create_immed(b, *imm), 0);
   *imm = 0;
   return addr;
}

static void
emit_ldg(struct ir3_context *ctx, struct ir3_instruction *addr,
         unsigned imm, struct ir3_instruction **dst, unsigned ncomp,
         unsigned bit_size)
{
   struct ir3_builder *b = &ctx->build;
   unsigned comp_bytes = bit_size / 8;
   unsigned last = imm + (ncomp ? (ncomp - 1) * comp_bytes : 0);

   if (last >= (1u << 12)) {
      addr = ir3_ADD_U(b, addr, 0, create_immed(b, imm), 0);
      imm = 0;
   }

   for (unsigned i = 0; i < ncomp; i++) {
      unsigned off = imm + i * comp_bytes;
      struct ir3_instruction *load =
         ir3_LDG(b, addr, 0, create_immed(b, off), 0, create_immed(b, 1), 0);
      load->cat6.type = type_uint_size(bit_size);
      load->cat6.iim_val = 1;
      load->dsts[0]->wrmask = 1;
      load->barrier_class = IR3_BARRIER_BUFFER_R;
      load->barrier_conflict = IR3_BARRIER_BUFFER_W;
      if (bit_size <= 16) {
         load->dsts[0]->flags |= IR3_REG_HALF;
         load = ir3_COV(b, load, TYPE_U16, TYPE_U32);
      }
      dst[i] = load;
   }
}

static void
emit_stg(struct ir3_context *ctx, struct ir3_instruction *addr,
         unsigned imm, struct ir3_instruction *value, unsigned bit_size)
{
   struct ir3_builder *b = &ctx->build;

   if (bit_size <= 16)
      value = as_half(b, value);

   addr = ldg_stg_base(b, addr, &imm);
   struct ir3_instruction *stg =
      ir3_STG(b, addr, 0, create_immed(b, imm), 0, value, 0, create_immed(b, 1), 0);

   stg->cat6.type = type_uint_size(bit_size);
   stg->cat6.iim_val = 1;
   stg->barrier_class = IR3_BARRIER_BUFFER_W;
   stg->barrier_conflict = IR3_BARRIER_BUFFER_R | IR3_BARRIER_BUFFER_W;
   array_insert(ctx->block, ctx->block->keeps, stg);
}

/* src[] = { buffer_index, byte_offset, dword_offset } */
static void
emit_intrinsic_load_ssbo(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                         struct ir3_instruction **dst)
{
   struct ir3_builder *b = &ctx->build;
   unsigned ncomp = intr->num_components;
   unsigned bit_size = intr->def.bit_size;
   unsigned comp_bytes = bit_size / 8;
   struct ir3_instruction *byte_offset = ir3_get_src(ctx, &intr->src[1])[0];
   struct ir3_instruction *base =
      ssbo_addr(ctx, &intr->src[0], byte_offset);

   if (!base) {
      for (unsigned i = 0; i < ncomp; i++)
         dst[i] = create_immed(b, 0);
      return;
   }

   for (unsigned i = 0; i < ncomp; i++)
      emit_ldg(ctx, base, i * comp_bytes, &dst[i], 1, bit_size);
}

/* src[] = { value, block_index, byte_offset, dword_offset } */
static void
emit_intrinsic_store_ssbo(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   unsigned ncomp = nir_intrinsic_src_components(intr, 0);
   unsigned bit_size = intr->src[0].ssa->bit_size;
   unsigned comp_bytes = bit_size / 8;
   unsigned wrmask = nir_intrinsic_write_mask(intr);
   struct ir3_instruction *const *value = ir3_get_src(ctx, &intr->src[0]);
   struct ir3_instruction *byte_offset = ir3_get_src(ctx, &intr->src[2])[0];
   struct ir3_instruction *base =
      ssbo_addr(ctx, &intr->src[1], byte_offset);

   if (!base)
      return;

   for (unsigned i = 0; i < ncomp; i++) {
      if (!(wrmask & (1u << i)))
         continue;
      emit_stg(ctx, base, i * comp_bytes, value[i], bit_size);
   }
}

static void
emit_intrinsic_load_global(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                           struct ir3_instruction **dst)
{
   unsigned ncomp = intr->num_components;
   unsigned comp_bytes = intr->def.bit_size / 8;
   struct ir3_instruction *base =
      global_addr(ctx, intr, ir3_get_src(ctx, &intr->src[0])[0]);

   for (unsigned i = 0; i < ncomp; i++)
      emit_ldg(ctx, base, i * comp_bytes, &dst[i], 1, intr->def.bit_size);
}

static void
emit_intrinsic_store_global(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   unsigned ncomp = nir_intrinsic_src_components(intr, 0);
   unsigned bit_size = intr->src[0].ssa->bit_size;
   unsigned comp_bytes = bit_size / 8;
   struct ir3_instruction *const *value = ir3_get_src(ctx, &intr->src[0]);
   struct ir3_instruction *base =
      global_addr(ctx, intr, ir3_get_src(ctx, &intr->src[1])[0]);

   for (unsigned i = 0; i < ncomp; i++)
      emit_stg(ctx, base, i * comp_bytes, value[i], bit_size);
}

static void
emit_unsupported(struct ir3_context *ctx, unsigned n,
                 struct ir3_instruction **dst)
{
   ctx->error = true;
   if (!dst)
      return;
   for (unsigned i = 0; i < n; i++)
      dst[i] = create_immed(&ctx->build, 0);
}

static void
emit_intrinsic_load_uav(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                        struct ir3_instruction **dst)
{
   emit_unsupported(ctx, intr->def.num_components, dst);
}

/* Eight dwords per image: iova, row pitch, layer stride, cpp, w, h, d,
 * and a pad dword.
 */
static bool
image_info(struct ir3_context *ctx, nir_src *src, unsigned *cb)
{
   const struct ir3_const_state *const_state = ir3_const_state(ctx->so);

   /* A non-constant image index is rejected. ESSL 3.10 image
    * variables are not dynamically indexed.
    */
   if (!nir_src_is_const(*src)) {
      ctx->error = true;
      return false;
   }

   unsigned idx = nir_src_as_uint(*src);
   if (!(const_state->image_dims.mask & (1u << idx))) {
      ctx->error = true;
      return false;
   }

   *cb = ir3_const_reg(const_state, IR3_CONST_ALLOC_IMAGE_DIMS,
                       const_state->image_dims.off[idx]);
   return true;
}

/* mull.u is 16x16. A pitch or layer stride of 64 KiB or more needs the
 * full 32-bit sequence, mull.u plus two madsh.m16.
 */
static struct ir3_instruction *
mul_u32(struct ir3_builder *b, struct ir3_instruction *a,
        struct ir3_instruction *c)
{
   struct ir3_instruction *prod = ir3_MULL_U(b, a, 0, c, 0);

   prod = ir3_MADSH_M16(b, a, 0, c, 0, prod, 0);
   return ir3_MADSH_M16(b, c, 0, a, 0, prod, 0);
}

static struct ir3_instruction *
image_addr(struct ir3_context *ctx, nir_intrinsic_instr *intr,
           struct ir3_instruction *const *coords, unsigned cb)
{
   struct ir3_builder *b = &ctx->build;
   unsigned ncoords = ir3_get_image_coords(intr, NULL);
   struct ir3_instruction *base = create_uniform_typed(b, cb + 0, TYPE_U32);
   struct ir3_instruction *pitch = create_uniform_typed(b, cb + 1, TYPE_U32);
   struct ir3_instruction *layer = create_uniform_typed(b, cb + 2, TYPE_U32);
   struct ir3_instruction *cpp = create_uniform_typed(b, cb + 3, TYPE_U32);
   struct ir3_instruction *zero = create_immed(b, 0);
   /* cpp is at most 16, so a 24-bit product covers the texture. */
   struct ir3_instruction *off = ir3_MAD_U24(b, coords[0], 0, cpp, 0, zero, 0);

   if (ncoords > 1)
      off = ir3_ADD_U(b, off, 0, mul_u32(b, coords[1], pitch), 0);
   if (ncoords > 2)
      off = ir3_ADD_U(b, off, 0, mul_u32(b, coords[2], layer), 0);

   return ir3_ADD_U(b, base, 0, off, 0);
}

static struct ir3_instruction *
emit_image_atomic(struct ir3_context *ctx, nir_atomic_op op,
                  struct ir3_instruction *addr, struct ir3_instruction *data,
                  type_t *type)
{
   struct ir3_builder *b = &ctx->build;

   switch (op) {
   case nir_atomic_op_iadd:
      return ir3_ATOMIC_G_ADD(b, addr, 0, data, 0);
   case nir_atomic_op_imin:
      *type = TYPE_S32;
      return ir3_ATOMIC_G_MIN(b, addr, 0, data, 0);
   case nir_atomic_op_umin:
      return ir3_ATOMIC_G_MIN(b, addr, 0, data, 0);
   case nir_atomic_op_imax:
      *type = TYPE_S32;
      return ir3_ATOMIC_G_MAX(b, addr, 0, data, 0);
   case nir_atomic_op_umax:
      return ir3_ATOMIC_G_MAX(b, addr, 0, data, 0);
   case nir_atomic_op_iand:
      return ir3_ATOMIC_G_AND(b, addr, 0, data, 0);
   case nir_atomic_op_ior:
      return ir3_ATOMIC_G_OR(b, addr, 0, data, 0);
   case nir_atomic_op_ixor:
      return ir3_ATOMIC_G_XOR(b, addr, 0, data, 0);
   case nir_atomic_op_xchg:
      return ir3_ATOMIC_G_XCHG(b, addr, 0, data, 0);
   case nir_atomic_op_cmpxchg:
      return ir3_ATOMIC_G_CMPXCHG(b, addr, 0, data, 0);
   default:
      return NULL;
   }
}

/* atomic.g returns per lane. It does not broadcast one quad result. */
static struct ir3_instruction *
emit_intrinsic_atomic_ssbo(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   nir_atomic_op op = nir_intrinsic_atomic_op(intr);
   type_t type = nir_atomic_op_type(op) == nir_type_int ? TYPE_S32 : TYPE_U32;
   struct ir3_instruction *byte_offset = ir3_get_src(ctx, &intr->src[1])[0];
   struct ir3_instruction *addr = ssbo_addr(ctx, &intr->src[0], byte_offset);
   struct ir3_instruction *data = ir3_get_src(ctx, &intr->src[2])[0];
   struct ir3_instruction *atomic;

   if (!addr)
      return create_immed(b, 0);

   if (op == nir_atomic_op_cmpxchg) {
      struct ir3_instruction *cmp = ir3_get_src(ctx, &intr->src[3])[0];
      data = ir3_collect(b, cmp, data);
   }

   switch (op) {
   case nir_atomic_op_iadd:
      atomic = ir3_ATOMIC_G_ADD(b, addr, 0, data, 0);
      break;
   case nir_atomic_op_imin:
      atomic = ir3_ATOMIC_G_MIN(b, addr, 0, data, 0);
      type = TYPE_S32;
      break;
   case nir_atomic_op_umin:
      atomic = ir3_ATOMIC_G_MIN(b, addr, 0, data, 0);
      break;
   case nir_atomic_op_imax:
      atomic = ir3_ATOMIC_G_MAX(b, addr, 0, data, 0);
      type = TYPE_S32;
      break;
   case nir_atomic_op_umax:
      atomic = ir3_ATOMIC_G_MAX(b, addr, 0, data, 0);
      break;
   case nir_atomic_op_iand:
      atomic = ir3_ATOMIC_G_AND(b, addr, 0, data, 0);
      break;
   case nir_atomic_op_ior:
      atomic = ir3_ATOMIC_G_OR(b, addr, 0, data, 0);
      break;
   case nir_atomic_op_ixor:
      atomic = ir3_ATOMIC_G_XOR(b, addr, 0, data, 0);
      break;
   case nir_atomic_op_xchg:
      atomic = ir3_ATOMIC_G_XCHG(b, addr, 0, data, 0);
      break;
   case nir_atomic_op_cmpxchg:
      atomic = ir3_ATOMIC_G_CMPXCHG(b, addr, 0, data, 0);
      break;
   default:
      emit_unsupported(ctx, 0, NULL);
      return create_immed(b, 0);
   }

   atomic->cat6.iim_val = 1;
   atomic->cat6.d = 1;
   atomic->cat6.type = type;
   atomic->barrier_class = IR3_BARRIER_BUFFER_W;
   atomic->barrier_conflict = IR3_BARRIER_BUFFER_R | IR3_BARRIER_BUFFER_W;
   atomic->dsts[0]->wrmask = 1;
   array_insert(ctx->block, ctx->block->keeps, atomic);
   return atomic;
}

static struct ir3_instruction *
imm(struct ir3_builder *b, uint32_t v)
{
   return create_immed(b, v);
}

static struct ir3_instruction *
cmp_u(struct ir3_builder *b, struct ir3_instruction *a,
      struct ir3_instruction *c, unsigned cond)
{
   struct ir3_instruction *d = ir3_CMPS_U(b, a, 0, c, 0);
   d->cat2.condition = cond;
   return d;
}

static struct ir3_instruction *
sel_u(struct ir3_builder *b, struct ir3_instruction *cond,
      struct ir3_instruction *when_true, struct ir3_instruction *when_false)
{
   return ir3_SEL_B32(b, when_true, 0, cond, 0, when_false, 0);
}

/* f32->f16 bits in the low 16 of a full register. The packer shifts
 * that word. cov.f32f16 writes a half register. Moving that half into
 * the full register, then converting the next component, overwrote it
 * before the store read it, and the stored word was 0 or scrambled.
 */
static struct ir3_instruction *
f32_to_f16_bits(struct ir3_builder *b, struct ir3_instruction *bits)
{
   struct ir3_instruction *abs =
      ir3_AND_B(b, bits, 0, imm(b, 0x7fffffff), 0);
   struct ir3_instruction *sign =
      ir3_AND_B(b, ir3_SHR_B(b, bits, 0, imm(b, 16), 0), 0, imm(b, 0x8000), 0);
   struct ir3_instruction *exp =
      ir3_AND_B(b, ir3_SHR_B(b, abs, 0, imm(b, 23), 0), 0, imm(b, 0xff), 0);
   struct ir3_instruction *mant =
      ir3_AND_B(b, abs, 0, imm(b, 0x7fffff), 0);

   struct ir3_instruction *exp16 =
      ir3_ADD_U(b, exp, 0, imm(b, (uint32_t)-112), 0);
   struct ir3_instruction *half_m =
      ir3_SHR_B(b, mant, 0, imm(b, 13), 0);
   struct ir3_instruction *rem =
      ir3_AND_B(b, mant, 0, imm(b, 0x1fff), 0);
   struct ir3_instruction *lsb = ir3_AND_B(b, half_m, 0, imm(b, 1), 0);
   struct ir3_instruction *gt =
      cmp_u(b, rem, imm(b, 0x1000), IR3_COND_GT);
   struct ir3_instruction *eq =
      cmp_u(b, rem, imm(b, 0x1000), IR3_COND_EQ);
   struct ir3_instruction *inc =
      sel_u(b, gt, imm(b, 1), sel_u(b, eq, lsb, imm(b, 0)));
   half_m = ir3_ADD_U(b, half_m, 0, inc, 0);
   struct ir3_instruction *carry =
      cmp_u(b, half_m, imm(b, 0x400), IR3_COND_GE);
   half_m = sel_u(b, carry, imm(b, 0), half_m);
   exp16 = ir3_ADD_U(b, exp16, 0, sel_u(b, carry, imm(b, 1), imm(b, 0)), 0);
   struct ir3_instruction *norm =
      ir3_OR_B(b, ir3_SHL_B(b, exp16, 0, imm(b, 10), 0), 0,
               ir3_AND_B(b, half_m, 0, imm(b, 0x3ff), 0), 0);
   struct ir3_instruction *overflow =
      cmp_u(b, exp16, imm(b, 31), IR3_COND_GE);
   norm = sel_u(b, overflow, imm(b, 0x7c00), norm);

   struct ir3_instruction *shift =
      ir3_SUB_U(b, imm(b, 126), 0, exp, 0);
   struct ir3_instruction *sig =
      ir3_OR_B(b, mant, 0, imm(b, 0x800000), 0);
   struct ir3_instruction *sub =
      ir3_SHR_B(b, sig, 0, shift, 0);
   struct ir3_instruction *one_shift =
      ir3_SHL_B(b, imm(b, 1), 0, shift, 0);
   struct ir3_instruction *rem_mask =
      ir3_ADD_U(b, one_shift, 0, imm(b, (uint32_t)-1), 0);
   struct ir3_instruction *srem = ir3_AND_B(b, sig, 0, rem_mask, 0);
   struct ir3_instruction *half_bit =
      ir3_SHR_B(b, one_shift, 0, imm(b, 1), 0);
   struct ir3_instruction *sgt = cmp_u(b, srem, half_bit, IR3_COND_GT);
   struct ir3_instruction *seq = cmp_u(b, srem, half_bit, IR3_COND_EQ);
   struct ir3_instruction *slsb = ir3_AND_B(b, sub, 0, imm(b, 1), 0);
   sub = ir3_ADD_U(b, sub, 0,
                   sel_u(b, sgt, imm(b, 1), sel_u(b, seq, slsb, imm(b, 0))),
                   0);
   sub = ir3_OR_B(b, sign, 0, ir3_AND_B(b, sub, 0, imm(b, 0x3ff), 0), 0);

   struct ir3_instruction *is_nan =
      cmp_u(b, abs, imm(b, 0x7f800000), IR3_COND_GT);
   struct ir3_instruction *is_special =
      cmp_u(b, abs, imm(b, 0x7f800000), IR3_COND_GE);
   struct ir3_instruction *is_sub =
      cmp_u(b, abs, imm(b, 0x38800000), IR3_COND_LT);
   struct ir3_instruction *too_small =
      cmp_u(b, abs, imm(b, 0x33000000), IR3_COND_LT);
   struct ir3_instruction *nan_bits =
      ir3_OR_B(b, sign, 0, imm(b, 0x7e00), 0);
   struct ir3_instruction *inf_bits =
      ir3_OR_B(b, sign, 0, imm(b, 0x7c00), 0);
   struct ir3_instruction *special = sel_u(b, is_nan, nan_bits, inf_bits);
   struct ir3_instruction *sub_or_zero = sel_u(b, too_small, sign, sub);
   struct ir3_instruction *body =
      sel_u(b, is_sub, sub_or_zero, ir3_OR_B(b, sign, 0, norm, 0));
   return sel_u(b, is_special, special, body);
}

static struct ir3_instruction *
f16_to_f32_bits(struct ir3_builder *b, struct ir3_instruction *bits)
{
   struct ir3_instruction *h = ir3_AND_B(b, bits, 0, imm(b, 0xffff), 0);
   struct ir3_instruction *sign =
      ir3_SHL_B(b, ir3_AND_B(b, h, 0, imm(b, 0x8000), 0), 0, imm(b, 16), 0);
   struct ir3_instruction *exp =
      ir3_AND_B(b, ir3_SHR_B(b, h, 0, imm(b, 10), 0), 0, imm(b, 0x1f), 0);
   struct ir3_instruction *mant = ir3_AND_B(b, h, 0, imm(b, 0x3ff), 0);
   struct ir3_instruction *norm =
      ir3_OR_B(b, sign, 0,
               ir3_OR_B(b,
                        ir3_SHL_B(b, ir3_ADD_U(b, exp, 0, imm(b, 112), 0), 0,
                                  imm(b, 23), 0),
                        0, ir3_SHL_B(b, mant, 0, imm(b, 13), 0), 0),
               0);
   struct ir3_instruction *inf =
      ir3_OR_B(b, sign, 0,
               ir3_OR_B(b, imm(b, 0x7f800000), 0,
                        ir3_SHL_B(b, mant, 0, imm(b, 13), 0), 0),
               0);

   struct ir3_instruction *clz = ir3_CLZ_B(b, mant, 0);
   struct ir3_instruction *fexp =
      ir3_SUB_U(b, imm(b, 134), 0, clz, 0);
   struct ir3_instruction *shift =
      ir3_SUB_U(b, clz, 0, imm(b, 8), 0);
   struct ir3_instruction *fm =
      ir3_AND_B(b, ir3_SHL_B(b, mant, 0, shift, 0), 0, imm(b, 0x7fffff), 0);
   struct ir3_instruction *sub =
      ir3_OR_B(b, sign, 0,
               ir3_OR_B(b, ir3_SHL_B(b, fexp, 0, imm(b, 23), 0), 0, fm, 0), 0);

   struct ir3_instruction *zero_exp =
      cmp_u(b, exp, imm(b, 0), IR3_COND_EQ);
   struct ir3_instruction *max_exp =
      cmp_u(b, exp, imm(b, 31), IR3_COND_EQ);
   struct ir3_instruction *zero_mant =
      cmp_u(b, mant, imm(b, 0), IR3_COND_EQ);
   struct ir3_instruction *sub_or_zero = sel_u(b, zero_mant, sign, sub);
   return sel_u(b, max_exp, inf, sel_u(b, zero_exp, sub_or_zero, norm));
}

/* Unsigned float, 5-bit exponent (bias 15), no sign. R11G11B10 uses this. */
static struct ir3_instruction *
f32_to_ufloat_bits(struct ir3_builder *b, struct ir3_instruction *bits,
                   unsigned mant_bits)
{
   unsigned mant_mask = (1u << mant_bits) - 1u;
   unsigned shift_n = 23 - mant_bits;
   struct ir3_instruction *neg =
      cmp_u(b, bits, imm(b, 0x80000000), IR3_COND_GE);
   struct ir3_instruction *abs =
      ir3_AND_B(b, bits, 0, imm(b, 0x7fffffff), 0);
   struct ir3_instruction *exp =
      ir3_AND_B(b, ir3_SHR_B(b, abs, 0, imm(b, 23), 0), 0, imm(b, 0xff), 0);
   struct ir3_instruction *mant =
      ir3_AND_B(b, abs, 0, imm(b, 0x7fffff), 0);

   struct ir3_instruction *exp_n =
      ir3_ADD_U(b, exp, 0, imm(b, (uint32_t)-112), 0);
   struct ir3_instruction *half_m =
      ir3_SHR_B(b, mant, 0, imm(b, shift_n), 0);
   struct ir3_instruction *rem =
      ir3_AND_B(b, mant, 0, imm(b, (1u << shift_n) - 1u), 0);
   struct ir3_instruction *lsb = ir3_AND_B(b, half_m, 0, imm(b, 1), 0);
   struct ir3_instruction *gt =
      cmp_u(b, rem, imm(b, 1u << (shift_n - 1)), IR3_COND_GT);
   struct ir3_instruction *eq =
      cmp_u(b, rem, imm(b, 1u << (shift_n - 1)), IR3_COND_EQ);
   struct ir3_instruction *inc =
      sel_u(b, gt, imm(b, 1), sel_u(b, eq, lsb, imm(b, 0)));
   half_m = ir3_ADD_U(b, half_m, 0, inc, 0);
   struct ir3_instruction *carry =
      cmp_u(b, half_m, imm(b, 1u << mant_bits), IR3_COND_GE);
   half_m = sel_u(b, carry, imm(b, 0), half_m);
   exp_n = ir3_ADD_U(b, exp_n, 0, sel_u(b, carry, imm(b, 1), imm(b, 0)), 0);
   struct ir3_instruction *norm =
      ir3_OR_B(b, ir3_SHL_B(b, exp_n, 0, imm(b, mant_bits), 0), 0,
               ir3_AND_B(b, half_m, 0, imm(b, mant_mask), 0), 0);
   struct ir3_instruction *overflow =
      cmp_u(b, exp_n, imm(b, 31), IR3_COND_GE);
   /* Finite values do not overflow to infinity. 65024 and 64512 are the
    * largest finite 11-bit and 10-bit values.
    */
   uint32_t max_finite = (30u << mant_bits) | mant_mask;
   norm = sel_u(b, overflow, imm(b, max_finite), norm);

   struct ir3_instruction *is_nan =
      cmp_u(b, abs, imm(b, 0x7f800000), IR3_COND_GT);
   struct ir3_instruction *is_special =
      cmp_u(b, abs, imm(b, 0x7f800000), IR3_COND_GE);
   struct ir3_instruction *is_sub =
      cmp_u(b, abs, imm(b, 0x38800000), IR3_COND_LT);
   struct ir3_instruction *too_small =
      cmp_u(b, abs, imm(b, (112u - mant_bits) << 23), IR3_COND_LT);
   struct ir3_instruction *nan_bits = imm(b, (31u << mant_bits) | 1u);
   struct ir3_instruction *inf_bits = imm(b, 31u << mant_bits);
   struct ir3_instruction *special = sel_u(b, is_nan, nan_bits, inf_bits);
   float max_f = mant_bits == 6 ? 65024.0f : 64512.0f;
   struct ir3_instruction *too_big =
      cmp_u(b, abs, imm(b, fui(max_f)), IR3_COND_GT);

   /* Min-normal is 2^-14, so this is not the f16 shift. The hidden 1
    * lands in a mant_bits-wide subnormal field at 136 - mant_bits - exp.
    */
   struct ir3_instruction *shift =
      ir3_SUB_U(b, imm(b, 136 - mant_bits), 0, exp, 0);
   struct ir3_instruction *sig =
      ir3_OR_B(b, mant, 0, imm(b, 0x800000), 0);
   struct ir3_instruction *sub =
      ir3_SHR_B(b, sig, 0, shift, 0);
   struct ir3_instruction *one_shift =
      ir3_SHL_B(b, imm(b, 1), 0, shift, 0);
   struct ir3_instruction *rem_mask =
      ir3_ADD_U(b, one_shift, 0, imm(b, (uint32_t)-1), 0);
   struct ir3_instruction *srem = ir3_AND_B(b, sig, 0, rem_mask, 0);
   struct ir3_instruction *half_bit =
      ir3_SHR_B(b, one_shift, 0, imm(b, 1), 0);
   struct ir3_instruction *sgt = cmp_u(b, srem, half_bit, IR3_COND_GT);
   struct ir3_instruction *seq = cmp_u(b, srem, half_bit, IR3_COND_EQ);
   struct ir3_instruction *slsb = ir3_AND_B(b, sub, 0, imm(b, 1), 0);
   sub = ir3_ADD_U(b, sub, 0,
                   sel_u(b, sgt, imm(b, 1), sel_u(b, seq, slsb, imm(b, 0))),
                   0);
   struct ir3_instruction *sub_carry =
      cmp_u(b, sub, imm(b, 1u << mant_bits), IR3_COND_GE);
   sub = sel_u(b, sub_carry, imm(b, 1u << mant_bits),
               ir3_AND_B(b, sub, 0, imm(b, mant_mask), 0));
   struct ir3_instruction *sub_or_zero = sel_u(b, too_small, imm(b, 0), sub);
   struct ir3_instruction *body = sel_u(b, is_sub, sub_or_zero, norm);
   body = sel_u(b, too_big, imm(b, max_finite), body);
   body = sel_u(b, neg, imm(b, 0), sel_u(b, is_special, special, body));
   /* A negative NaN still has to come out as a NaN, not zero. */
   return sel_u(b, is_nan, nan_bits, body);
}

static struct ir3_instruction *
ufloat_to_f32_bits(struct ir3_builder *b, struct ir3_instruction *bits,
                   unsigned mant_bits)
{
   unsigned mant_mask = (1u << mant_bits) - 1u;
   struct ir3_instruction *h =
      ir3_AND_B(b, bits, 0, imm(b, (31u << mant_bits) | mant_mask), 0);
   struct ir3_instruction *exp =
      ir3_AND_B(b, ir3_SHR_B(b, h, 0, imm(b, mant_bits), 0), 0, imm(b, 0x1f), 0);
   struct ir3_instruction *mant =
      ir3_AND_B(b, h, 0, imm(b, mant_mask), 0);
   struct ir3_instruction *norm =
      ir3_OR_B(b, ir3_SHL_B(b, ir3_ADD_U(b, exp, 0, imm(b, 112), 0), 0,
                            imm(b, 23), 0),
               0, ir3_SHL_B(b, mant, 0, imm(b, 23 - mant_bits), 0), 0);
   struct ir3_instruction *inf =
      ir3_OR_B(b, imm(b, 0x7f800000), 0, mant, 0);
   struct ir3_instruction *clz = ir3_CLZ_B(b, mant, 0);
   struct ir3_instruction *fexp =
      ir3_SUB_U(b, imm(b, 144 - mant_bits), 0, clz, 0);
   struct ir3_instruction *shift =
      ir3_SUB_U(b, clz, 0, imm(b, 32 - 23 - 1), 0);
   struct ir3_instruction *fm =
      ir3_AND_B(b, ir3_SHL_B(b, mant, 0, shift, 0), 0, imm(b, 0x7fffff), 0);
   struct ir3_instruction *sub =
      ir3_OR_B(b, ir3_SHL_B(b, fexp, 0, imm(b, 23), 0), 0, fm, 0);
   struct ir3_instruction *zero_exp = cmp_u(b, exp, imm(b, 0), IR3_COND_EQ);
   struct ir3_instruction *max_exp = cmp_u(b, exp, imm(b, 31), IR3_COND_EQ);
   struct ir3_instruction *zero_mant = cmp_u(b, mant, imm(b, 0), IR3_COND_EQ);
   struct ir3_instruction *sub_or_zero = sel_u(b, zero_mant, imm(b, 0), sub);
   return sel_u(b, max_exp, inf, sel_u(b, zero_exp, sub_or_zero, norm));
}

struct a3xx_image_chan {
   unsigned size;
   unsigned shift;
   const struct util_format_channel_description *ch;
};

static unsigned
a3xx_image_channels(const struct util_format_description *desc,
                    struct a3xx_image_chan ch[4])
{
   unsigned n = 0;

   if (!desc)
      return 0;

   for (unsigned i = 0; i < desc->nr_channels; i++) {
      if (desc->channel[i].type == UTIL_FORMAT_TYPE_VOID ||
          desc->channel[i].size == 0)
         continue;
      if (n == 4)
         break;
      ch[n].size = desc->channel[i].size;
      ch[n].shift = desc->channel[i].shift;
      ch[n].ch = &desc->channel[i];
      n++;
   }
   return n;
}

static struct ir3_instruction *
pack_channel(struct ir3_builder *b, struct ir3_instruction *v,
             const struct util_format_channel_description *ch)
{
   unsigned bits = ch->size;

   if (bits >= 32)
      return v;

   if (ch->type == UTIL_FORMAT_TYPE_FLOAT) {
      if (bits == 16)
         return f32_to_f16_bits(b, v);
      return f32_to_ufloat_bits(b, v, bits - 5);
   }

   if (ch->normalized && ch->type == UTIL_FORMAT_TYPE_UNSIGNED) {
      struct ir3_instruction *zero = create_immed_typed(b, 0, TYPE_F32);
      struct ir3_instruction *one = create_immed_typed(b, fui(1.0f), TYPE_F32);
      float scale = (float)((1u << bits) - 1u);
      struct ir3_instruction *c =
         ir3_MIN_F(b, ir3_MAX_F(b, v, 0, zero, 0), 0, one, 0);
      c = ir3_RNDNE_F(b, ir3_MUL_F(b, c, 0,
                                   create_immed_typed(b, fui(scale), TYPE_F32),
                                   0),
                      0);
      return ir3_COV(b, c, TYPE_F32, TYPE_U32);
   }

   if (ch->normalized && ch->type == UTIL_FORMAT_TYPE_SIGNED) {
      struct ir3_instruction *lo = create_immed_typed(b, fui(-1.0f), TYPE_F32);
      struct ir3_instruction *hi = create_immed_typed(b, fui(1.0f), TYPE_F32);
      float scale = (float)((1u << (bits - 1)) - 1u);
      struct ir3_instruction *c =
         ir3_MIN_F(b, ir3_MAX_F(b, v, 0, lo, 0), 0, hi, 0);
      c = ir3_RNDNE_F(b, ir3_MUL_F(b, c, 0,
                                   create_immed_typed(b, fui(scale), TYPE_F32),
                                   0),
                      0);
      return ir3_COV(b, c, TYPE_F32, TYPE_S32);
   }

   return v;
}

static struct ir3_instruction *
unpack_channel(struct ir3_builder *b, struct ir3_instruction *word,
               unsigned shift, const struct util_format_channel_description *ch)
{
   unsigned bits = ch->size;
   struct ir3_instruction *v = word;

   if (shift)
      v = ir3_SHR_B(b, v, 0, imm(b, shift), 0);
   if (bits >= 32)
      return v;

   if (ch->pure_integer && ch->type == UTIL_FORMAT_TYPE_SIGNED) {
      unsigned up = 32 - bits;
      return ir3_ASHR_B(b, ir3_SHL_B(b, v, 0, imm(b, up), 0), 0, imm(b, up), 0);
   }

   if (ch->pure_integer)
      return ir3_AND_B(b, v, 0, imm(b, (1u << bits) - 1u), 0);

   if (ch->type == UTIL_FORMAT_TYPE_FLOAT) {
      if (bits == 16)
         return f16_to_f32_bits(b, v);
      return ufloat_to_f32_bits(b, v, bits - 5);
   }

   if (ch->normalized && ch->type == UTIL_FORMAT_TYPE_SIGNED) {
      unsigned up = 32 - bits;
      float scale = 1.0f / (float)((1u << (bits - 1)) - 1u);
      v = ir3_ASHR_B(b, ir3_SHL_B(b, v, 0, imm(b, up), 0), 0, imm(b, up), 0);
      v = ir3_COV(b, v, TYPE_S32, TYPE_F32);
      return ir3_MUL_F(b, v, 0, create_immed_typed(b, fui(scale), TYPE_F32), 0);
   }

   v = ir3_AND_B(b, v, 0, imm(b, (1u << bits) - 1u), 0);
   if (ch->normalized) {
      float scale = 1.0f / (float)((1u << bits) - 1u);
      v = ir3_COV(b, v, TYPE_U32, TYPE_F32);
      return ir3_MUL_F(b, v, 0, create_immed_typed(b, fui(scale), TYPE_F32), 0);
   }
   return v;
}

/* imageLoad of a format with no alpha returns 1 in that component. */
static struct ir3_instruction *
image_missing(struct ir3_builder *b, const struct a3xx_image_chan *ch,
              unsigned nchan, unsigned comp)
{
   if (comp == 3 && nchan < 4) {
      if (nchan && ch[0].ch->pure_integer)
         return create_immed(b, 1);
      return create_immed_typed(b, fui(1.0f), TYPE_F32);
   }
   return create_immed(b, 0);
}

static void
emit_intrinsic_load_image(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                          struct ir3_instruction **dst)
{
   struct ir3_builder *b = &ctx->build;
   enum pipe_format format = nir_intrinsic_format(intr);
   const struct util_format_description *desc = util_format_description(format);
   struct a3xx_image_chan ch[4];
   unsigned nchan = a3xx_image_channels(desc, ch);
   unsigned cb, i;
   struct ir3_instruction *addr;
   struct ir3_instruction *words[4] = {0};

   if (!image_info(ctx, &intr->src[0], &cb)) {
      emit_unsupported(ctx, intr->def.num_components, dst);
      return;
   }

   addr = image_addr(ctx, intr, ir3_get_src(ctx, &intr->src[1]), cb);
   unsigned span = nchan ? ch[nchan - 1].shift + ch[nchan - 1].size : 32;
   /* A 1- or 2-byte texel is not a dword. A 32-bit ldg overwrites the
    * next texel and faults on the last one of a tight row.
    */
   if (span <= 16) {
      emit_ldg(ctx, addr, 0, &words[0], 1, span <= 8 ? 8 : 16);
   } else {
      unsigned nwords = MAX2(DIV_ROUND_UP(span, 32), 1);
      for (i = 0; i < nwords; i++)
         emit_ldg(ctx, addr, i * 4, &words[i], 1, 32);
   }

   for (i = 0; i < intr->def.num_components; i++) {
      if (i < nchan)
         dst[i] = unpack_channel(b, words[ch[i].shift / 32], ch[i].shift % 32,
                                 ch[i].ch);
      else
         dst[i] = image_missing(b, ch, nchan, i);
   }
}

static void
emit_intrinsic_store_image(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   enum pipe_format format = nir_intrinsic_format(intr);
   const struct util_format_description *desc = util_format_description(format);
   struct a3xx_image_chan ch[4];
   unsigned nchan = a3xx_image_channels(desc, ch);
   unsigned cb;
   struct ir3_instruction *const *value = ir3_get_src(ctx, &intr->src[3]);
   struct ir3_instruction *addr;
   bool wide = nchan > 0;

   if (!image_info(ctx, &intr->src[0], &cb)) {
      ctx->error = true;
      return;
   }
   if (!nchan) {
      ctx->error = true;
      return;
   }

   for (unsigned i = 0; i < nchan; i++) {
      if (ch[i].size < 32)
         wide = false;
   }

   addr = image_addr(ctx, intr, ir3_get_src(ctx, &intr->src[1]), cb);

   if (wide) {
      for (unsigned i = 0; i < nchan; i++) {
         emit_stg(ctx, addr, i * 4, pack_channel(b, value[i], ch[i].ch), 32);
      }
      return;
   }

   unsigned span = ch[nchan - 1].shift + ch[nchan - 1].size;
   unsigned bits = span <= 8 ? 8 : span <= 16 ? 16 : 32;
   unsigned nwords = bits < 32 ? 1 : DIV_ROUND_UP(span, 32);
   for (unsigned w = 0; w < nwords; w++) {
      struct ir3_instruction *word = create_immed(b, 0);

      for (unsigned c = 0; c < nchan; c++) {
         if (ch[c].shift / 32 != w)
            continue;
         struct ir3_instruction *part = pack_channel(b, value[c], ch[c].ch);
         part = ir3_AND_B(b, part, 0, imm(b, (1u << ch[c].size) - 1u), 0);
         if (ch[c].shift % 32)
            part = ir3_SHL_B(b, part, 0, imm(b, ch[c].shift % 32), 0);
         word = ir3_OR_B(b, word, 0, part, 0);
      }
      emit_stg(ctx, addr, bits < 32 ? 0 : w * 4, word, bits);
   }
}

static struct ir3_instruction *
emit_intrinsic_atomic_image(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   unsigned cb;
   nir_atomic_op op = nir_intrinsic_atomic_op(intr);
   type_t type = nir_atomic_op_type(op) == nir_type_int ? TYPE_S32 : TYPE_U32;
   struct ir3_instruction *data = ir3_get_src(ctx, &intr->src[3])[0];
   struct ir3_instruction *addr, *atomic;

   if (!image_info(ctx, &intr->src[0], &cb))
      return create_immed(b, 0);

   if (op == nir_atomic_op_cmpxchg) {
      struct ir3_instruction *cmp = ir3_get_src(ctx, &intr->src[4])[0];
      data = ir3_collect(b, cmp, data);
   }

   addr = image_addr(ctx, intr, ir3_get_src(ctx, &intr->src[1]), cb);
   atomic = emit_image_atomic(ctx, op, addr, data, &type);
   if (!atomic) {
      emit_unsupported(ctx, 0, NULL);
      return create_immed(b, 0);
   }

   atomic->cat6.iim_val = 1;
   atomic->cat6.d = 1;
   atomic->cat6.type = type;
   atomic->barrier_class = IR3_BARRIER_BUFFER_W;
   atomic->barrier_conflict = IR3_BARRIER_BUFFER_R | IR3_BARRIER_BUFFER_W;
   atomic->dsts[0]->wrmask = 1;
   array_insert(ctx->block, ctx->block->keeps, atomic);
   return atomic;
}

static void
emit_intrinsic_image_size(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                          struct ir3_instruction **dst)
{
   struct ir3_builder *b = &ctx->build;
   unsigned cb, i;

   if (!image_info(ctx, &intr->src[0], &cb)) {
      emit_unsupported(ctx, intr->def.num_components, dst);
      return;
   }

   for (i = 0; i < intr->def.num_components; i++)
      dst[i] = create_uniform_typed(b, cb + 4 + i, TYPE_U32);
}

static struct ir3_instruction *
emit_intrinsic_atomic_global(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   emit_unsupported(ctx, 0, NULL);
   return create_immed(&ctx->build, 0);
}

static struct ir3_instruction *
cs_dp(struct ir3_context *ctx, unsigned dword)
{
   unsigned r = ir3_const_reg(ir3_const_state(ctx->so),
                              IR3_CONST_ALLOC_DRIVER_PARAMS, dword);

   return create_uniform_typed(&ctx->build, r, TYPE_U32);
}

static bool
mov_uimm(const struct ir3_instruction *instr, uint32_t *val)
{
   if (!instr || instr->opc != OPC_MOV || !instr->srcs_count)
      return false;
   if (!(instr->srcs[0]->flags & IR3_REG_IMMED))
      return false;
   *val = instr->srcs[0]->uim_val;
   return true;
}

/* One workgroup's slice of the global scratch BO, without the access offset.
 * The slice index is uniform, so one copy in the entry block covers every
 * access. Per-access offsets are added by the load or store immediate.
 */
static struct ir3_instruction *
shared_group_base(struct ir3_context *ctx)
{
   if (ctx->a3xx_shared_base)
      return ctx->a3xx_shared_base;

   struct ir3_builder saved = ctx->build;
   if (ctx->block != ctx->in_block)
      ctx->build = ir3_builder_at(ir3_before_terminator(ctx->in_block));

   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *nx = cs_dp(ctx, IR3_DP_CS(num_work_groups_x));
   struct ir3_instruction *ny = cs_dp(ctx, IR3_DP_CS(num_work_groups_y));
   struct ir3_instruction *wx = cs_dp(ctx, IR3_DP_CS(workgroup_id_x));
   struct ir3_instruction *wy = cs_dp(ctx, IR3_DP_CS(workgroup_id_y));
   struct ir3_instruction *wz = cs_dp(ctx, IR3_DP_CS(workgroup_id_z));
   struct ir3_instruction *idx = ir3_ADD_U(b, wy, 0, mul_u32(b, ny, wz), 0);
   struct ir3_instruction *stride =
      create_immed(b, align(ctx->so->shared_size, 16));
   unsigned base_reg = ir3_const_reg(ir3_const_state(ctx->so),
                                     IR3_CONST_ALLOC_GLOBAL, 0);
   struct ir3_instruction *base = create_uniform_typed(b, base_reg, TYPE_U32);

   idx = ir3_ADD_U(b, wx, 0, mul_u32(b, nx, idx), 0);
   ctx->a3xx_shared_base =
      ir3_ADD_U(b, base, 0, mul_u32(b, idx, stride), 0);
   ctx->build = saved;
   return ctx->a3xx_shared_base;
}

/* Address of a shared access. A constant byte offset stays in the ldg/stg
 * immediate so the group base register is reused.
 */
static struct ir3_instruction *
shared_access_addr(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                   unsigned src, unsigned *imm)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *addr = shared_group_base(ctx);
   struct ir3_instruction *off = ir3_get_src(ctx, &intr->src[src])[0];
   unsigned base = nir_intrinsic_base(intr);
   uint32_t dyn = 0;

   if (mov_uimm(off, &dyn) && base + dyn < (1u << 12)) {
      *imm = base + dyn;
      return addr;
   }

   addr = ir3_ADD_U(b, addr, 0, off, 0);
   if (base)
      addr = ir3_ADD_U(b, addr, 0, create_immed(b, base), 0);
   *imm = 0;
   return addr;
}

void
ir3_a3xx_load_shared(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                     struct ir3_instruction **dst)
{
   unsigned ncomp = intr->num_components;
   unsigned comp_bytes = intr->def.bit_size / 8;
   unsigned imm = 0;
   struct ir3_instruction *addr = shared_access_addr(ctx, intr, 0, &imm);

   for (unsigned i = 0; i < ncomp; i++)
      emit_ldg(ctx, addr, imm + i * comp_bytes, &dst[i], 1, intr->def.bit_size);
}

void
ir3_a3xx_store_shared(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   unsigned ncomp = nir_intrinsic_src_components(intr, 0);
   unsigned bit_size = intr->src[0].ssa->bit_size;
   unsigned wrmask = nir_intrinsic_write_mask(intr);
   struct ir3_instruction *const *value = ir3_get_src(ctx, &intr->src[0]);
   unsigned imm = 0;
   struct ir3_instruction *addr = shared_access_addr(ctx, intr, 1, &imm);

   for (unsigned i = 0; i < ncomp; i++) {
      if (!(wrmask & (1u << i)))
         continue;
      emit_stg(ctx, addr, imm + i * (bit_size / 8), value[i], bit_size);
   }
}

struct ir3_instruction *
ir3_a3xx_atomic_shared(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   nir_atomic_op op = nir_intrinsic_atomic_op(intr);
   type_t type = nir_atomic_op_type(op) == nir_type_int ? TYPE_S32 : TYPE_U32;
   unsigned imm = 0;
   struct ir3_instruction *addr = shared_access_addr(ctx, intr, 0, &imm);
   if (imm)
      addr = ir3_ADD_U(b, addr, 0, create_immed(b, imm), 0);
   struct ir3_instruction *data = ir3_get_src(ctx, &intr->src[1])[0];
   struct ir3_instruction *atomic;

   if (op == nir_atomic_op_cmpxchg) {
      struct ir3_instruction *cmp = ir3_get_src(ctx, &intr->src[2])[0];

      data = ir3_collect(b, cmp, data);
   }

   atomic = emit_image_atomic(ctx, op, addr, data, &type);
   if (!atomic) {
      emit_unsupported(ctx, 0, NULL);
      return create_immed(b, 0);
   }

   atomic->cat6.iim_val = 1;
   atomic->cat6.d = 1;
   atomic->cat6.type = type;
   atomic->barrier_class = IR3_BARRIER_BUFFER_W;
   atomic->barrier_conflict = IR3_BARRIER_BUFFER_R | IR3_BARRIER_BUFFER_W;
   atomic->dsts[0]->wrmask = 1;
   array_insert(ctx->block, ctx->block->keeps, atomic);
   return atomic;
}

const struct ir3_context_funcs ir3_a3xx_funcs = {
   .emit_intrinsic_load_ssbo = emit_intrinsic_load_ssbo,
   .emit_intrinsic_load_uav = emit_intrinsic_load_uav,
   .emit_intrinsic_store_ssbo = emit_intrinsic_store_ssbo,
   .emit_intrinsic_atomic_ssbo = emit_intrinsic_atomic_ssbo,
   .emit_intrinsic_load_image = emit_intrinsic_load_image,
   .emit_intrinsic_store_image = emit_intrinsic_store_image,
   .emit_intrinsic_atomic_image = emit_intrinsic_atomic_image,
   .emit_intrinsic_image_size = emit_intrinsic_image_size,
   .emit_intrinsic_load_global = emit_intrinsic_load_global,
   .emit_intrinsic_store_global = emit_intrinsic_store_global,
   .emit_intrinsic_atomic_global = emit_intrinsic_atomic_global,
};
