/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include "ptx_private.h"

#define MMA_TILE_DIM 16
#define MMA_TILES 2
#define MMA_FRAG_MAX_REGS 4
#define MMA_WMMA_REGS 8
#define MMA_STAGE_A_BYTES 512
#define MMA_STAGE_B_BYTES 512
#define MMA_STAGE_C_BYTES 1024
#define MMA_STAGE_SLOT_BYTES (MMA_STAGE_A_BYTES + MMA_STAGE_B_BYTES)
#define MMA_RUN_MAX_UNITS 4

static const struct {
   const char *name;
   unsigned k;
} shapes[] = {
   {".m16n8k32", 32},
   {".m16n8k16", 16},
   {".m16n8k8", 8},
};

struct mma_form {
   unsigned a_regs, b_regs;
   unsigned k_halves;
   bool fp8;
   enum ptx_type atype, btype, ctype, dtype;
};

struct ptx_mma_state {
   unsigned stage_offset;
   unsigned stage_size;
   unsigned stage_slots;
   unsigned stage_warp_bytes;
   unsigned run_max;
   const struct ptx_instr *skip;
};

static unsigned
find_shape_k(const struct ptx_instr *instr)
{
   for (unsigned i = 0; i < ARRAY_SIZE(shapes); i++)
      if (ptx_instr_has_mod(instr, shapes[i].name))
         return shapes[i].k;
   return 0;
}

static bool
mma_types(struct ptx_builder *pb, const struct ptx_instr *instr, unsigned k, struct mma_form *f, bool quiet)
{
   f->dtype = ptx_instr_type(instr, 0);
   f->atype = ptx_instr_type(instr, 1);
   f->btype = ptx_instr_type(instr, 2);
   f->ctype = ptx_instr_type(instr, 3);
   f->fp8 = f->atype == PTX_TYPE_E4M3 || f->atype == PTX_TYPE_E5M2;
   if (f->fp8) {
      f->atype = f->atype == PTX_TYPE_E4M3 ? PTX_TYPE_E4M3X2 : PTX_TYPE_E5M2X2;
      f->btype = f->btype == PTX_TYPE_E4M3 ? PTX_TYPE_E4M3X2 : f->btype == PTX_TYPE_E5M2 ? PTX_TYPE_E5M2X2 : f->btype;
   }
   bool acc_ok = (f->dtype == PTX_TYPE_F16 || f->dtype == PTX_TYPE_F32) &&
                 (f->ctype == PTX_TYPE_F16 || f->ctype == PTX_TYPE_F32);
   bool ab_ok = (f->fp8 && (f->btype == PTX_TYPE_E4M3X2 || f->btype == PTX_TYPE_E5M2X2) && k == 32) ||
                (f->atype == PTX_TYPE_F16 && f->btype == PTX_TYPE_F16 && (k == 16 || k == 8));
   if (!acc_ok || !ab_ok)
      return quiet ? false : ptx_fail(pb, instr, "unsupported mma types");
   unsigned elems_per_reg = f->fp8 ? 4 : 2;
   f->a_regs = 16 * k / (32 * elems_per_reg);
   f->b_regs = 8 * k / (32 * elems_per_reg);
   f->k_halves = f->fp8 ? 2 : 1;
   return true;
}

static bool
wmma_types(const struct ptx_instr *instr, struct mma_form *f)
{
   f->dtype = ptx_instr_type(instr, 0);
   f->ctype = ptx_instr_type(instr, 1);
   f->atype = f->btype = PTX_TYPE_F16;
   f->fp8 = false;
   f->a_regs = 4;
   f->b_regs = 2;
   f->k_halves = 1;
   return (f->dtype == PTX_TYPE_F16 || f->dtype == PTX_TYPE_F32) &&
          (f->ctype == PTX_TYPE_F16 || f->ctype == PTX_TYPE_F32);
}

static bool
load_fragment(struct ptx_builder *pb, const struct ptx_instr *instr, const struct ptx_operand *op, unsigned count,
              nir_def **out)
{
   if (op->kind != PTX_OPERAND_VEC || op->vec.num != count)
      return ptx_fail(pb, instr, "expected a fragment of %u registers", count);
   for (unsigned i = 0; i < count; i++) {
      out[i] = ptx_load_operand(pb, &op->vec.elems[i], PTX_TYPE_B32);
      if (!out[i])
         return false;
   }
   return true;
}

static nir_def *
byte_of(nir_builder *b, nir_def *dword, unsigned idx)
{
   return nir_u2u8(b, nir_ushr_imm(b, dword, idx * 8));
}

static nir_def *
half_of(nir_builder *b, nir_def *dword, unsigned idx)
{
   return idx ? nir_unpack_32_2x16_split_y(b, dword) : nir_unpack_32_2x16_split_x(b, dword);
}

static nir_def *
element_to_f32(struct ptx_builder *pb, enum ptx_type type, nir_def *dword, unsigned idx)
{
   nir_builder *b = &pb->b;
   if (type == PTX_TYPE_F16)
      return nir_f2f32(b, half_of(b, dword, idx));
   return ptx_fp8_to_f32(pb, type, byte_of(b, dword, idx));
}

/* The four C values of one tile as f32: C fragments hold two f16 pairs or four f32. */
static void
c_values_f32(struct ptx_builder *pb, enum ptx_type ctype, nir_def **c, nir_def *vals[4])
{
   nir_builder *b = &pb->b;
   for (unsigned rowsel = 0; rowsel < 2; rowsel++)
      for (unsigned cc = 0; cc < 2; cc++) {
         if (ctype == PTX_TYPE_F16)
            vals[rowsel * 2 + cc] = nir_f2f32(b, half_of(b, c[rowsel], cc));
         else
            vals[rowsel * 2 + cc] = c[rowsel * 2 + cc];
      }
}

static void
mma_core(struct ptx_builder *pb, const struct mma_form *f, nir_def **a, nir_def **bf, nir_def **c,
         nir_def *acc[2][2])
{
   nir_builder *b = &pb->b;
   unsigned elems_per_reg = f->fp8 ? 4 : 2;
   unsigned groups = f->a_regs / 2;

   nir_def *lane = ptx_warp_lane(pb);
   nir_def *base = ptx_warp_base(pb);
   nir_def *group_lanes = nir_iadd(b, base, nir_iand_imm(b, lane, ~3u));
   nir_def *t = nir_iand_imm(b, lane, 3);

   nir_def *aw[4][4];
   for (unsigned reg = 0; reg < f->a_regs; reg++)
      for (unsigned j = 0; j < 4; j++)
         aw[reg][j] = nir_shuffle(b, a[reg], nir_iadd_imm(b, group_lanes, j));

   nir_def *bw[2][2][4];
   for (unsigned cc = 0; cc < 2; cc++) {
      nir_def *col = nir_iadd_imm(b, nir_imul_imm(b, t, 2), cc);
      nir_def *col_lanes = nir_iadd(b, base, nir_imul_imm(b, col, 4));
      for (unsigned reg = 0; reg < f->b_regs; reg++)
         for (unsigned j = 0; j < 4; j++)
            bw[cc][reg][j] = nir_shuffle(b, bf[reg], nir_iadd_imm(b, col_lanes, j));
   }

   bool fp8_dot = f->fp8 && (pb->opts->hw_features & PTX_HW_FP8_DOT4);
   bool f16_dot = !f->fp8 && (pb->opts->hw_features & PTX_HW_F16_DOT2);

   nir_def *cvals[4];
   c_values_f32(pb, f->ctype, c, cvals);

   for (unsigned rowsel = 0; rowsel < 2; rowsel++) {
      for (unsigned cc = 0; cc < 2; cc++) {
         nir_def *sum = cvals[rowsel * 2 + cc];
         for (unsigned group = 0; group < groups; group++) {
            for (unsigned j = 0; j < 4; j++) {
               nir_def *ad = aw[rowsel + 2 * group][j];
               nir_def *bd = bw[cc][group][j];
               if (fp8_dot) {
                  if (f->atype == PTX_TYPE_E4M3X2 && f->btype == PTX_TYPE_E4M3X2)
                     sum = nir_e4m3fn_dot4_fadd(b, ad, bd, sum);
                  else if (f->atype == PTX_TYPE_E5M2X2 && f->btype == PTX_TYPE_E5M2X2)
                     sum = nir_e5m2_dot4_fadd(b, ad, bd, sum);
                  else if (f->atype == PTX_TYPE_E4M3X2)
                     sum = nir_e4m3fn_e5m2_dot4_fadd(b, ad, bd, sum);
                  else
                     sum = nir_e4m3fn_e5m2_dot4_fadd(b, bd, ad, sum);
                  continue;
               }
               if (f16_dot) {
                  sum = nir_f16dot2_fadd(b, nir_unpack_32_2x16(b, ad), nir_unpack_32_2x16(b, bd), sum);
                  continue;
               }
               for (unsigned e = 0; e < elems_per_reg; e++) {
                  nir_def *av = element_to_f32(pb, f->atype, ad, e);
                  nir_def *bv = element_to_f32(pb, f->btype, bd, e);
                  sum = nir_ffma(b, av, bv, sum);
               }
            }
         }
         acc[rowsel][cc] = sum;
      }
   }
}

/* Per-warp shared memory for the matrix paths: a C tile followed by run_max A/B operand slots. */
static void
mma_stage_init(struct ptx_builder *pb)
{
   struct ptx_mma_state *mma = pb->mma;
   unsigned threads = pb->opts->block_threads;
   if (!threads)
      threads = pb->entry->max_threads[0] * MAX2(pb->entry->max_threads[1], 1) * MAX2(pb->entry->max_threads[2], 1);
   if (!threads)
      threads = PTX_MAX_BLOCK_THREADS;
   unsigned warps = DIV_ROUND_UP(threads, PTX_WARP_SIZE);
   unsigned offset = ALIGN_POT(pb->b.shader->info.shared_size, 16);
   unsigned avail = ~0u;
   if (pb->opts->max_shared_bytes)
      avail = pb->opts->max_shared_bytes > offset ? pb->opts->max_shared_bytes - offset : 0;
   unsigned per_warp = avail / warps;
   if (per_warp < MMA_STAGE_C_BYTES + MMA_STAGE_SLOT_BYTES)
      return;
   mma->stage_slots = MIN2(MMA_RUN_MAX_UNITS, (per_warp - MMA_STAGE_C_BYTES) / MMA_STAGE_SLOT_BYTES);
   mma->run_max = mma->stage_slots;
   mma->stage_warp_bytes = MMA_STAGE_C_BYTES + mma->stage_slots * MMA_STAGE_SLOT_BYTES;
   mma->stage_offset = offset;
   mma->stage_size = warps * mma->stage_warp_bytes;
}

static bool
mma_use_hw(struct ptx_builder *pb, const struct mma_form *f)
{
   uint32_t feature = f->fp8 ? PTX_HW_CMAT_FP8 : PTX_HW_CMAT_F16;
   return (pb->opts->hw_features & feature) && pb->mma && pb->mma->run_max > 0;
}

static nir_def *
mma_stage_base(struct ptx_builder *pb)
{
   nir_builder *b = &pb->b;
   nir_def *warp = nir_udiv_imm(b, nir_load_subgroup_invocation(b), PTX_WARP_SIZE);
   warp = nir_iadd(b, warp, nir_imul_imm(b, nir_load_subgroup_id(b), pb->opts->subgroup_size / PTX_WARP_SIZE));
   return nir_iadd_imm(b, nir_imul_imm(b, warp, pb->mma->stage_warp_bytes), pb->mma->stage_offset);
}

/* Accesses that differ only in dword_offset share one address value, which lets the driver
 * pair or widen them. */
static nir_deref_instr *
stage_elem(struct ptx_builder *pb, nir_def *base, nir_def *dword_index, unsigned dword_offset)
{
   nir_builder *b = &pb->b;
   nir_def *addr = nir_iadd_imm(b, nir_iadd(b, base, nir_imul_imm(b, dword_index, 4)), dword_offset * 4);
   return nir_build_deref_cast_with_alignment(b, addr, nir_var_mem_shared, glsl_uint_type(), 4, 4, 0);
}

static void
stage_store(struct ptx_builder *pb, nir_def *base, nir_def *dword_index, unsigned dword_offset, nir_def *val)
{
   nir_store_deref(&pb->b, stage_elem(pb, base, dword_index, dword_offset), val, 0x1);
}

static nir_def *
stage_load(struct ptx_builder *pb, nir_def *base, nir_def *dword_index, unsigned dword_offset)
{
   return nir_load_deref(&pb->b, stage_elem(pb, base, dword_index, dword_offset));
}

static const glsl_type *
cmat_type(enum glsl_base_type elem, enum glsl_cmat_use use)
{
   struct glsl_cmat_description desc = {
      .rows = MMA_TILE_DIM,
      .cols = MMA_TILE_DIM,
      .element_type = elem,
      .scope = SCOPE_SUBGROUP,
      .use = use,
   };
   return glsl_cmat_type(&desc);
}

static nir_deref_instr *
cmat_temp(struct ptx_builder *pb, enum glsl_base_type elem, enum glsl_cmat_use use, const char *name)
{
   nir_variable *var = nir_local_variable_create(pb->b.impl, cmat_type(elem, use), name);
   return nir_build_deref_var(&pb->b, var);
}

static nir_deref_instr *
cmat_ab_temp(struct ptx_builder *pb, enum glsl_base_type elem, bool is_b)
{
   return cmat_temp(pb, elem, is_b ? GLSL_CMAT_USE_B : GLSL_CMAT_USE_A, is_b ? "mma_b" : "mma_a");
}

static nir_def *
stage_pointer(struct ptx_builder *pb, nir_def *base, unsigned byte_offset, const glsl_type *elem_type)
{
   nir_builder *b = &pb->b;
   nir_def *addr = nir_iadd_imm(b, base, byte_offset);
   nir_deref_instr *cast =
      nir_build_deref_cast_with_alignment(b, addr, nir_var_mem_shared, elem_type, glsl_get_bit_size(elem_type) / 8,
                                          16, 0);
   return &cast->def;
}

static void
cmat_load_tile(struct ptx_builder *pb, nir_deref_instr *dst, nir_def *base, unsigned byte_offset,
               const glsl_type *elem_type, unsigned stride_elems, enum glsl_matrix_layout layout)
{
   nir_def *ptr = stage_pointer(pb, base, byte_offset, elem_type);
   nir_cmat_load(&pb->b, &dst->def, ptr, nir_imm_int(&pb->b, stride_elems), .matrix_layout = layout);
}

static void
cmat_store_tile(struct ptx_builder *pb, nir_deref_instr *src, nir_def *base, unsigned byte_offset,
                const glsl_type *elem_type, unsigned stride_elems)
{
   nir_def *ptr = stage_pointer(pb, base, byte_offset, elem_type);
   nir_cmat_store(&pb->b, ptr, &src->def, nir_imm_int(&pb->b, stride_elems),
                  .matrix_layout = GLSL_MATRIX_LAYOUT_ROW_MAJOR);
}

struct ab_types {
   const glsl_type *type;
   enum glsl_base_type base;
   unsigned stride;
};

static bool
ab_operand_types(struct ptx_builder *pb, const struct ptx_instr *instr, const struct mma_form *f,
                 struct ab_types *t)
{
   t->stride = f->fp8 ? 2 * MMA_TILE_DIM : MMA_TILE_DIM;
   if (!f->fp8) {
      t->type = glsl_float16_t_type();
      t->base = GLSL_TYPE_FLOAT16;
   } else if (f->atype == PTX_TYPE_E4M3X2) {
      t->type = glsl_e4m3fn_t_type();
      t->base = GLSL_TYPE_FLOAT_E4M3FN;
   } else {
      t->type = glsl_e5m2_t_type();
      t->base = GLSL_TYPE_FLOAT_E5M2;
   }
   if (f->fp8 && f->atype != f->btype)
      return ptx_fail(pb, instr, "mixed fp8 types are not supported on the matrix path");
   return true;
}

/* NVIDIA fragment coordinates: lane 4g + t holds rows g and g + 8 (row_g* are dword offsets of a 32-byte row). */
struct lane_coords {
   nir_def *g, *t, *g8, *row_g, *row_g8, *zero;
};

static void
compute_lane_coords(struct ptx_builder *pb, struct lane_coords *lc)
{
   nir_builder *b = &pb->b;
   nir_def *lane = ptx_warp_lane(pb);
   lc->g = nir_ushr_imm(b, lane, 2);
   lc->t = nir_iand_imm(b, lane, 3);
   lc->g8 = nir_iadd_imm(b, lc->g, 8);
   lc->row_g = nir_imul_imm(b, lc->g, 8);
   lc->row_g8 = nir_iadd_imm(b, lc->row_g, 64);
   lc->zero = nir_imm_int(b, 0);
}

static void
stage_a(struct ptx_builder *pb, nir_def *base, unsigned slot, const struct mma_form *f, nir_def **a)
{
   nir_builder *b = &pb->b;
   struct lane_coords lc;
   compute_lane_coords(pb, &lc);
   const unsigned a_base = (MMA_STAGE_C_BYTES + slot * MMA_STAGE_SLOT_BYTES) / 4;
   nir_def *idx[2] = {nir_iadd(b, lc.row_g, lc.t), nir_iadd(b, lc.row_g8, lc.t)};
   for (unsigned r = 0; r < 4; r++)
      stage_store(pb, base, idx[r & 1], a_base + (r >= 2 ? 4 : 0), r < f->a_regs ? a[r] : lc.zero);
}

static void
stage_b(struct ptx_builder *pb, nir_def *base, unsigned slot, const struct mma_form *f, nir_def **bf, unsigned tile)
{
   nir_builder *b = &pb->b;
   struct lane_coords lc;
   compute_lane_coords(pb, &lc);
   const unsigned b_base = (MMA_STAGE_C_BYTES + slot * MMA_STAGE_SLOT_BYTES + MMA_STAGE_A_BYTES) / 4;
   nir_def *idx = nir_iadd(b, tile ? lc.row_g8 : lc.row_g, lc.t);
   for (unsigned r = 0; r < 2; r++)
      stage_store(pb, base, idx, b_base + (r ? 4 : 0), bf && r < f->b_regs ? bf[r] : lc.zero);
}

static void
load_ab(struct ptx_builder *pb, nir_def *base, unsigned slot, const struct ab_types *t, unsigned k_halves,
        nir_deref_instr *cm_a[2], nir_deref_instr *cm_b[2])
{
   const unsigned a_bytes = MMA_STAGE_C_BYTES + slot * MMA_STAGE_SLOT_BYTES;
   for (unsigned h = 0; h < k_halves; h++) {
      if (cm_a) {
         cm_a[h] = cmat_ab_temp(pb, t->base, false);
         cmat_load_tile(pb, cm_a[h], base, a_bytes + h * 16, t->type, t->stride, GLSL_MATRIX_LAYOUT_ROW_MAJOR);
      }
      if (cm_b) {
         cm_b[h] = cmat_ab_temp(pb, t->base, true);
         cmat_load_tile(pb, cm_b[h], base, a_bytes + MMA_STAGE_A_BYTES + h * 16, t->type, t->stride,
                        GLSL_MATRIX_LAYOUT_COLUMN_MAJOR);
      }
   }
}

static const glsl_type *
acc_glsl_type(bool acc_f16)
{
   return acc_f16 ? glsl_float16_t_type() : glsl_float_type();
}

static enum glsl_base_type
acc_base_type(bool acc_f16)
{
   return acc_f16 ? GLSL_TYPE_FLOAT16 : GLSL_TYPE_FLOAT;
}

/* Dword index of the lane's two f32 elements (cc = 0, 1) of a row: consecutive in fragment
 * order, 4 dwords apart in the lane-oriented layout. */
static nir_def *
acc_pair_index(struct ptx_builder *pb, const struct lane_coords *lc, nir_def *grow, unsigned tile, unsigned *stride)
{
   nir_builder *b = &pb->b;
   *stride = 1;
   return nir_iadd_imm(b, nir_iadd(b, nir_imul_imm(b, grow, 16), nir_imul_imm(b, lc->t, 2)), tile * 8);
}

static void
readback_pair(struct ptx_builder *pb, nir_def *base, const struct lane_coords *lc, nir_def *grow, unsigned tile,
              nir_def *out[2])
{
   unsigned stride;
   nir_def *idx = acc_pair_index(pb, lc, grow, tile, &stride);
   out[0] = stage_load(pb, base, idx, 0);
   out[1] = stage_load(pb, base, idx, stride);
}

static void
acc_store_tile(struct ptx_builder *pb, nir_deref_instr *cm, nir_def *base, bool acc_f16)
{
   cmat_store_tile(pb, cm, base, 0, acc_glsl_type(acc_f16), MMA_TILE_DIM);
}

static void
readback_tile(struct ptx_builder *pb, nir_def *base, bool acc_f16, unsigned tile, nir_def *out[2][2])
{
   nir_builder *b = &pb->b;
   struct lane_coords lc;
   compute_lane_coords(pb, &lc);
   for (unsigned rowsel = 0; rowsel < 2; rowsel++) {
      nir_def *grow = rowsel ? lc.g8 : lc.g;
      if (acc_f16) {
         nir_def *idx = nir_iadd(b, nir_imul_imm(b, grow, 8), lc.t);
         nir_def *packed = stage_load(pb, base, idx, tile * 4);
         out[rowsel][0] = nir_f2f32(b, half_of(b, packed, 0));
         out[rowsel][1] = nir_f2f32(b, half_of(b, packed, 1));
      } else {
         readback_pair(pb, base, &lc, grow, tile, out[rowsel]);
      }
   }
}

static void
store_accumulator(struct ptx_builder *pb, const struct ptx_operand *dst, unsigned first_reg, enum ptx_type dtype,
                  nir_def *acc[2][2])
{
   nir_builder *b = &pb->b;
   for (unsigned rowsel = 0; rowsel < 2; rowsel++) {
      if (dtype == PTX_TYPE_F16) {
         nir_def *packed =
            nir_pack_32_2x16_split(b, nir_f2f16_rtne(b, acc[rowsel][0]), nir_f2f16_rtne(b, acc[rowsel][1]));
         ptx_store_reg(pb, &dst->vec.elems[first_reg + rowsel], packed);
      } else {
         ptx_store_reg(pb, &dst->vec.elems[first_reg + rowsel * 2], acc[rowsel][0]);
         ptx_store_reg(pb, &dst->vec.elems[first_reg + rowsel * 2 + 1], acc[rowsel][1]);
      }
   }
}

static bool
mma_eager(struct ptx_builder *pb, const struct ptx_instr *instr, const struct mma_form *f, nir_def **a, nir_def **bf,
          unsigned n_tiles, nir_def **c, nir_def *out[MMA_TILES][2][2])
{
   nir_builder *b = &pb->b;
   const bool acc_f16 = !f->fp8 && f->ctype == PTX_TYPE_F16 && f->dtype == PTX_TYPE_F16;
   const unsigned c_regs_per_tile = f->ctype == PTX_TYPE_F16 ? 2 : 4;
   struct ab_types t;
   if (!ab_operand_types(pb, instr, f, &t))
      return false;

   nir_def *base = mma_stage_base(pb);
   nir_deref_instr *cm_a[2], *cm_b[2];
   stage_a(pb, base, 0, f, a);
   for (unsigned tile = 0; tile < n_tiles; tile++)
      stage_b(pb, base, 0, f, &bf[tile * f->b_regs], tile);
   load_ab(pb, base, 0, &t, f->k_halves, cm_a, cm_b);
   nir_deref_instr *cm_acc = cmat_temp(pb, acc_base_type(acc_f16), GLSL_CMAT_USE_ACCUMULATOR, "mma_c");
   nir_cmat_construct(b, &cm_acc->def, nir_imm_intN_t(b, 0, acc_f16 ? 16 : 32));
   for (unsigned h = 0; h < f->k_halves; h++) {
      nir_deref_instr *cm_d = cmat_temp(pb, acc_base_type(acc_f16), GLSL_CMAT_USE_ACCUMULATOR, "mma_d");
      nir_cmat_muladd(b, &cm_d->def, &cm_a[h]->def, &cm_b[h]->def, &cm_acc->def);
      cm_acc = cm_d;
   }
   acc_store_tile(pb, cm_acc, base, acc_f16);
   for (unsigned tile = 0; tile < n_tiles; tile++) {
      readback_tile(pb, base, acc_f16, tile, out[tile]);
      nir_def *vals[4];
      c_values_f32(pb, f->ctype, &c[tile * c_regs_per_tile], vals);
      for (unsigned rowsel = 0; rowsel < 2; rowsel++)
         for (unsigned cc = 0; cc < 2; cc++)
            out[tile][rowsel][cc] = nir_fadd(b, out[tile][rowsel][cc], vals[rowsel * 2 + cc]);
   }
   return !pb->failed;
}

static bool
regs_overlap(const struct ptx_operand *a, const struct ptx_operand *b)
{
   if (a->kind != PTX_OPERAND_VEC || b->kind != PTX_OPERAND_VEC)
      return false;
   for (unsigned i = 0; i < a->vec.num; i++)
      for (unsigned j = 0; j < b->vec.num; j++)
         if (ptx_regs_equal(&a->vec.elems[i], &b->vec.elems[j]))
            return true;
   return false;
}

static bool
operand_regs_equal(const struct ptx_operand *a, unsigned fa, const struct ptx_operand *b, unsigned fb, unsigned count)
{
   if (a->kind != PTX_OPERAND_VEC || b->kind != PTX_OPERAND_VEC || fa + count > a->vec.num || fb + count > b->vec.num)
      return false;
   for (unsigned i = 0; i < count; i++)
      if (!ptx_regs_equal(&a->vec.elems[fa + i], &b->vec.elems[fb + i]))
         return false;
   return true;
}

static bool
operands_equal(const struct ptx_operand *a, const struct ptx_operand *b)
{
   return a->kind == PTX_OPERAND_VEC && b->kind == PTX_OPERAND_VEC && a->vec.num == b->vec.num &&
          operand_regs_equal(a, 0, b, 0, a->vec.num);
}

static bool
same_mma_form(const struct ptx_instr *a, const struct ptx_instr *b)
{
   if (strcmp(a->opcode, b->opcode) != 0 || a->num_mods != b->num_mods || a->num_ops != 4 || b->num_ops != 4)
      return false;
   for (unsigned i = 0; i < a->num_mods; i++)
      if (strcmp(a->mods[i], b->mods[i]) != 0)
         return false;
   return true;
}

static bool
instr_index(struct ptx_builder *pb, const struct ptx_instr *instr, unsigned *idx)
{
   const struct ptx_block_item *items = pb->entry->items;
   ptrdiff_t off = (const char *)instr - (const char *)items;
   if (off < 0 || off % sizeof(*items) != offsetof(struct ptx_block_item, instr))
      return false;
   *idx = off / sizeof(*items);
   return *idx < pb->entry->num_items;
}

static const struct ptx_instr *
eager_pair_next(struct ptx_builder *pb, const struct ptx_instr *instr, unsigned c_regs, unsigned d_regs)
{
   unsigned idx;
   if (!instr_index(pb, instr, &idx) || idx + 1 >= pb->entry->num_items)
      return NULL;
   const struct ptx_block_item *item = &pb->entry->items[idx + 1];
   if (item->is_label || item->instr.guard || strcmp(item->instr.opcode, "mma") != 0 ||
       !same_mma_form(instr, &item->instr) || !operands_equal(&instr->ops[1], &item->instr.ops[1]))
      return NULL;
   const struct ptx_instr *next = &item->instr;
   if (next->ops[0].kind != PTX_OPERAND_VEC || next->ops[0].vec.num != d_regs || next->ops[3].kind != PTX_OPERAND_VEC ||
       next->ops[3].vec.num != c_regs)
      return NULL;
   if (regs_overlap(&instr->ops[0], &next->ops[2]) || regs_overlap(&instr->ops[0], &next->ops[3]))
      return NULL;
   return next;
}

void
ptx_mma_analyze(struct ptx_builder *pb)
{
   const struct ptx_entry *entry = pb->entry;
   if (!(pb->opts->hw_features & (PTX_HW_CMAT_F16 | PTX_HW_CMAT_FP8)))
      return;

   unsigned num_mma = 0;
   for (unsigned i = 0; i < entry->num_items; i++)
      if (!entry->items[i].is_label &&
          (strcmp(entry->items[i].instr.opcode, "mma") == 0 || strcmp(entry->items[i].instr.opcode, "wmma") == 0))
         num_mma++;
   if (!num_mma)
      return;

   struct ptx_mma_state *mma = rzalloc(pb->mem_ctx, struct ptx_mma_state);
   pb->mma = mma;
   mma_stage_init(pb);
}

unsigned
ptx_mma_shared_end(struct ptx_builder *pb)
{
   if (!pb->mma || !pb->mma->stage_size)
      return 0;
   return pb->mma->stage_offset + pb->mma->stage_size;
}

bool
ptx_emit_mma(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   unsigned k = find_shape_k(instr);
   if (!k)
      return ptx_fail(pb, instr, "unsupported mma shape");
   if (!ptx_instr_has_mod(instr, ".row") || !ptx_instr_has_mod(instr, ".col"))
      return ptx_fail(pb, instr, "unsupported mma layout");

   if (pb->mma && instr == pb->mma->skip) {
      pb->mma->skip = NULL;
      return true;
   }
   struct mma_form f;
   if (!mma_types(pb, instr, k, &f, false))
      return false;
   if (instr->num_ops != 4)
      return ptx_fail(pb, instr, "expected four fragments");

   unsigned c_regs = f.ctype == PTX_TYPE_F16 ? 2 : 4;
   unsigned d_regs = f.dtype == PTX_TYPE_F16 ? 2 : 4;
   nir_def *a[MMA_FRAG_MAX_REGS], *bf[2], *c[MMA_FRAG_MAX_REGS];
   if (!load_fragment(pb, instr, &instr->ops[1], f.a_regs, a) || !load_fragment(pb, instr, &instr->ops[2], f.b_regs, bf) ||
       !load_fragment(pb, instr, &instr->ops[3], c_regs, c))
      return false;
   if (instr->ops[0].kind != PTX_OPERAND_VEC || instr->ops[0].vec.num != d_regs)
      return ptx_fail(pb, instr, "expected a destination fragment of %u registers", d_regs);

   nir_def *acc[2][2];
   if (mma_use_hw(pb, &f)) {
      nir_def *out[MMA_TILES][2][2];
      nir_def *bf2[2 * 2], *c2[2 * MMA_FRAG_MAX_REGS];
      const struct ptx_instr *next = eager_pair_next(pb, instr, c_regs, d_regs);
      unsigned n_tiles = 1;
      if (next) {
         memcpy(bf2, bf, f.b_regs * sizeof(*bf));
         memcpy(c2, c, c_regs * sizeof(*c));
         if (!load_fragment(pb, next, &next->ops[2], f.b_regs, &bf2[f.b_regs]) ||
             !load_fragment(pb, next, &next->ops[3], c_regs, &c2[c_regs]))
            return false;
         n_tiles = 2;
      }
      if (!mma_eager(pb, instr, &f, a, next ? bf2 : bf, n_tiles, next ? c2 : c, out))
         return false;
      for (unsigned tile = 0; tile < n_tiles; tile++)
         store_accumulator(pb, tile ? &next->ops[0] : &instr->ops[0], 0, f.dtype, out[tile]);
      if (next)
         pb->mma->skip = next;
      return !pb->failed;
   }
   mma_core(pb, &f, a, bf, c, acc);
   store_accumulator(pb, &instr->ops[0], 0, f.dtype, acc);
   return !pb->failed;
}

bool
ptx_emit_wmma(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   if (!ptx_instr_has_mod(instr, ".mma"))
      return ptx_fail(pb, instr, "only wmma.mma is supported");
   if (!ptx_instr_has_mod(instr, ".m16n16k16") || !ptx_instr_has_mod(instr, ".row") || !ptx_instr_has_mod(instr, ".col"))
      return ptx_fail(pb, instr, "unsupported wmma form");

   struct mma_form f;
   if (!wmma_types(instr, &f))
      return ptx_fail(pb, instr, "unsupported wmma types");
   if (instr->num_ops != 4)
      return ptx_fail(pb, instr, "expected four fragments");

   unsigned c_regs = f.ctype == PTX_TYPE_F16 ? 4 : 8;
   unsigned d_regs = f.dtype == PTX_TYPE_F16 ? 4 : 8;
   nir_def *a[MMA_WMMA_REGS], *bf[MMA_WMMA_REGS], *c[MMA_WMMA_REGS];
   if (!load_fragment(pb, instr, &instr->ops[1], MMA_WMMA_REGS, a) ||
       !load_fragment(pb, instr, &instr->ops[2], MMA_WMMA_REGS, bf) ||
       !load_fragment(pb, instr, &instr->ops[3], c_regs, c))
      return false;
   if (instr->ops[0].kind != PTX_OPERAND_VEC || instr->ops[0].vec.num != d_regs)
      return ptx_fail(pb, instr, "expected a destination fragment of %u registers", d_regs);

   if (mma_use_hw(pb, &f)) {
      nir_def *out[MMA_TILES][2][2];
      if (!mma_eager(pb, instr, &f, a, bf, MMA_TILES, c, out))
         return false;
      for (unsigned tile = 0; tile < MMA_TILES; tile++)
         store_accumulator(pb, &instr->ops[0], tile * (d_regs / 2), f.dtype, out[tile]);
      return !pb->failed;
   }

   for (unsigned tile = 0; tile < MMA_TILES; tile++) {
      nir_def *acc[2][2];
      mma_core(pb, &f, a, &bf[tile * 2], &c[tile * (c_regs / 2)], acc);
      store_accumulator(pb, &instr->ops[0], tile * (d_regs / 2), f.dtype, acc);
   }
   return !pb->failed;
}

static nir_def *
address_register(struct ptx_builder *pb, const struct ptx_instr *instr, const struct ptx_operand *op, unsigned bits)
{
   if (op->kind != PTX_OPERAND_ADDR || op->addr.base_name || op->addr.num_coords) {
      ptx_fail(pb, instr, "expected a register address");
      return NULL;
   }
   struct ptx_operand reg = ptx_addr_base_reg(op);
   nir_def *base = ptx_load_operand(pb, &reg, PTX_TYPE_NONE);
   if (!base)
      return NULL;
   base = nir_u2uN(&pb->b, base, bits);
   return nir_iadd_imm(&pb->b, base, op->addr.offset);
}

bool
ptx_emit_ldmatrix(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   unsigned num = ptx_instr_has_mod(instr, ".x4") ? 4 : ptx_instr_has_mod(instr, ".x2") ? 2 : 1;
   bool trans = ptx_instr_has_mod(instr, ".trans");
   if (!ptx_instr_has_mod(instr, ".m8n8") || !ptx_instr_has_mod(instr, ".b16") || !ptx_instr_has_mod(instr, ".shared"))
      return ptx_fail(pb, instr, "unsupported ldmatrix form");
   if (instr->num_ops != 2)
      return ptx_fail(pb, instr, "expected two operands");
   const struct ptx_operand *dst = &instr->ops[0];
   bool vec_ok = num == 1 ? dst->kind == PTX_OPERAND_REG : dst->kind == PTX_OPERAND_VEC && dst->vec.num == num;
   if (!vec_ok)
      return ptx_fail(pb, instr, "expected %u destination registers", num);

   nir_def *addr = address_register(pb, instr, &instr->ops[1], 32);
   if (!addr)
      return false;

   nir_def *lane = ptx_warp_lane(pb);
   nir_def *base = ptx_warp_base(pb);
   nir_def *g = nir_ushr_imm(b, lane, 2);
   nir_def *t = nir_iand_imm(b, lane, 3);

   for (unsigned i = 0; i < num; i++) {
      nir_def *val;
      if (!trans) {
         nir_def *row_addr = nir_shuffle(b, addr, nir_iadd_imm(b, nir_iadd(b, base, g), i * 8));
         val = nir_load_shared(b, 1, 32, nir_iadd(b, row_addr, nir_imul_imm(b, t, 4)), .align_mul = 4);
      } else {
         nir_def *halves[2];
         for (unsigned h = 0; h < 2; h++) {
            nir_def *row = nir_iadd_imm(b, nir_imul_imm(b, t, 2), h);
            nir_def *row_addr = nir_shuffle(b, addr, nir_iadd_imm(b, nir_iadd(b, base, row), i * 8));
            halves[h] = nir_load_shared(b, 1, 16, nir_iadd(b, row_addr, nir_imul_imm(b, g, 2)), .align_mul = 2);
         }
         val = nir_pack_32_2x16_split(b, halves[0], halves[1]);
      }
      const struct ptx_operand *reg = num == 1 ? dst : &dst->vec.elems[i];
      ptx_store_reg(pb, reg, val);
   }
   return !pb->failed;
}

bool
ptx_emit_cp_async(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   if (ptx_instr_has_mod(instr, ".commit_group") || ptx_instr_has_mod(instr, ".wait_group") ||
       ptx_instr_has_mod(instr, ".wait_all"))
      return true;
   if (!ptx_instr_has_mod(instr, ".async") || !ptx_instr_has_mod(instr, ".shared") || !ptx_instr_has_mod(instr, ".global"))
      return ptx_fail(pb, instr, "unsupported cp form");
   if (instr->num_ops < 3 || instr->ops[2].kind != PTX_OPERAND_IMM)
      return ptx_fail(pb, instr, "expected [dst], [src], size");
   unsigned size = instr->ops[2].imm.bits;
   if (size != 4 && size != 8 && size != 16)
      return ptx_fail(pb, instr, "unsupported cp.async size");

   nir_def *dst = address_register(pb, instr, &instr->ops[0], 32);
   nir_def *src = address_register(pb, instr, &instr->ops[1], 64);
   if (!dst || !src)
      return false;

   unsigned dwords = size / 4;
   nir_def *val = nir_build_load_global(b, dwords, 32, src, .align_mul = size);
   if (instr->num_ops >= 4) {
      nir_def *src_size = ptx_load_operand(pb, &instr->ops[3], PTX_TYPE_U32);
      if (!src_size)
         return false;
      nir_def *comps[4];
      for (unsigned i = 0; i < dwords; i++) {
         nir_def *remaining = nir_iadd_imm(b, src_size, -(int)(i * 4));
         nir_def *bits = nir_iclamp(b, nir_imul_imm(b, remaining, 8), nir_imm_int(b, 0), nir_imm_int(b, 32));
         nir_def *full = nir_ige_imm(b, bits, 32);
         nir_def *mask = nir_bcsel(b, full, nir_imm_int(b, ~0u), nir_iadd_imm(b, nir_ishl(b, nir_imm_int(b, 1), bits), -1));
         comps[i] = nir_iand(b, nir_channel(b, val, i), mask);
      }
      val = nir_vec(b, comps, dwords);
   }
   nir_store_shared(b, val, dst, .write_mask = BITFIELD_MASK(dwords), .align_mul = size);
   return !pb->failed;
}

bool
ptx_emit_movmatrix(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   if (!ptx_instr_has_mod(instr, ".m8n8") || !ptx_instr_has_mod(instr, ".trans") || !ptx_instr_has_mod(instr, ".b16"))
      return ptx_fail(pb, instr, "unsupported movmatrix form");
   if (instr->num_ops != 2)
      return ptx_fail(pb, instr, "expected two operands");

   nir_def *src = ptx_load_operand(pb, &instr->ops[1], PTX_TYPE_B32);
   if (!src)
      return false;

   nir_def *lane = ptx_warp_lane(pb);
   nir_def *base = ptx_warp_base(pb);
   nir_def *row = nir_ushr_imm(b, lane, 2);
   nir_def *t = nir_iand_imm(b, lane, 3);
   nir_def *row_half = nir_iand_imm(b, row, 1);
   nir_def *src_lane_base = nir_iadd(b, base, nir_ushr_imm(b, row, 1));

   nir_def *halves[2];
   for (unsigned i = 0; i < 2; i++) {
      nir_def *col = nir_iadd_imm(b, nir_imul_imm(b, t, 2), i);
      nir_def *src_lane = nir_iadd(b, src_lane_base, nir_imul_imm(b, col, 4));
      nir_def *dword = nir_shuffle(b, src, src_lane);
      halves[i] = nir_bcsel(b, nir_ine_imm(b, row_half, 0), half_of(b, dword, 1), half_of(b, dword, 0));
   }
   ptx_store_reg(pb, &instr->ops[0], nir_pack_32_2x16_split(b, halves[0], halves[1]));
   return !pb->failed;
}
