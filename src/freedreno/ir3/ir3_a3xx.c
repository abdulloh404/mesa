/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: MIT
 */

/* GPU >= 500 encodes ldg.a/stg.a. */
#define GPU 300

#include "ir3_context.h"

static struct ir3_instruction *
ssbo_addr(struct ir3_context *ctx, nir_src *ssbo,
          struct ir3_instruction *byte_offset)
{
   struct ir3_builder *b = &ctx->build;

   if (!nir_src_is_const(*ssbo) ||
       nir_src_as_uint(*ssbo) >= ctx->so->num_ssbos) {
      ctx->error = true;
      return NULL;
   }

   unsigned idx = nir_src_as_uint(*ssbo);
   unsigned cb = ir3_const_reg(ir3_const_state(ctx->so),
                               IR3_CONST_ALLOC_BINDLESS_BASE_ADDRS, idx);
   struct ir3_instruction *base = create_uniform_typed(b, cb, TYPE_U32);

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

static struct ir3_instruction *
component_offset(struct ir3_builder *b, struct ir3_instruction *byte_offset,
                 unsigned comp, unsigned comp_bytes)
{
   if (!comp)
      return byte_offset;
   return ir3_ADD_U(b, byte_offset, 0, create_immed(b, comp * comp_bytes), 0);
}

static void
emit_ldg(struct ir3_context *ctx, struct ir3_instruction *addr,
         struct ir3_instruction **dst, unsigned ncomp, unsigned bit_size)
{
   struct ir3_builder *b = &ctx->build;

   for (unsigned i = 0; i < ncomp; i++) {
      struct ir3_instruction *load =
         ir3_LDG(b, addr, 0, create_immed(b, 0), 0, create_immed(b, 1), 0);
      load->cat6.type = type_uint_size(bit_size);
      load->cat6.iim_val = 1;
      load->dsts[0]->wrmask = 1;
      load->barrier_class = IR3_BARRIER_BUFFER_R;
      load->barrier_conflict = IR3_BARRIER_BUFFER_W;
      dst[i] = load;
   }
}

static void
emit_stg(struct ir3_context *ctx, struct ir3_instruction *addr,
         struct ir3_instruction *value, unsigned bit_size)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *stg =
      ir3_STG(b, addr, 0, create_immed(b, 0), 0, value, 0, create_immed(b, 1), 0);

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

   for (unsigned i = 0; i < ncomp; i++) {
      emit_ldg(ctx, component_offset(b, base, i, comp_bytes), &dst[i], 1,
               bit_size);
   }
}

/* src[] = { value, block_index, byte_offset, dword_offset } */
static void
emit_intrinsic_store_ssbo(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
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
      emit_stg(ctx, component_offset(b, base, i, comp_bytes), value[i],
               bit_size);
   }
}

static void
emit_intrinsic_load_global(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                           struct ir3_instruction **dst)
{
   struct ir3_builder *b = &ctx->build;
   unsigned ncomp = intr->num_components;
   unsigned comp_bytes = intr->def.bit_size / 8;
   struct ir3_instruction *base =
      global_addr(ctx, intr, ir3_get_src(ctx, &intr->src[0])[0]);

   for (unsigned i = 0; i < ncomp; i++) {
      emit_ldg(ctx, component_offset(b, base, i, comp_bytes), &dst[i], 1,
               intr->def.bit_size);
   }
}

static void
emit_intrinsic_store_global(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   unsigned ncomp = nir_intrinsic_src_components(intr, 0);
   unsigned bit_size = intr->src[0].ssa->bit_size;
   unsigned comp_bytes = bit_size / 8;
   struct ir3_instruction *const *value = ir3_get_src(ctx, &intr->src[0]);
   struct ir3_instruction *base =
      global_addr(ctx, intr, ir3_get_src(ctx, &intr->src[1])[0]);

   for (unsigned i = 0; i < ncomp; i++) {
      emit_stg(ctx, component_offset(b, base, i, comp_bytes), value[i],
               bit_size);
   }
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

static void
emit_intrinsic_load_image(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                          struct ir3_instruction **dst)
{
   emit_unsupported(ctx, intr->def.num_components, dst);
}

static void
emit_intrinsic_store_image(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   emit_unsupported(ctx, 0, NULL);
}

static struct ir3_instruction *
emit_intrinsic_atomic_image(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   emit_unsupported(ctx, 0, NULL);
   return create_immed(&ctx->build, 0);
}

static void
emit_intrinsic_image_size(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                          struct ir3_instruction **dst)
{
   emit_unsupported(ctx, intr->def.num_components, dst);
}

static struct ir3_instruction *
emit_intrinsic_atomic_global(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   emit_unsupported(ctx, 0, NULL);
   return create_immed(&ctx->build, 0);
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
