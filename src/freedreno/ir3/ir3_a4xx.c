/*
 * Copyright © 2017-2018 Rob Clark <robclark@freedesktop.org>
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Rob Clark <robclark@freedesktop.org>
 */

/* 500 gets us LDIB but doesn't change any other a4xx instructions */
#define GPU 500

#include "ir3_context.h"
#include "ir3_ldg_stg.h"
#include "ir3_image.h"
#include "ir3_nir.h"

#include "nir_builder.h"
#include "nir_format_convert.h"
#include "util/format/u_format.h"

/* SSBO data is available at this CB address, addressed like regular consts
 * containing the following data in each vec4:
 *
 * [ base address, pitch, array_pitch, cpp ]
 *
 * These mirror the values uploaded to A4XX_SSBO_0/A5XX_SSBO_0 state (on a5xx,
 * with HLSQ_MODE_CNTL and SP_MODE_CNTL's SSBO_CONSTS_ENABLE set).
 */
#define A4XX_SSBO_CB_BASE(i) (0x700 + ((i) << 2))

/*
 * Handlers for instructions changed/added in a4xx:
 */

/* Convert byte offset to address of appropriate width for GPU */
static struct ir3_instruction *
byte_offset_to_address(struct ir3_context *ctx,
      nir_src *ssbo,
      struct ir3_instruction *byte_offset)
{
   struct ir3_builder *b = &ctx->build;

   if (ctx->compiler->gen == 4) {
      uint32_t index = nir_src_as_uint(*ssbo);
      unsigned cb = A4XX_SSBO_CB_BASE(index);
      byte_offset = ir3_ADD_U(b, create_uniform(b, cb), 0, byte_offset, 0);
   }

   if (ctx->compiler->is_64bit) {
      return ir3_collect(b, byte_offset, create_immed(b, 0));
   } else {
      return byte_offset;
   }
}

/* src[] = { buffer_index, offset }. No const_index */
static void
emit_intrinsic_load_ssbo(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                         struct ir3_instruction **dst)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *ldgb, *src0, *src1, *byte_offset, *offset;

   struct ir3_instruction *ssbo = ir3_ssbo_to_ibo(ctx, intr->src[0]);

   byte_offset = ir3_get_src(ctx, &intr->src[1])[0];
   offset = ir3_get_src(ctx, &intr->src[2])[0];

   /* src0 is uvec2(offset*4, 0), src1 is offset.. nir already *= 4: */
   src0 = byte_offset_to_address(ctx, &intr->src[0], byte_offset);
   src1 = offset;

   ldgb = ir3_LDGB(b, ssbo, 0, src0, 0, src1, 0);
   ldgb->dsts[0]->wrmask = MASK(intr->num_components);
   ldgb->cat6.iim_val = intr->num_components;
   ldgb->cat6.d = 4;
   ldgb->cat6.type = TYPE_U32;
   ldgb->barrier_class = IR3_BARRIER_BUFFER_R;
   ldgb->barrier_conflict = IR3_BARRIER_BUFFER_W;

   ir3_split_dest(b, dst, ldgb, 0, intr->num_components);
}

/* src[] = { value, block_index, offset }. const_index[] = { write_mask } */
static void
emit_intrinsic_store_ssbo(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *stgb, *src0, *src1, *src2, *byte_offset, *offset;
   unsigned wrmask = nir_intrinsic_write_mask(intr);
   unsigned ncomp = ffs(~wrmask) - 1;

   assert(wrmask == BITFIELD_MASK(intr->num_components));

   struct ir3_instruction *ssbo = ir3_ssbo_to_ibo(ctx, intr->src[1]);

   byte_offset = ir3_get_src(ctx, &intr->src[2])[0];
   offset = ir3_get_src(ctx, &intr->src[3])[0];

   /* src0 is value, src1 is offset, src2 is uvec2(offset*4, 0)..
    * nir already *= 4:
    */
   src0 = ir3_create_collect(b, ir3_get_src(ctx, &intr->src[0]), ncomp);
   src1 = offset;
   src2 = byte_offset_to_address(ctx, &intr->src[1], byte_offset);

   stgb = ir3_STGB(b, ssbo, 0, src0, 0, src1, 0, src2, 0);
   stgb->cat6.iim_val = ncomp;
   stgb->cat6.d = 4;
   stgb->cat6.type = TYPE_U32;
   stgb->barrier_class = IR3_BARRIER_BUFFER_W;
   stgb->barrier_conflict = IR3_BARRIER_BUFFER_R | IR3_BARRIER_BUFFER_W;

   array_insert(ctx->block, ctx->block->keeps, stgb);
}

static struct ir3_instruction *
emit_atomic(struct ir3_builder *b, nir_atomic_op op, struct ir3_instruction *bo,
            struct ir3_instruction *data, struct ir3_instruction *offset,
            struct ir3_instruction *byte_offset)
{
   switch (op) {
   case nir_atomic_op_iadd:
      return ir3_ATOMIC_S_ADD(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   case nir_atomic_op_imin:
      return ir3_ATOMIC_S_MIN(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   case nir_atomic_op_umin:
      return ir3_ATOMIC_S_MIN(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   case nir_atomic_op_imax:
      return ir3_ATOMIC_S_MAX(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   case nir_atomic_op_umax:
      return ir3_ATOMIC_S_MAX(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   case nir_atomic_op_iand:
      return ir3_ATOMIC_S_AND(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   case nir_atomic_op_ior:
      return ir3_ATOMIC_S_OR(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   case nir_atomic_op_ixor:
      return ir3_ATOMIC_S_XOR(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   case nir_atomic_op_xchg:
      return ir3_ATOMIC_S_XCHG(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   case nir_atomic_op_cmpxchg:
      return ir3_ATOMIC_S_CMPXCHG(b, bo, 0, data, 0, offset, 0, byte_offset, 0);
   default:
      UNREACHABLE("boo");
   }
}

/*
 * SSBO atomic intrinsics
 *
 * All of the SSBO atomic memory operations read a value from memory,
 * compute a new value using one of the operations below, write the new
 * value to memory, and return the original value read.
 *
 * All operations take 3 sources except CompSwap that takes 4. These
 * sources represent:
 *
 * 0: The SSBO buffer index.
 * 1: The byte offset into the SSBO buffer of the variable that the atomic
 *    operation will operate on.
 * 2: The data parameter to the atomic function (i.e. the value to add
 *    in, etc).
 * 3: CompSwap: the second data parameter.
 *    Non-CompSwap: The dword offset into the SSBO buffer variable.
 * 4: CompSwap: The dword offset into the SSBO buffer variable.
 *
 * We use custom ssbo_*_ir3 intrinsics generated by ir3_nir_lower_io_offsets()
 * so we can have the dword offset generated in NIR.
 */
static struct ir3_instruction *
emit_intrinsic_atomic_ssbo(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   nir_atomic_op op = nir_intrinsic_atomic_op(intr);
   type_t type = nir_atomic_op_type(op) == nir_type_int ? TYPE_S32 : TYPE_U32;

   struct ir3_instruction *ssbo = ir3_ssbo_to_ibo(ctx, intr->src[0]);

   struct ir3_instruction *data = ir3_get_src(ctx, &intr->src[2])[0];
   /* 64b byte offset */
   struct ir3_instruction *byte_offset =
      byte_offset_to_address(ctx, &intr->src[0], ir3_get_src(ctx, &intr->src[1])[0]);
   /* dword offset for everything but cmpxchg */
   struct ir3_instruction *src3 = ir3_get_src(ctx, &intr->src[3])[0];

   if (op == nir_atomic_op_cmpxchg) {
      /* for cmpxchg, src0 is [ui]vec2(data, compare): */
      data = ir3_collect(b, src3, data);
      src3 = ir3_get_src(ctx, &intr->src[4])[0];
   }

   struct ir3_instruction *atomic =
      emit_atomic(b, op, ssbo, data, src3, byte_offset);

   atomic->cat6.iim_val = 1;
   atomic->cat6.d = 4;
   atomic->cat6.type = type;
   atomic->barrier_class = IR3_BARRIER_BUFFER_W;
   atomic->barrier_conflict = IR3_BARRIER_BUFFER_R | IR3_BARRIER_BUFFER_W;

   /* even if nothing consume the result, we can't DCE the instruction: */
   array_insert(ctx->block, ctx->block->keeps, atomic);

   return atomic;
}

/* Location of an image's descriptor consts (images follow the SSBOs in the UAV
 * slots).  A dynamically-indexed image array reads them a0-relative, with the
 * whole base in a0 since it's beyond the reach of the relative-const offset
 * field.
 */
struct image_consts {
   unsigned cb;
   struct ir3_instruction *addr;
};

static struct image_consts
get_image_consts(struct ir3_context *ctx, nir_src src)
{
   struct ir3_builder *b = &ctx->build;
   unsigned slot = ctx->s->info.num_ssbos;

   if (nir_src_is_const(src)) {
      return (struct image_consts){
         .cb = A4XX_SSBO_CB_BASE(slot + nir_src_as_uint(src)),
      };
   }

   struct ir3_instruction *vec4 =
      ir3_ADD_U(b, ir3_get_src(ctx, &src)[0], 0,
                create_immed(b, A4XX_SSBO_CB_BASE(slot) / 4), 0);
   return (struct image_consts){
      .addr = ir3_get_addr0(ctx, vec4, 4),
   };
}

static struct ir3_instruction *
image_const(struct ir3_builder *b, struct image_consts consts, unsigned comp)
{
   if (consts.addr)
      return create_uniform_indirect(b, consts.cb + comp, TYPE_U32,
                                     consts.addr);
   return create_uniform(b, consts.cb + comp);
}

static struct ir3_instruction *
get_image_offset(struct ir3_context *ctx, const nir_intrinsic_instr *instr,
                 struct ir3_instruction *const *coords, bool byteoff)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *offset;
   unsigned ncoords = ir3_get_image_coords(instr, NULL);

   /* to calculate the byte offset (yes, uggg) we need (up to) three
    * const values to know the bytes per pixel, and y and z stride, which
    * the image's descriptor provides:
    */
   struct image_consts image = get_image_consts(ctx, instr->src[0]);

   /* offset = layer * array_pitch, where the layer is .z, or .y for 1D
    * arrays:
    *
    * The array pitch is easily past the 8MB that a mad.s24 operand can hold
    * (e.g. a 2048x2048 RGBA8 layer, or even a 16384-wide RGBA32F 1D array
    * layer, which is padded to 32 rows when it has a single level), so do a
    * 32-bit multiply.  The layer (at most 2048 for 3D or 256 for array layers)
    * fits in 16 bits, so we can skip the madsh.m16 of its high half.
    */
   bool is_1d = nir_intrinsic_image_dim(instr) == GLSL_SAMPLER_DIM_1D;
   unsigned layer_coord = is_1d ? 1 : 2;
   if (ncoords > layer_coord) {
      struct ir3_instruction *array_pitch = image_const(b, image, 2);
      offset = ir3_MULL_U(b, coords[layer_coord], 0, array_pitch, 0);
      offset = ir3_MADSH_M16(b, coords[layer_coord], 0, array_pitch, 0,
                             offset, 0);
   } else {
      offset = NULL;
   }

   if (ncoords > 1 && !is_1d) {
      /* offset += coords.y * row_pitch: The row pitch is at most 16384 * 16
       * bytes, so this fits in mad.s24.
       */
      struct ir3_instruction *row_pitch = image_const(b, image, 1);
      if (offset)
         offset = ir3_MAD_S24(b, row_pitch, 0, coords[1], 0, offset, 0);
      else
         offset = ir3_MUL_S24(b, row_pitch, 0, coords[1], 0);
   }

   /* offset += coords.x * bytes_per_pixel: */
   struct ir3_instruction *cpp = image_const(b, image, 3);
   if (offset)
      offset = ir3_MAD_S24(b, coords[0], 0, cpp, 0, offset, 0);
   else
      offset = ir3_MUL_S24(b, coords[0], 0, cpp, 0);

   /* a4xx: must add in the base address: */
   if (ctx->compiler->gen == 4)
      offset = ir3_ADD_U(b, offset, 0, image_const(b, image, 0), 0);

   if (!byteoff) {
      /* Some cases, like atomics, seem to use dword offset instead
       * of byte offsets.. blob just puts an extra shr.b in there
       * in those cases:
       */
      offset = ir3_SHR_B(b, offset, 0, create_immed(b, 2), 0);
   }

   if (ctx->compiler->is_64bit)
      return ir3_collect(b, offset, create_immed(b, 0));
   else
      return offset;
}

/* src[] = { deref, coord, sample_index }. const_index[] = {} */
static void
emit_intrinsic_load_image(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                          struct ir3_instruction **dst)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *const *coords = ir3_get_src(ctx, &intr->src[1]);
   struct ir3_instruction *ibo = ir3_image_to_ibo(ctx, intr->src[0]);
   struct ir3_instruction *offset = get_image_offset(ctx, intr, coords, true);
   unsigned ncoords = ir3_get_image_coords(intr, NULL);
   unsigned ncomp =
      ir3_get_num_components_for_image_format(nir_intrinsic_format(intr));

   struct ir3_instruction *ldib;
   /* At least A420 does not have LDIB. Use LDGB and perform conversion
    * ourselves.
    *
    * TODO: Actually do the conversion. ES 3.1 only requires this for
    * single-component 32-bit types anyways.
    */
   if (ctx->compiler->gen > 4) {
      ldib = ir3_LDIB(
            b, ibo, 0, offset, 0, ir3_create_collect(b, coords, ncoords), 0);
   } else {
      ldib = ir3_LDGB(
            b, ibo, 0, offset, 0, ir3_create_collect(b, coords, ncoords), 0);
      switch (nir_intrinsic_format(intr)) {
      case PIPE_FORMAT_R32_UINT:
      case PIPE_FORMAT_R32_SINT:
      case PIPE_FORMAT_R32_FLOAT:
         break;
      default:
         /* For some reason even more 32-bit components don't work. */
         assert(0);
         break;
      }
   }
   if (ctx->compiler->gen > 4) {
      /* a5xx's typed ldib writes don't necessarily respect iim_val's number of
       * components for what gets written back to registers, see the comment for
       * lower_a4xx_image_format.
       */
      ldib->dsts[0]->wrmask = MASK(4);
      ldib->cat6.iim_val = 4;
   } else {
      ldib->dsts[0]->wrmask = MASK(intr->num_components);
      ldib->cat6.iim_val = ncomp;
   }
   ldib->cat6.d = ncoords;
   ldib->cat6.type = ir3_get_type_for_image_intrinsic(intr);
   ldib->cat6.typed = true;
   ldib->barrier_class = IR3_BARRIER_IMAGE_R;
   ldib->barrier_conflict = IR3_BARRIER_IMAGE_W;

   ir3_split_dest(b, dst, ldib, 0, intr->num_components);
}

/* src[] = { index, coord, sample_index, value }. const_index[] = {} */
static void
emit_intrinsic_store_image(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *stib, *offset;
   struct ir3_instruction *const *value = ir3_get_src(ctx, &intr->src[3]);
   struct ir3_instruction *const *coords = ir3_get_src(ctx, &intr->src[1]);
   struct ir3_instruction *ibo = ir3_image_to_ibo(ctx, intr->src[0]);
   unsigned ncoords = ir3_get_image_coords(intr, NULL);
   unsigned ncomp =
      ir3_get_num_components_for_image_format(nir_intrinsic_format(intr));

   /* src0 is value
    * src1 is coords
    * src2 is 64b byte offset
    */

   offset = get_image_offset(ctx, intr, coords, true);

   /* NOTE: stib seems to take byte offset, but stgb.typed can be used
    * too and takes a dword offset.. not quite sure yet why blob uses
    * one over the other in various cases.
    */

   stib = ir3_STIB(b, ibo, 0, ir3_create_collect(b, value, ncomp), 0,
                   ir3_create_collect(b, coords, ncoords), 0, offset, 0);
   stib->cat6.iim_val = ncomp;
   stib->cat6.d = ncoords;
   stib->cat6.type = ir3_get_type_for_image_intrinsic(intr);
   stib->cat6.typed = true;
   stib->barrier_class = IR3_BARRIER_IMAGE_W;
   stib->barrier_conflict = IR3_BARRIER_IMAGE_R | IR3_BARRIER_IMAGE_W;

   array_insert(ctx->block, ctx->block->keeps, stib);
}

/* src[] = { deref, coord, sample_index, value, compare }. const_index[] = {} */
static struct ir3_instruction *
emit_intrinsic_atomic_image(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *atomic, *src0, *src1, *src2;
   struct ir3_instruction *const *coords = ir3_get_src(ctx, &intr->src[1]);
   struct ir3_instruction *image = ir3_image_to_ibo(ctx, intr->src[0]);
   unsigned ncoords = ir3_get_image_coords(intr, NULL);
   nir_atomic_op op = nir_intrinsic_atomic_op(intr);

   /* src0 is value (or uvec2(value, compare))
    * src1 is coords
    * src2 is 64b byte offset
    */
   src0 = ir3_get_src(ctx, &intr->src[3])[0];
   src1 = ir3_create_collect(b, coords, ncoords);
   src2 = get_image_offset(ctx, intr, coords, ctx->compiler->gen == 4);

   if (op == nir_atomic_op_cmpxchg)
      src0 = ir3_collect(b, ir3_get_src(ctx, &intr->src[4])[0], src0);

   atomic = emit_atomic(b, op, image, src0, src1, src2);
   atomic->cat6.iim_val = 1;
   atomic->cat6.d = ncoords;
   atomic->cat6.type = ir3_get_type_for_image_intrinsic(intr);
   atomic->cat6.typed = ctx->compiler->gen == 5;
   atomic->barrier_class = IR3_BARRIER_IMAGE_W;
   atomic->barrier_conflict = IR3_BARRIER_IMAGE_R | IR3_BARRIER_IMAGE_W;

   /* even if nothing consume the result, we can't DCE the instruction: */
   array_insert(ctx->block, ctx->block->keeps, atomic);

   return atomic;
}

/* An atomic.s whose UAV operand is a register rather than an immediate
 * addresses memory directly instead of through a descriptor, and then the
 * operands mean something else: src0 is the 64b address, src1 the data, and
 * the src2 field an immediate byte offset.  The UAV register itself is not
 * read, so point it at the address to avoid tying up another.
 */
static struct ir3_instruction *
emit_atomic_global(struct ir3_builder *b, nir_atomic_op op,
                   struct ir3_instruction *addr, struct ir3_instruction *data,
                   struct ir3_instruction *off)
{
   switch (op) {
   case nir_atomic_op_iadd:
      return ir3_ATOMIC_S_ADD(b, addr, 0, addr, 0, data, 0, off, 0);
   case nir_atomic_op_imin:
   case nir_atomic_op_umin:
      return ir3_ATOMIC_S_MIN(b, addr, 0, addr, 0, data, 0, off, 0);
   case nir_atomic_op_imax:
   case nir_atomic_op_umax:
      return ir3_ATOMIC_S_MAX(b, addr, 0, addr, 0, data, 0, off, 0);
   case nir_atomic_op_iand:
      return ir3_ATOMIC_S_AND(b, addr, 0, addr, 0, data, 0, off, 0);
   case nir_atomic_op_ior:
      return ir3_ATOMIC_S_OR(b, addr, 0, addr, 0, data, 0, off, 0);
   case nir_atomic_op_ixor:
      return ir3_ATOMIC_S_XOR(b, addr, 0, addr, 0, data, 0, off, 0);
   case nir_atomic_op_xchg:
      return ir3_ATOMIC_S_XCHG(b, addr, 0, addr, 0, data, 0, off, 0);
   case nir_atomic_op_cmpxchg:
      return ir3_ATOMIC_S_CMPXCHG(b, addr, 0, addr, 0, data, 0, off, 0);
   default:
      UNREACHABLE("Unknown global atomic op");
   }
}

static struct ir3_instruction *
emit_intrinsic_atomic_global(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   nir_atomic_op op = nir_intrinsic_atomic_op(intr);
   type_t type = nir_atomic_op_type(op) == nir_type_int ? TYPE_S32 : TYPE_U32;
   struct ir3_instruction *value = ir3_get_src(ctx, &intr->src[1])[0];
   struct ir3_instruction *data;

   /* only measured on a5xx; a4xx encodes the instruction differently and its
    * own compiler never emits one
    */
   assert(ctx->compiler->gen >= 5);

   struct ir3_instruction *addr =
      ir3_collect(b, ir3_get_src(ctx, &intr->src[0])[0]);

   if (op == nir_atomic_op_cmpxchg) {
      struct ir3_instruction *compare = ir3_get_src(ctx, &intr->src[2])[0];
      data = ir3_collect(b, compare, value);
   } else {
      data = value;
   }

   struct ir3_instruction *atomic =
      emit_atomic_global(b, op, addr, data, create_immed(b, 0));

   atomic->cat6.iim_val = 1;
   atomic->cat6.d = 1;
   atomic->cat6.type = type;
   atomic->barrier_class = IR3_BARRIER_BUFFER_W;
   atomic->barrier_conflict = IR3_BARRIER_BUFFER_R | IR3_BARRIER_BUFFER_W;

   /* even if nothing consume the result, we can't DCE the instruction: */
   array_insert(ctx->block, ctx->block->keeps, atomic);

   return atomic;
}

/* a5xx shares a6xx's register-offset ldg.a/stg.a; a constant offset that
 * fits rides in the plain form's immediate field.
 */
static void
emit_intrinsic_load_global(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                           struct ir3_instruction **dst)
{
   struct ir3_builder *b = &ctx->build;
   unsigned dest_components = nir_intrinsic_dest_components(intr);
   struct ir3_instruction *addr;

   addr = ir3_collect(b, ir3_get_src(ctx, &intr->src[0])[0]);

   struct ldg_stg_offset offset = ldg_stg_offset(ctx, intr);
   struct ir3_instruction *load;

   if (!offset.src) {
      load = ir3_LDG(b, addr, 0, offset.imm, 0,
                     create_immed(b, dest_components), 0);
   } else {
      load = ir3_LDG_A(b, addr, 0, offset.src, 0, offset.src_shift, 0,
                       offset.imm, 0, create_immed(b, dest_components), 0);
   }

   load->cat6.type = type_uint_size(intr->def.bit_size);
   load->dsts[0]->wrmask = MASK(dest_components);

   load->barrier_class = IR3_BARRIER_BUFFER_R;
   load->barrier_conflict = IR3_BARRIER_BUFFER_W;

   ir3_split_dest(b, dst, load, 0, dest_components);
}

static void
emit_intrinsic_store_global(struct ir3_context *ctx, nir_intrinsic_instr *intr)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *value, *addr;
   unsigned ncomp = nir_intrinsic_src_components(intr, 0);

   addr = ir3_collect(b, ir3_get_src(ctx, &intr->src[1])[0]);

   value = ir3_create_collect(b, ir3_get_src(ctx, &intr->src[0]), ncomp);

   struct ldg_stg_offset offset = ldg_stg_offset(ctx, intr);
   struct ir3_instruction *stg;

   if (!offset.src) {
      stg = ir3_STG(b, addr, 0, offset.imm, 0, value, 0,
                    create_immed(b, ncomp), 0);
   } else {
      stg = ir3_STG_A(b, addr, 0, offset.src, 0, offset.src_shift, 0,
                      offset.imm, 0, value, 0, create_immed(b, ncomp), 0);
   }

   stg->cat6.type = type_uint_size(intr->src[0].ssa->bit_size);
   stg->cat6.iim_val = 1;

   array_insert(ctx->block, ctx->block->keeps, stg);

   stg->barrier_class = IR3_BARRIER_BUFFER_W;
   stg->barrier_conflict = IR3_BARRIER_BUFFER_R | IR3_BARRIER_BUFFER_W;
}

/* imageSize() is a resinfo on the image's IBO slot, as the a418 and a530 blobs
 * do it, rather than a getsize on a texture.  It reads the SSBO descriptor's
 * size fields back, writing three components (measured on a5xx):
 *
 *   .1d: (WIDTH, 0, 0)
 *   .2d: (WIDTH, HEIGHT, 0)
 *   .3d: (WIDTH, HEIGHT, DEPTH)
 *   .4d: (WIDTH + (HEIGHT << 16), 0, 0), the buffer form
 *
 * The dimension follows the blob: a 1D array's layers are its HEIGHT, and a
 * cube (array) is a 2D array of faces whose DEPTH is the layer count (so
 * nir_lower_image's lower_cube_size divides it by 6).
 */
static void
emit_intrinsic_image_size(struct ir3_context *ctx, nir_intrinsic_instr *intr,
                          struct ir3_instruction **dst)
{
   struct ir3_builder *b = &ctx->build;
   struct ir3_instruction *ibo = ir3_image_to_ibo(ctx, intr->src[0]);
   struct ir3_instruction *resinfo = ir3_RESINFO(b, ibo, 0);
   bool array = nir_intrinsic_image_array(intr);

   switch (nir_intrinsic_image_dim(intr)) {
   case GLSL_SAMPLER_DIM_1D:
      resinfo->cat6.d = array ? 2 : 1;
      break;
   case GLSL_SAMPLER_DIM_2D:
   case GLSL_SAMPLER_DIM_RECT:
      resinfo->cat6.d = array ? 3 : 2;
      break;
   case GLSL_SAMPLER_DIM_3D:
      resinfo->cat6.d = 3;
      break;
   case GLSL_SAMPLER_DIM_BUF:
      resinfo->cat6.d = 4;
      break;
   default:
      UNREACHABLE("image dimension without a resinfo form");
   }

   resinfo->cat6.iim_val = 1;
   resinfo->cat6.type = TYPE_U32;
   /* a530 blob (but not a418) sets typed for buffers, but that doesn't seem to change anything. */
   resinfo->cat6.typed = false;
   /* resinfo has no writemask and always writes out 3 components: */
   compile_assert(ctx, intr->num_components <= 3);
   resinfo->dsts[0]->wrmask = MASK(3);
   ir3_handle_nonuniform(resinfo, intr);

   ir3_split_dest(b, dst, resinfo, 0, intr->num_components);
}

const struct ir3_context_funcs ir3_a4xx_funcs = {
   .emit_intrinsic_load_ssbo = emit_intrinsic_load_ssbo,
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

/* On a5xx, typed ldib returns garbage for many formats: the texel's first 4
 * bytes raw, one per 16-bit half of .x and .y (.x = b0 | b1 << 16, .y = b2 |
 * b3 << 16).  That includes every 2-component format, and a 32_32 ldib also
 * fetches 16 bytes, so a load of an image's last texel can fault on the next
 * page.  Typed loads and stores of the 8, 16 and 32-bit single-channel and
 * 16_16_16_16 UINT formats are exact, though (see russet's
 * probe::tests::explore_typed_format_access).  a4xx has no typed loads, and
 * its untyped ones only handle 32-bit single-channel formats.
 *
 * So on a4xx and a5xx, ir3_nir_lower_a4xx_image_format() accesses images of
 * those formats through the UINT format of their texel size
 * (ir3_a4xx_image_descriptor_format()), packing and unpacking their texels in
 * the shader, and records those images in the variant's
 * uint_image_descriptors for the driver to give their UAV descriptors that
 * format.  Loads and stores without a format can't be unpacked or packed, so
 * they're left using the image's own format, which stib handles but ldib
 * doesn't.  isam loads go through the texture descriptor, which decodes all
 * of the formats, so they aren't lowered either.
 */

enum pipe_format
ir3_a4xx_image_descriptor_format(enum pipe_format format)
{
   switch (format) {
   case PIPE_FORMAT_R8_SNORM:
   case PIPE_FORMAT_R16_UNORM:
   case PIPE_FORMAT_R16_SNORM:
   case PIPE_FORMAT_R8G8_UNORM:
   case PIPE_FORMAT_R8G8_SNORM:
   case PIPE_FORMAT_R8G8_UINT:
   case PIPE_FORMAT_R8G8_SINT:
   case PIPE_FORMAT_R8G8B8A8_SNORM:
   case PIPE_FORMAT_R16G16_UNORM:
   case PIPE_FORMAT_R16G16_SNORM:
   case PIPE_FORMAT_R16G16_FLOAT:
   case PIPE_FORMAT_R16G16_UINT:
   case PIPE_FORMAT_R16G16_SINT:
   case PIPE_FORMAT_R10G10B10A2_UNORM:
   case PIPE_FORMAT_R10G10B10A2_UINT:
   case PIPE_FORMAT_R11G11B10_FLOAT:
   case PIPE_FORMAT_R16G16B16A16_UNORM:
   case PIPE_FORMAT_R16G16B16A16_SNORM:
   case PIPE_FORMAT_R32G32_UINT:
   case PIPE_FORMAT_R32G32_SINT:
   case PIPE_FORMAT_R32G32_FLOAT:
      break;
   default:
      /* Accessed with its own format, or not an image format. */
      return format;
   }

   switch (util_format_get_blocksize(format)) {
   case 1:
      return PIPE_FORMAT_R8_UINT;
   case 2:
      return PIPE_FORMAT_R16_UINT;
   case 4:
      return PIPE_FORMAT_R32_UINT;
   case 8:
      return PIPE_FORMAT_R16G16B16A16_UINT;
   default:
      UNREACHABLE("no image descriptor for this texel size");
   }
}

/* Clamps the 16-bit float in the low half of h to the non-negative range of
 * an unsigned 11 or 10-bit float with integer ops, keeping NaNs.
 * nir_format_pack_11f11f10f()'s fmax(color, 0) gets turned into a 16-bit
 * fmax of the loaded bits when a texel is copied, which flushes the format's
 * denormals.
 */
static nir_def *
clamp_half_to_unsigned(nir_builder *b, nir_def *h)
{
   nir_def *abs = nir_iand_imm(b, h, 0x7fff);
   nir_def *negative = nir_i2b(b, nir_iand_imm(b, h, 0x8000));
   nir_def *nan = nir_ugt_imm(b, abs, 0x7c00);
   return nir_bcsel(b, negative, nir_bcsel(b, nan, abs, nir_imm_int(b, 0)), h);
}

static nir_def *
pack_r11g11b10_float(nir_builder *b, nir_def *rgb)
{
   nir_def *r =
      nir_pack_half_2x16_split(b, nir_channel(b, rgb, 0), nir_imm_float(b, 0));
   nir_def *g =
      nir_pack_half_2x16_split(b, nir_channel(b, rgb, 1), nir_imm_float(b, 0));
   nir_def *bl =
      nir_pack_half_2x16_split(b, nir_channel(b, rgb, 2), nir_imm_float(b, 0));
   r = clamp_half_to_unsigned(b, r);
   g = clamp_half_to_unsigned(b, g);
   bl = clamp_half_to_unsigned(b, bl);

   /* The 11 and 10-bit floats are 16-bit floats without the sign bit and the
    * bottom mantissa bits.
    */
   nir_def *packed = nir_ushr_imm(b, r, 4);
   packed = nir_ior(b, packed, nir_ishl_imm(b, nir_ushr_imm(b, g, 4), 11));
   packed = nir_ior(b, packed, nir_ishl_imm(b, nir_ushr_imm(b, bl, 5), 22));
   return packed;
}

/* Packs the dwords of a texel into the components of its descriptor's format,
 * for stib.
 */
static nir_def *
pack_descriptor_texel(nir_builder *b, nir_def *dwords,
                      enum pipe_format descriptor)
{
   switch (descriptor) {
   case PIPE_FORMAT_R8_UINT:
   case PIPE_FORMAT_R16_UINT:
   case PIPE_FORMAT_R32_UINT:
      return nir_pad_vector_imm_int(b, nir_channel(b, dwords, 0), 0, 4);
   case PIPE_FORMAT_R16G16B16A16_UINT: {
      nir_def *lo = nir_channel(b, dwords, 0);
      nir_def *hi = nir_channel(b, dwords, 1);
      return nir_vec4(b, nir_iand_imm(b, lo, 0xffff), nir_ushr_imm(b, lo, 16),
                      nir_iand_imm(b, hi, 0xffff), nir_ushr_imm(b, hi, 16));
   }
   default:
      UNREACHABLE("not an image descriptor format");
   }
}

/* Packs the components loaded from a compatible descriptor format back into the
 * dwords of the texel.
 */
static nir_def *
unpack_descriptor_texel(nir_builder *b, nir_def *loaded,
                        enum pipe_format descriptor)
{
   switch (descriptor) {
   case PIPE_FORMAT_R8_UINT:
   case PIPE_FORMAT_R16_UINT:
   case PIPE_FORMAT_R32_UINT:
      return nir_channel(b, loaded, 0);
   case PIPE_FORMAT_R16G16B16A16_UINT:
      return nir_vec2(b,
                      nir_ior(b, nir_channel(b, loaded, 0),
                              nir_ishl_imm(b, nir_channel(b, loaded, 1), 16)),
                      nir_ior(b, nir_channel(b, loaded, 2),
                              nir_ishl_imm(b, nir_channel(b, loaded, 3), 16)));
   default:
      UNREACHABLE("not an image descriptor format");
   }
}

/**
 * Lowers image loads of extended formats for a4xx/a5xx (tested on a5xx).
 *
 * The typed ldib only does format decode in a few cases, and returns raw bytes
 * in half-words for others.  When format decode is present (mostly 1 and
 * 4-component formats), it always writes 4 channels back to registers and fills
 * missing channels with type-appropriate (x, 0, 0, 1) channels.  When not
 * decoding (e.g. 2-component formats like TFMT5_32_32_UINT) it loads 4 bytes
 * and places the bytes in half regs, and won't write beyond the declared number
 * of components.  Some example acceses on a530:
 *
 *     TFMT5_8_UINT: load of bytes f1
 *       ldib.1 -> 000000f1 00000000 00000000 00000001
 *       ldib.4 -> 000000f1 00000000 00000000 00000001 (same)
 *     TFMT5_8_8_UINT: load of bytes f2f3
 *       ldib.2 -> 00f300f2 00f500f4 - -
 *       ldib.4 -> 00f300f2 00f500f4 00000000 00000000 (DIFFERS)
 *     TFMT5_8_8_8_8_UINT: load of bytes f4f5f6f7
 *       ldib.4 -> 000000f4 000000f5 000000f6 000000f7
 *       ldib.4 -> 000000f4 000000f5 000000f6 000000f7 (same)
 *     TFMT5_32_UINT: load of bytes 04050607
 *       ldib.1 -> 07060504 00000000 00000000 00000001
 *       ldib.4 -> 07060504 00000000 00000000 00000001 (same)
 *     TFMT5_32_32_UINT: load of bytes f8f9fafbfcfdfeff
 *       ldib.2 -> 00f900f8 00fb00fa - -
 *       ldib.4 -> 00f900f8 00fb00fa 00000000 00000000 (DIFFERS)
 *     TFMT5_32_32_32_32_UINT: load of bytes 101112131415161718191a1b1c1d1e1f
 *       ldib.4 -> 13121110 17161514 1b1a1918 1f1e1d1c
 *       ldib.4 -> 13121110 17161514 1b1a1918 1f1e1d1c (same)
 *     TFMT5_8_UNORM: load of bytes 01
 *       ldib.1 -> 3b808081(0.003921569) 00000000(0) 00000000(0) 3f800000(1)
 *       ldib.4 -> 3b808081(0.003921569) 00000000(0) 00000000(0) 3f800000(1) (same)
 *     TFMT5_16_UNORM: load of bytes f2f3
 *       ldib.1 -> 00f300f2 - - -
 *       ldib.4 -> 00f300f2 00f500f4 00000000 00000000 (DIFFERS)
 *     TFMT5_16_16_16_16_UNORM: load of bytes 08090a0b0c0d0e0f
 *       ldib.4 -> 00090008 000b000a 00000000 00000000
 *       ldib.4 -> 00090008 000b000a 00000000 00000000 (same)
 *     all-zeros descriptor: ldib.u32.1 -> 00000000 - - -
 *     all-zeros descriptor: ldib.u32.2 -> 00000000 00000000 - -
 *     all-zeros descriptor: ldib.u32.3 -> 00000000 00000000 00000000 -
 *     all-zeros descriptor: ldib.u32.4 -> 00000000 00000000 00000000 00000000
 */
struct lower_a4xx_image_format_state {
   const struct ir3_compiler *compiler;
   uint32_t *uint_image_descriptors;
};

/* Records that the image accessed by intrin (before its format is lowered)
 * needs the UINT descriptor format.
 */
static void
mark_uint_image_descriptor(nir_builder *b, nir_intrinsic_instr *intrin,
                           struct lower_a4xx_image_format_state *state)
{
   if (nir_src_is_const(intrin->src[0])) {
      unsigned index = nir_src_as_uint(intrin->src[0]);
      assert(index < IR3_MAX_SHADER_IMAGES);
      *state->uint_image_descriptors |= BITFIELD_BIT(index);
      return;
   }

   /* With a dynamic index, it may access any element of the image array it
    * came from.  gl_nir_lower_images() turned the deref into an index from the
    * variable's driver_location, and the format is declared for the whole
    * variable, so mark every image variable of the access's format.  Images
    * of other formats (in particular formatless writeonly images, whose stores
    * stib converts with the image's own format) keep their own format.
    */
   enum pipe_format format = nir_intrinsic_format(intrin);
   ASSERTED bool found = false;
   nir_foreach_variable_with_modes (var, b->shader,
                                    nir_var_uniform | nir_var_image) {
      if (var->data.bindless ||
          !glsl_type_is_image(glsl_without_array(var->type)) ||
          var->data.image.format != format)
         continue;

      /* 0 for a non-array. */
      unsigned size = MAX2(glsl_get_aoa_size(var->type), 1);
      assert(var->data.driver_location + size <= IR3_MAX_SHADER_IMAGES);
      *state->uint_image_descriptors |=
         BITFIELD_RANGE(var->data.driver_location, size);
      found = true;
   }
   assert(found);
}

static bool
lower_a4xx_image_format(nir_builder *b, nir_intrinsic_instr *intrin, void *data)
{
   struct lower_a4xx_image_format_state *state = data;

   switch (intrin->intrinsic) {
   case nir_intrinsic_image_load:
   case nir_intrinsic_image_store:
   case nir_intrinsic_image_sparse_load:
   case nir_intrinsic_image_atomic:
   case nir_intrinsic_image_atomic_swap:
      break;
   default:
      /* Image size and samples queries are the same for the descriptor, which
       * has the same texel size and dimensions, and a5xx has no bindless
       * images.
       */
      return false;
   }

   enum pipe_format format = nir_intrinsic_format(intrin);
   enum pipe_format descriptor = ir3_a4xx_image_descriptor_format(format);
   if (descriptor == format)
      return false;

   switch (intrin->intrinsic) {
   case nir_intrinsic_image_load: {
      /* isam goes through the texture descriptor, which keeps the image's
       * format, and the texture unit can decode all of them.
       */
      if (ir3_image_load_uses_isam(state->compiler, intrin))
         return false;

      mark_uint_image_descriptor(b, intrin, state);

      /* Keep the load from turning into an isam later (if its image index gets
       * constant folded), which would decode it through the texture descriptor
       * instead of returning the descriptor format's texels.
       */
      nir_intrinsic_set_access(intrin, nir_intrinsic_access(intrin) &
                                          ~ACCESS_CAN_REORDER);

      /* GL and SPIR-V images have 32-bit texels until
       * nir_opt_16bit_tex_image, which runs later.
       */
      assert(intrin->def.bit_size == 32);
      nir_intrinsic_set_format(intrin, descriptor);
      nir_intrinsic_set_dest_type(intrin, nir_type_uint32);

      b->cursor = nir_after_instr(&intrin->instr);
      nir_def *dwords = unpack_descriptor_texel(b, &intrin->def, descriptor);
      nir_def *rgba = nir_format_unpack_rgba(b, dwords, format);
      nir_def_rewrite_uses_after(
         &intrin->def, nir_trim_vector(b, rgba, intrin->def.num_components));
      return true;
   }

   case nir_intrinsic_image_store: {
      mark_uint_image_descriptor(b, intrin, state);

      nir_def *value = intrin->src[3].ssa;
      assert(value->bit_size == 32);
      b->cursor = nir_before_instr(&intrin->instr);
      nir_def *dwords =
         format == PIPE_FORMAT_R11G11B10_FLOAT
            ? pack_r11g11b10_float(b, value)
            : nir_format_pack_rgba(b, format, nir_pad_vector(b, value, 4));
      nir_src_rewrite(&intrin->src[3],
                      pack_descriptor_texel(b, dwords, descriptor));
      intrin->num_components = 4;
      nir_intrinsic_set_format(intrin, descriptor);
      nir_intrinsic_set_src_type(intrin, nir_type_uint32);
      return true;
   }

   case nir_intrinsic_image_sparse_load:
   case nir_intrinsic_image_atomic:
   case nir_intrinsic_image_atomic_swap:
      /* No sparse residency, and atomics are only on R32 formats. */
      UNREACHABLE("unsupported access to a lowered image descriptor format");

   default:
      UNREACHABLE("filtered out above");
   }
}

bool
ir3_nir_lower_a4xx_image_format(nir_shader *shader,
                                const struct ir3_compiler *compiler,
                                uint32_t *uint_image_descriptors)
{
   struct lower_a4xx_image_format_state state = {
      .compiler = compiler,
      .uint_image_descriptors = uint_image_descriptors,
   };

   return nir_shader_intrinsics_pass(shader, lower_a4xx_image_format,
                                     nir_metadata_control_flow, &state);
}
