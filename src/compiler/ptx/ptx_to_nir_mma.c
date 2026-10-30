/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

/* Three paths emit a PTX mma: a dot-product emulation (mma_core), one cooperative matrix
 * multiply per instruction with the fragments staged through shared memory (mma_eager), and
 * accumulators kept resident in a cooperative matrix across a chain of instructions
 * (mma_resident), with A/B built straight from fragment registers or ldmatrix rows. */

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

struct mma_frag {
   const struct ptx_operand *op;
   unsigned first;
   unsigned count;
   bool acc_f16;
   bool regs_f16;
   bool eligible;
   int pair;
   unsigned tile;
};

enum mma_residency {
   MMA_UNKNOWN,
   MMA_IN_MATRIX,
   MMA_IN_REGS,
};

struct mma_pair {
   struct mma_frag *frag[MMA_TILES];
   bool acc_f16;
   bool regs_f16;
   nir_variable *cmat;
   nir_variable *in_matrix;
   /* Static knowledge of in_matrix within straight-line code, reset by ptx_mma_flow_reset. */
   enum mma_residency known;
};

struct mma_unit {
   const struct ptx_instr *instr;
   const struct ptx_instr *second;
   struct mma_form f;
   int pair;
   bool staged;
   nir_deref_instr *cm_a[2];
   nir_deref_instr *cm_b[2];
};

struct ldm_reg {
   unsigned matrix;
   bool valid;
   const struct ptx_instr *producer;
   unsigned producer_idx;
   nir_variable *addr;
   nir_variable *epoch;
};

struct ptx_mma_state {
   unsigned stage_offset;
   unsigned stage_size;
   unsigned stage_slots;
   unsigned stage_warp_bytes;
   unsigned run_max;
   struct mma_frag *frags;
   unsigned num_frags;
   struct mma_pair *pairs;
   unsigned num_pairs;
   bool *marks;
   struct hash_table *reg_frags;
   struct mma_frag **link_frag;
   bool *link_start;
   /* Registers whose only definition is a mov of immediate zero. */
   struct hash_table *zero_regs;
   struct hash_table *ldm_regs;
   nir_variable *shared_epoch;
   const struct ptx_instr *skip;
   struct {
      unsigned count;
      unsigned next;
      struct mma_unit units[MMA_RUN_MAX_UNITS];
   } run;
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

/* fp8 A/B operands are built straight from the fragment registers when the lane layout is known. */
static bool
ab_direct(struct ptx_builder *pb, const struct mma_form *f)
{
   return f->fp8 && pb->opts->cmat_lane_layout == PTX_CMAT_LANES_AMD_GFX12;
}

static unsigned
cmat_ab_lane_elems(struct ptx_builder *pb)
{
   return pb->opts->cmat_lane_layout == PTX_CMAT_LANES_AMD_GFX12 ? 8 : 16;
}

static bool
entry_stages_ab(struct ptx_builder *pb)
{
   const struct ptx_entry *entry = pb->entry;
   for (unsigned i = 0; i < entry->num_items; i++) {
      if (entry->items[i].is_label)
         continue;
      const struct ptx_instr *instr = &entry->items[i].instr;
      if (strcmp(instr->opcode, "wmma") == 0)
         return true;
      if (strcmp(instr->opcode, "mma") != 0)
         continue;
      unsigned k = find_shape_k(instr);
      struct mma_form f;
      if (!k || !mma_types(pb, instr, k, &f, true) || !ab_direct(pb, &f))
         return true;
   }
   return false;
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
   bool stage_ab = entry_stages_ab(pb);
   if (per_warp < MMA_STAGE_C_BYTES + (stage_ab ? MMA_STAGE_SLOT_BYTES : 0))
      return;
   mma->stage_slots = stage_ab ? MIN2(MMA_RUN_MAX_UNITS, (per_warp - MMA_STAGE_C_BYTES) / MMA_STAGE_SLOT_BYTES) : 0;
   mma->run_max = stage_ab ? mma->stage_slots : MMA_RUN_MAX_UNITS;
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

/* f32 accumulator tiles use a lane-oriented shared memory layout on the GFX12 lane
 * layout (lane L holds column L & 15, rows 8 * (L >> 4) + i). Element (row, col) lives
 * at dword 128 * q + 4 * (col + 16 * (row >> 3)) + (row & 3) with q = (row >> 2) & 1, so
 * each lane moves its eight elements with two contiguous 16-byte accesses, and the
 * fragment-order accesses move a lane's two columns of a row as one 8-byte pair. */
static bool
acc_direct(struct ptx_builder *pb, bool acc_f16)
{
   return !acc_f16 && pb->opts->cmat_lane_layout == PTX_CMAT_LANES_AMD_GFX12;
}

/* Dword index of the lane's two f32 elements (cc = 0, 1) of a row: consecutive in fragment
 * order, 4 dwords apart in the lane-oriented layout. */
static nir_def *
acc_pair_index(struct ptx_builder *pb, const struct lane_coords *lc, nir_def *grow, unsigned tile, unsigned *stride)
{
   nir_builder *b = &pb->b;
   if (acc_direct(pb, false)) {
      nir_def *q = nir_iand_imm(b, nir_ushr_imm(b, grow, 2), 1);
      nir_def *col = nir_iadd_imm(b, nir_imul_imm(b, lc->t, 2), tile * 8);
      nir_def *slot = nir_iadd(b, col, nir_imul_imm(b, nir_ushr_imm(b, grow, 3), 16));
      *stride = 4;
      return nir_iadd(b, nir_iadd(b, nir_imul_imm(b, q, 128), nir_imul_imm(b, slot, 4)), nir_iand_imm(b, grow, 3));
   }
   *stride = 1;
   return nir_iadd_imm(b, nir_iadd(b, nir_imul_imm(b, grow, 16), nir_imul_imm(b, lc->t, 2)), tile * 8);
}

static void
stage_c_pair(struct ptx_builder *pb, nir_def *base, const struct lane_coords *lc, nir_def *grow, unsigned tile,
             nir_def *v0, nir_def *v1)
{
   unsigned stride;
   nir_def *idx = acc_pair_index(pb, lc, grow, tile, &stride);
   stage_store(pb, base, idx, 0, v0);
   stage_store(pb, base, idx, stride, v1);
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

static nir_deref_instr *
acc_lane_run(struct ptx_builder *pb, nir_def *base, unsigned quarter)
{
   nir_builder *b = &pb->b;
   nir_def *lane = ptx_warp_lane(pb);
   nir_def *addr = nir_iadd(b, base, nir_iadd_imm(b, nir_imul_imm(b, lane, 16), quarter * (MMA_STAGE_C_BYTES / 2)));
   return nir_build_deref_cast_with_alignment(b, addr, nir_var_mem_shared, glsl_vec4_type(), 16, 16, 0);
}

static void
acc_store_tile(struct ptx_builder *pb, nir_deref_instr *cm, nir_def *base, bool acc_f16)
{
   nir_builder *b = &pb->b;
   if (!acc_direct(pb, acc_f16)) {
      cmat_store_tile(pb, cm, base, 0, acc_glsl_type(acc_f16), MMA_TILE_DIM);
      return;
   }
   for (unsigned q = 0; q < 2; q++) {
      nir_def *v[4];
      for (unsigned i = 0; i < 4; i++)
         v[i] = nir_cmat_extract(b, 32, &cm->def, nir_imm_int(b, q * 4 + i));
      nir_store_deref(b, acc_lane_run(pb, base, q), nir_vec(b, v, 4), 0xf);
   }
}

static void
acc_load_tile(struct ptx_builder *pb, nir_deref_instr *cm, nir_def *base, bool acc_f16)
{
   nir_builder *b = &pb->b;
   if (!acc_direct(pb, acc_f16)) {
      cmat_load_tile(pb, cm, base, 0, acc_glsl_type(acc_f16), MMA_TILE_DIM, GLSL_MATRIX_LAYOUT_ROW_MAJOR);
      return;
   }
   nir_cmat_construct(b, &cm->def, nir_imm_float(b, 0.0f));
   for (unsigned q = 0; q < 2; q++) {
      nir_def *v = nir_load_deref(b, acc_lane_run(pb, base, q));
      for (unsigned i = 0; i < 4; i++)
         nir_cmat_insert(b, &cm->def, nir_channel(b, v, i), &cm->def, nir_imm_int(b, q * 4 + i));
   }
}

static void
stage_c_tile(struct ptx_builder *pb, nir_def *base, bool acc_f16, nir_def **c, unsigned tile)
{
   nir_builder *b = &pb->b;
   struct lane_coords lc;
   compute_lane_coords(pb, &lc);
   for (unsigned rowsel = 0; rowsel < 2; rowsel++) {
      nir_def *grow = rowsel ? lc.g8 : lc.g;
      if (acc_f16) {
         nir_def *idx = nir_iadd(b, nir_imul_imm(b, grow, 8), lc.t);
         stage_store(pb, base, idx, tile * 4, c ? c[rowsel] : lc.zero);
      } else {
         stage_c_pair(pb, base, &lc, grow, tile, c ? c[rowsel * 2] : lc.zero, c ? c[rowsel * 2 + 1] : lc.zero);
      }
   }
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

/* Build the fp8 A or B matrices of one k32 mma straight from the lanes' fragment
 * registers. AMD lane L holds row/column (L & 15) and k = 8 * (L >> 4) + 0..7 of
 * each k16 half; NVIDIA lane 4g+t holds row/column g and k = 4t..4t+3 (regs 0/1 for
 * k < 16 and rows g / g+8, regs 2/3 for k >= 16). Lanes with (lane & 1) == d keep
 * their lower-half register and the others take the neighbour's upper-half one, so
 * one permute serves both row halves. NULL registers read as zero.
 */
static void
direct_ab_fp8(struct ptx_builder *pb, nir_def *lo[2], nir_def *hi[2], bool is_b, enum glsl_base_type base,
              nir_deref_instr *cm[2])
{
   nir_builder *b = &pb->b;
   nir_def *lane = ptx_warp_lane(pb);
   nir_def *zero = nir_imm_int(b, 0);
   nir_def *flip = nir_b2i32(b, nir_ige_imm(b, nir_iand_imm(b, lane, 15), 8));
   /* Two independent parity predicates: bcsel(inot(odd), x, y) is canonicalised to
    * bcsel(odd, y, x), which moves the DPP-swapped value into the operand v_cndmask
    * cannot apply DPP to and costs a separate v_mov per register. */
   nir_def *odd = nir_inverse_ballot_imm(b, 0xaaaaaaaaaaaaaaaaull, pb->opts->subgroup_size);
   nir_def *even = nir_inverse_ballot_imm(b, 0x5555555555555555ull, pb->opts->subgroup_size);
   nir_def *src_base = nir_iadd(b, ptx_warp_base(pb), nir_iadd(b, nir_imul_imm(b, nir_iand_imm(b, lane, 7), 4),
                                                                 nir_imul_imm(b, nir_ushr_imm(b, lane, 4), 2)));
   for (unsigned h = 0; h < 2; h++) {
      cm[h] = cmat_ab_temp(pb, base, is_b);
      nir_cmat_construct(b, &cm[h]->def, nir_imm_intN_t(b, 0, 8));
      if (!lo[h] && !hi[h])
         continue;
      nir_def *swapped = hi[h] ? nir_shuffle_xor(b, hi[h], nir_imm_int(b, 1)) : zero;
      for (unsigned d = 0; d < 2; d++) {
         nir_def *take_lo = d ? odd : even;
         nir_def *z = nir_bcsel(b, take_lo, lo[h] ? lo[h] : zero, swapped);
         nir_def *idx = nir_iadd(b, src_base, nir_ixor(b, nir_imm_int(b, d), flip));
         nir_def *bytes = nir_unpack_32_4x8(b, nir_shuffle(b, z, idx));
         for (unsigned j = 0; j < 4; j++)
            nir_cmat_insert(b, &cm[h]->def, nir_channel(b, bytes, j), &cm[h]->def, nir_imm_int(b, d * 4 + j));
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
   if (ab_direct(pb, f)) {
      nir_def *a_lo[2] = {a[0], a[2]}, *a_hi[2] = {a[1], a[3]};
      nir_def *b_lo[2] = {bf[0], bf[1]};
      nir_def *b_hi[2] = {n_tiles == 2 ? bf[f->b_regs] : NULL, n_tiles == 2 ? bf[f->b_regs + 1] : NULL};
      direct_ab_fp8(pb, a_lo, a_hi, false, t.base, cm_a);
      direct_ab_fp8(pb, b_lo, b_hi, true, t.base, cm_b);
   } else {
      stage_a(pb, base, 0, f, a);
      for (unsigned tile = 0; tile < n_tiles; tile++)
         stage_b(pb, base, 0, f, &bf[tile * f->b_regs], tile);
      load_ab(pb, base, 0, &t, f->k_halves, cm_a, cm_b);
   }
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

static struct mma_frag *
frag_for_reg(struct ptx_builder *pb, const struct ptx_operand *reg)
{
   if (!pb->mma->reg_frags || reg->kind != PTX_OPERAND_REG)
      return NULL;
   return ptx_reg_table_search(pb->mma->reg_frags, reg);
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

static bool
mma_candidate_form(struct ptx_builder *pb, const struct ptx_instr *instr, struct mma_form *f, bool *is_wmma)
{
   if (instr->num_ops != 4 || !ptx_instr_has_mod(instr, ".row") || !ptx_instr_has_mod(instr, ".col"))
      return false;
   if (strcmp(instr->opcode, "mma") == 0) {
      unsigned k = find_shape_k(instr);
      if (!k || !mma_types(pb, instr, k, f, true))
         return false;
      *is_wmma = false;
   } else if (strcmp(instr->opcode, "wmma") == 0) {
      if (!ptx_instr_has_mod(instr, ".mma") || !ptx_instr_has_mod(instr, ".m16n16k16") || !wmma_types(instr, f))
         return false;
      *is_wmma = true;
   } else {
      return false;
   }
   if (f->ctype != f->dtype || !mma_use_hw(pb, f))
      return false;
   unsigned c_regs = (f->ctype == PTX_TYPE_F16 ? 2 : 4) * (*is_wmma ? 2 : 1);
   return instr->ops[3].kind == PTX_OPERAND_VEC && instr->ops[3].vec.num == c_regs &&
          instr->ops[0].kind == PTX_OPERAND_VEC && instr->ops[0].vec.num == c_regs;
}

static bool
mma_candidate(struct ptx_builder *pb, const struct ptx_instr *instr, struct mma_form *f, bool *is_wmma)
{
   return mma_candidate_form(pb, instr, f, is_wmma) && operands_equal(&instr->ops[3], &instr->ops[0]);
}

static bool
link_start(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   unsigned idx;
   return pb->mma->link_start && instr_index(pb, instr, &idx) && pb->mma->link_start[idx];
}

/* A chained mma consumes the previous one's D as its C; the fragment follows the chain. */
static void
link_advance(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   unsigned idx;
   if (!pb->mma->link_frag || !instr_index(pb, instr, &idx) || !pb->mma->link_frag[idx])
      return;
   struct mma_frag *frag = pb->mma->link_frag[idx];
   frag->op = &instr->ops[0];
   frag->first = 0;
}

/* Finds the pair whose accumulator the instruction updates and the tiles (bitmask) it touches. */
static bool
resident_lookup(struct ptx_builder *pb, const struct ptx_instr *instr, struct mma_pair **pair, unsigned *tiles)
{
   struct ptx_mma_state *mma = pb->mma;
   if (!mma || !mma->num_pairs)
      return false;
   unsigned idx;
   if (mma->link_frag && instr_index(pb, instr, &idx) && mma->link_frag[idx]) {
      struct mma_frag *frag = mma->link_frag[idx];
      if (!frag->eligible || frag->pair < 0)
         return false;
      *pair = &mma->pairs[frag->pair];
      *tiles = 1u << frag->tile;
      return true;
   }
   struct mma_form f;
   bool is_wmma;
   if (!mma_candidate(pb, instr, &f, &is_wmma))
      return false;
   const struct ptx_operand *c = &instr->ops[3];
   unsigned per_tile = c->vec.num / (is_wmma ? 2 : 1);
   int pair_idx = -1;
   *tiles = 0;
   for (unsigned h = 0; h < (is_wmma ? 2u : 1u); h++) {
      struct mma_frag *frag = frag_for_reg(pb, &c->vec.elems[h * per_tile]);
      if (!frag || !frag->eligible || frag->count != per_tile ||
          !operand_regs_equal(frag->op, frag->first, c, h * per_tile, per_tile))
         return false;
      if (pair_idx >= 0 && frag->pair != pair_idx)
         return false;
      pair_idx = frag->pair;
      *tiles |= 1u << frag->tile;
   }
   *pair = &mma->pairs[pair_idx];
   return true;
}

static bool
operand_touches_resident(struct ptx_builder *pb, const struct ptx_operand *op)
{
   switch (op->kind) {
   case PTX_OPERAND_REG: {
      struct mma_frag *frag = frag_for_reg(pb, op);
      return frag && frag->eligible;
   }
   case PTX_OPERAND_VEC:
      for (unsigned i = 0; i < op->vec.num; i++)
         if (operand_touches_resident(pb, &op->vec.elems[i]))
            return true;
      return false;
   case PTX_OPERAND_ADDR: {
      if (op->addr.base_reg) {
         struct ptx_operand reg = ptx_addr_base_reg(op);
         if (operand_touches_resident(pb, &reg))
            return true;
      }
      for (unsigned i = 0; i < op->addr.num_coords; i++)
         if (operand_touches_resident(pb, &op->addr.coords[i]))
            return true;
      return false;
   }
   default:
      return false;
   }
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
   struct mma_pair *pair;
   unsigned tiles;
   if (resident_lookup(pb, next, &pair, &tiles))
      return NULL;
   if (operand_touches_resident(pb, &next->ops[0]) || operand_touches_resident(pb, &next->ops[2]) ||
       operand_touches_resident(pb, &next->ops[3]))
      return NULL;
   return next;
}

static struct mma_frag *
find_or_add_frag(struct ptx_builder *pb, const struct ptx_operand *op, unsigned first, unsigned count, bool acc_f16,
                 bool regs_f16)
{
   struct ptx_mma_state *mma = pb->mma;
   for (unsigned i = 0; i < mma->num_frags; i++) {
      struct mma_frag *frag = &mma->frags[i];
      if (frag->count == count && operand_regs_equal(frag->op, frag->first, op, first, count)) {
         if (frag->acc_f16 != acc_f16 || frag->regs_f16 != regs_f16)
            frag->eligible = false;
         return frag;
      }
   }
   struct mma_frag *frag = &mma->frags[mma->num_frags++];
   frag->op = op;
   frag->first = first;
   frag->count = count;
   frag->acc_f16 = acc_f16;
   frag->regs_f16 = regs_f16;
   frag->eligible = true;
   frag->pair = -1;
   for (unsigned i = 0; i < count; i++) {
      const struct ptx_operand *reg = &op->vec.elems[first + i];
      struct mma_frag *other = frag_for_reg(pb, reg);
      if (other) {
         other->eligible = false;
         frag->eligible = false;
         continue;
      }
      ptx_reg_table_insert(mma->reg_frags, reg, frag);
   }
   return frag;
}

static void
make_pair(struct ptx_builder *pb, struct mma_frag *f0, struct mma_frag *f1)
{
   struct ptx_mma_state *mma = pb->mma;
   struct mma_pair *pair = &mma->pairs[mma->num_pairs];
   pair->frag[0] = f0;
   pair->frag[1] = f1;
   pair->acc_f16 = f0->acc_f16;
   pair->regs_f16 = f0->regs_f16;
   f0->pair = mma->num_pairs;
   f0->tile = 0;
   if (f1) {
      f1->pair = mma->num_pairs;
      f1->tile = 1;
   }
   mma->num_pairs++;
}

struct reg_du {
   unsigned defs, uses;
};

static struct reg_du *
reg_du_get(struct ptx_builder *pb, struct hash_table *ht, const struct ptx_operand *reg)
{
   struct reg_du *du = ptx_reg_table_search(ht, reg);
   if (du)
      return du;
   du = rzalloc(pb->mem_ctx, struct reg_du);
   ptx_reg_table_insert(ht, reg, du);
   return du;
}

static void
count_regs(struct ptx_builder *pb, struct hash_table *ht, const struct ptx_operand *op, bool is_def, bool is_use)
{
   switch (op->kind) {
   case PTX_OPERAND_REG: {
      struct reg_du *du = reg_du_get(pb, ht, op);
      du->defs += is_def;
      du->uses += is_use;
      break;
   }
   case PTX_OPERAND_VEC:
      for (unsigned i = 0; i < op->vec.num; i++)
         count_regs(pb, ht, &op->vec.elems[i], is_def, is_use);
      break;
   case PTX_OPERAND_ADDR: {
      if (op->addr.base_reg) {
         struct ptx_operand reg = ptx_addr_base_reg(op);
         reg_du_get(pb, ht, &reg)->uses++;
      }
      for (unsigned i = 0; i < op->addr.num_coords; i++)
         count_regs(pb, ht, &op->addr.coords[i], false, true);
      break;
   }
   default:
      break;
   }
}

static struct hash_table *
count_entry_regs(struct ptx_builder *pb)
{
   static const char *const no_dst[] = {"st", "red", "bra", "brx", "bar", "barrier"};
   struct hash_table *ht = ptx_reg_table_create(pb->mem_ctx);
   const struct ptx_entry *entry = pb->entry;
   for (unsigned i = 0; i < entry->num_items; i++) {
      if (entry->items[i].is_label)
         continue;
      const struct ptx_instr *instr = &entry->items[i].instr;
      bool call = strcmp(instr->opcode, "call") == 0;
      bool has_dst = !call;
      for (unsigned j = 0; j < ARRAY_SIZE(no_dst); j++)
         if (strcmp(instr->opcode, no_dst[j]) == 0)
            has_dst = false;
      for (unsigned k = 0; k < instr->num_ops; k++) {
         bool is_def = call || (k == 0 && has_dst) || instr->ops[k].second_dst;
         count_regs(pb, ht, &instr->ops[k], is_def, call || !is_def);
      }
   }
   return ht;
}

static bool
straight_between(const struct ptx_entry *entry, unsigned from, unsigned to)
{
   static const char *const flow[] = {"bra", "brx", "call", "ret", "exit", "trap"};
   for (unsigned i = from + 1; i < to; i++) {
      const struct ptx_block_item *item = &entry->items[i];
      if (item->is_label || item->instr.guard)
         return false;
      for (unsigned j = 0; j < ARRAY_SIZE(flow); j++)
         if (strcmp(item->instr.opcode, flow[j]) == 0)
            return false;
   }
   return true;
}

static bool
frag_claim_regs(struct ptx_builder *pb, struct mma_frag *frag, const struct ptx_operand *op)
{
   for (unsigned i = 0; i < op->vec.num; i++) {
      const struct ptx_operand *reg = &op->vec.elems[i];
      if (reg->kind != PTX_OPERAND_REG || frag_for_reg(pb, reg))
         return false;
      for (unsigned j = 0; j < i; j++)
         if (ptx_regs_equal(reg, &op->vec.elems[j]))
            return false;
   }
   for (unsigned i = 0; i < op->vec.num; i++)
      ptx_reg_table_insert(pb->mma->reg_frags, &op->vec.elems[i], frag);
   frag->op = op;
   frag->first = 0;
   frag->count = op->vec.num;
   return true;
}

static struct mma_frag *
chain_head_frag(struct ptx_builder *pb, unsigned prod_idx, const struct ptx_instr *prod, const struct mma_form *f)
{
   struct ptx_mma_state *mma = pb->mma;
   if (mma->link_frag[prod_idx])
      return mma->link_frag[prod_idx];
   struct mma_frag *frag = &mma->frags[mma->num_frags];
   memset(frag, 0, sizeof(*frag));
   frag->regs_f16 = f->ctype == PTX_TYPE_F16;
   frag->acc_f16 = frag->regs_f16 && !f->fp8;
   frag->eligible = true;
   frag->pair = -1;
   if (!frag_claim_regs(pb, frag, &prod->ops[0]))
      return NULL;
   mma->num_frags++;
   mma->link_frag[prod_idx] = frag;
   mma->link_start[prod_idx] = true;
   return frag;
}

static bool
is_zero_mov(const struct ptx_instr *instr)
{
   return strcmp(instr->opcode, "mov") == 0 && !instr->guard && instr->num_ops == 2 &&
          instr->ops[0].kind == PTX_OPERAND_REG && instr->ops[1].kind == PTX_OPERAND_IMM &&
          instr->ops[1].imm.bits == 0;
}

/* True when every register of a fragment operand is a known constant zero. */
static bool
operand_is_zero(struct ptx_builder *pb, const struct ptx_operand *op)
{
   for (unsigned i = 0; i < op->vec.num; i++) {
      const struct ptx_operand *reg = &op->vec.elems[i];
      if (reg->kind != PTX_OPERAND_REG || !ptx_reg_table_search(pb->mma->zero_regs, reg))
         return false;
   }
   return true;
}

/* Links d = a * b + c chains where c is the previous mma's d and used nowhere else. */
static void
chain_analyze(struct ptx_builder *pb)
{
   struct ptx_mma_state *mma = pb->mma;
   const struct ptx_entry *entry = pb->entry;
   struct hash_table *du = count_entry_regs(pb);
   struct hash_table *producers = ptx_reg_table_create(pb->mem_ctx);
   mma->link_frag = rzalloc_array(pb->mem_ctx, struct mma_frag *, entry->num_items);
   mma->link_start = rzalloc_array(pb->mem_ctx, bool, entry->num_items);
   mma->zero_regs = ptx_reg_table_create(pb->mem_ctx);
   for (unsigned i = 0; i < entry->num_items; i++) {
      if (entry->items[i].is_label)
         continue;
      const struct ptx_instr *instr = &entry->items[i].instr;
      if (is_zero_mov(instr) && reg_du_get(pb, du, &instr->ops[0])->defs == 1)
         ptx_reg_table_insert(mma->zero_regs, &instr->ops[0], mma);
      struct mma_form f;
      bool is_wmma;
      if (!mma_candidate_form(pb, instr, &f, &is_wmma) || is_wmma)
         continue;
      const struct ptx_operand *d = &instr->ops[0], *c = &instr->ops[3];
      if (operands_equal(c, d) || c->vec.elems[0].kind != PTX_OPERAND_REG || d->vec.elems[0].kind != PTX_OPERAND_REG)
         continue;
      void *producer = ptx_reg_table_search(producers, &c->vec.elems[0]);
      if (producer) {
         unsigned j = (uintptr_t)producer - 1;
         const struct ptx_instr *prod = &entry->items[j].instr;
         bool ok = same_mma_form(prod, instr) && operands_equal(&prod->ops[0], c) && straight_between(entry, j, i);
         for (unsigned r = 0; ok && r < c->vec.num; r++) {
            struct reg_du *rd = reg_du_get(pb, du, &c->vec.elems[r]);
            ok = rd->defs == 1 && rd->uses == 1;
         }
         if (ok) {
            struct mma_frag *frag = chain_head_frag(pb, j, prod, &f);
            if (frag && frag_claim_regs(pb, frag, d))
               mma->link_frag[i] = frag;
         }
      }
      ptx_reg_table_insert(producers, &d->vec.elems[0], (void *)(uintptr_t)(i + 1));
   }
}

static bool
is_plain_ldmatrix(const struct ptx_instr *instr)
{
   return strcmp(instr->opcode, "ldmatrix") == 0 && !ptx_instr_has_mod(instr, ".trans") &&
          ptx_instr_has_mod(instr, ".m8n8") && ptx_instr_has_mod(instr, ".b16") &&
          ptx_instr_has_mod(instr, ".shared") && instr->num_ops == 2;
}

static struct ldm_reg *
ldm_lookup(struct ptx_builder *pb, const struct ptx_operand *reg, bool create)
{
   struct ptx_mma_state *mma = pb->mma;
   if (!mma->ldm_regs || reg->kind != PTX_OPERAND_REG)
      return NULL;
   struct ldm_reg *entry = ptx_reg_table_search(mma->ldm_regs, reg);
   if (entry || !create)
      return entry;
   entry = rzalloc(pb->mem_ctx, struct ldm_reg);
   entry->valid = true;
   ptx_reg_table_insert(mma->ldm_regs, reg, entry);
   return entry;
}

static void
ldm_mark_written(struct ptx_builder *pb, const struct ptx_operand *op)
{
   switch (op->kind) {
   case PTX_OPERAND_REG:
      ldm_lookup(pb, op, true)->valid = false;
      break;
   case PTX_OPERAND_VEC:
      for (unsigned i = 0; i < op->vec.num; i++)
         ldm_mark_written(pb, &op->vec.elems[i]);
      break;
   default:
      break;
   }
}

/* Registers written only by ldmatrix can feed A/B straight from their shared memory rows.
 * shared_epoch counts instructions that may write shared memory; each ldmatrix destination
 * records its row address and the epoch, and a use may reload the rows while the epochs
 * still match. */
static void
ldm_analyze(struct ptx_builder *pb)
{
   struct ptx_mma_state *mma = pb->mma;
   const struct ptx_entry *entry = pb->entry;
   if (pb->opts->cmat_lane_layout == PTX_CMAT_LANES_UNKNOWN)
      return;
   bool any = false;
   for (unsigned i = 0; i < entry->num_items && !any; i++)
      any = !entry->items[i].is_label && is_plain_ldmatrix(&entry->items[i].instr);
   if (!any)
      return;
   mma->ldm_regs = ptx_reg_table_create(pb->mem_ctx);
   for (unsigned i = 0; i < entry->num_items; i++) {
      if (entry->items[i].is_label)
         continue;
      const struct ptx_instr *instr = &entry->items[i].instr;
      if (is_plain_ldmatrix(instr)) {
         const struct ptx_operand *dst = &instr->ops[0];
         unsigned num = dst->kind == PTX_OPERAND_VEC ? dst->vec.num : 1;
         for (unsigned j = 0; j < num; j++) {
            const struct ptx_operand *reg = num == 1 ? dst : &dst->vec.elems[j];
            if (reg->kind != PTX_OPERAND_REG)
               continue;
            struct ldm_reg *e = ldm_lookup(pb, reg, true);
            if (!e->producer) {
               e->producer = instr;
               e->producer_idx = i;
               e->matrix = j;
            } else if (e->matrix != j) {
               e->valid = false;
            } else if (e->producer != instr) {
               e->producer = NULL;
            }
         }
         continue;
      }
      if (instr->num_ops > 0)
         ldm_mark_written(pb, &instr->ops[0]);
      for (unsigned k = 1; k < instr->num_ops; k++)
         if (instr->ops[k].second_dst)
            ldm_mark_written(pb, &instr->ops[k]);
   }
   mma->shared_epoch = nir_local_variable_create(pb->b.impl, glsl_uint_type(), "shared_epoch");
   nir_store_var(&pb->b, mma->shared_epoch, nir_imm_int(&pb->b, 0), 0x1);
   hash_table_foreach (mma->ldm_regs, he) {
      struct ldm_reg *e = he->data;
      if (!e->valid)
         continue;
      e->addr = nir_local_variable_create(pb->b.impl, glsl_uint_type(), "ldm_addr");
      e->epoch = nir_local_variable_create(pb->b.impl, glsl_uint_type(), "ldm_epoch");
   }
}

void
ptx_mma_analyze(struct ptx_builder *pb)
{
   nir_builder *b = &pb->b;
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

   mma->frags = rzalloc_array(pb->mem_ctx, struct mma_frag, num_mma * 2);
   mma->reg_frags = ptx_reg_table_create(pb->mem_ctx);
   bool *is_wmma = rzalloc_array(pb->mem_ctx, bool, entry->num_items);
   struct mma_frag **frag_of = rzalloc_array(pb->mem_ctx, struct mma_frag *, entry->num_items * 2);

   for (unsigned i = 0; i < entry->num_items; i++) {
      if (entry->items[i].is_label)
         continue;
      const struct ptx_instr *instr = &entry->items[i].instr;
      struct mma_form f;
      if (!mma_candidate(pb, instr, &f, &is_wmma[i]))
         continue;
      bool regs_f16 = f.ctype == PTX_TYPE_F16;
      unsigned tiles = is_wmma[i] ? 2 : 1;
      unsigned per_tile = instr->ops[3].vec.num / tiles;
      for (unsigned h = 0; h < tiles; h++)
         frag_of[i * 2 + h] = find_or_add_frag(pb, &instr->ops[3], h * per_tile, per_tile, regs_f16 && !f.fp8, regs_f16);
   }
   chain_analyze(pb);
   for (unsigned i = 0; i < entry->num_items; i++)
      if (mma->link_frag[i])
         frag_of[i * 2] = mma->link_frag[i];
   if (!mma->num_frags)
      return;

   mma->pairs = rzalloc_array(pb->mem_ctx, struct mma_pair, mma->num_frags);
   for (unsigned i = 0; i < entry->num_items; i++) {
      if (!is_wmma[i] || !frag_of[i * 2])
         continue;
      struct mma_frag *f0 = frag_of[i * 2], *f1 = frag_of[i * 2 + 1];
      if (f0->pair >= 0 || f1->pair >= 0) {
         if (!(f0->pair >= 0 && f0->pair == f1->pair && f0->tile == 0 && f1->tile == 1)) {
            f0->eligible = false;
            f1->eligible = false;
         }
         continue;
      }
      if (f0->eligible && f1->eligible && f0 != f1)
         make_pair(pb, f0, f1);
   }
   for (unsigned i = 0; i + 1 < entry->num_items; i++) {
      struct mma_frag *f0 = frag_of[i * 2], *f1 = frag_of[(i + 1) * 2];
      if (!f0 || !f1 || is_wmma[i] || is_wmma[i + 1] || f0 == f1 || f0->pair >= 0 || f1->pair >= 0 ||
          !f0->eligible || !f1->eligible || f0->acc_f16 != f1->acc_f16 || f0->regs_f16 != f1->regs_f16)
         continue;
      const struct ptx_instr *a = &entry->items[i].instr, *c = &entry->items[i + 1].instr;
      if (!same_mma_form(a, c) || !operands_equal(&a->ops[1], &c->ops[1]))
         continue;
      make_pair(pb, f0, f1);
   }
   for (unsigned i = 0; i < mma->num_frags; i++) {
      struct mma_frag *frag = &mma->frags[i];
      if (frag->eligible && frag->pair < 0)
         make_pair(pb, frag, NULL);
   }
   mma->marks = rzalloc_array(pb->mem_ctx, bool, mma->num_pairs);
   ldm_analyze(pb);
   for (unsigned i = 0; i < mma->num_pairs; i++) {
      struct mma_pair *pair = &mma->pairs[i];
      pair->cmat = nir_local_variable_create(b->impl, cmat_type(acc_base_type(pair->acc_f16), GLSL_CMAT_USE_ACCUMULATOR),
                                             "mma_acc");
      pair->in_matrix = nir_local_variable_create(b->impl, glsl_bool_type(), "mma_in_matrix");
      nir_store_var(b, pair->in_matrix, nir_imm_false(b), 0x1);
      pair->known = MMA_IN_REGS;
   }
}

unsigned
ptx_mma_shared_end(struct ptx_builder *pb)
{
   if (!pb->mma || !pb->mma->stage_size)
      return 0;
   return pb->mma->stage_offset + pb->mma->stage_size;
}

void
ptx_mma_run_reset(struct ptx_builder *pb)
{
   if (pb->mma)
      pb->mma->run.count = 0;
}

void
ptx_mma_flow_reset(struct ptx_builder *pb)
{
   if (!pb->mma)
      return;
   for (unsigned i = 0; i < pb->mma->num_pairs; i++)
      pb->mma->pairs[i].known = MMA_UNKNOWN;
}

static void
set_cursor(struct ptx_builder *pb, nir_block *block)
{
   pb->b.cursor = nir_after_block(block);
}

static nir_block *
branch_begin(struct ptx_builder *pb, nir_def *cond)
{
   nir_block *then_block = ptx_new_block(pb);
   nir_block *after = ptx_new_block(pb);
   nir_goto_if(&pb->b, then_block, cond, after);
   set_cursor(pb, then_block);
   return after;
}

static nir_block *
branch_begin_else(struct ptx_builder *pb, nir_def *cond, nir_block **else_block)
{
   nir_block *then_block = ptx_new_block(pb);
   *else_block = ptx_new_block(pb);
   nir_block *after = ptx_new_block(pb);
   nir_goto_if(&pb->b, then_block, cond, *else_block);
   set_cursor(pb, then_block);
   return after;
}

static void
branch_end(struct ptx_builder *pb, nir_block *after)
{
   nir_goto(&pb->b, after);
   set_cursor(pb, after);
}

static void
materialize(struct ptx_builder *pb, struct mma_pair *pair)
{
   nir_builder *b = &pb->b;
   if (pair->known == MMA_IN_REGS)
      return;
   nir_block *after = pair->known == MMA_IN_MATRIX ? NULL : branch_begin(pb, nir_load_var(b, pair->in_matrix));
   nir_def *base = mma_stage_base(pb);
   nir_deref_instr *cm = nir_build_deref_var(b, pair->cmat);
   acc_store_tile(pb, cm, base, pair->acc_f16);
   for (unsigned h = 0; h < MMA_TILES; h++) {
      struct mma_frag *frag = pair->frag[h];
      if (!frag)
         continue;
      nir_def *out[2][2];
      readback_tile(pb, base, pair->acc_f16, h, out);
      store_accumulator(pb, frag->op, frag->first, pair->regs_f16 ? PTX_TYPE_F16 : PTX_TYPE_F32, out);
   }
   nir_store_var(b, pair->in_matrix, nir_imm_false(b), 0x1);
   if (after)
      branch_end(pb, after);
   pair->known = MMA_IN_REGS;
}

static void
stage_c_regs(struct ptx_builder *pb, nir_def *base, const struct mma_pair *pair, nir_def **c, unsigned tile)
{
   if (pair->regs_f16 && !pair->acc_f16) {
      nir_def *vals[4];
      c_values_f32(pb, PTX_TYPE_F16, c, vals);
      stage_c_tile(pb, base, false, vals, tile);
   } else {
      stage_c_tile(pb, base, pair->acc_f16, c, tile);
   }
}

static bool
ensure_matrix(struct ptx_builder *pb, struct mma_pair *pair, const struct ptx_instr *const start[MMA_TILES])
{
   nir_builder *b = &pb->b;
   const bool any_start = start[0] || start[1];
   if (pair->known == MMA_IN_MATRIX && !any_start)
      return true;
   nir_block *after = pair->known == MMA_IN_REGS || any_start
                         ? NULL
                         : branch_begin(pb, nir_inot(b, nir_load_var(b, pair->in_matrix)));
   bool zero_start = any_start;
   for (unsigned h = 0; zero_start && h < MMA_TILES; h++)
      zero_start = !pair->frag[h] || (start[h] && operand_is_zero(pb, &start[h]->ops[3]));
   if (zero_start) {
      /* Every chain of the pair starts from a constant zero accumulator: no need to
       * stage registers through shared memory. */
      nir_deref_instr *cm = nir_build_deref_var(b, pair->cmat);
      nir_cmat_construct(b, &cm->def, nir_imm_intN_t(b, 0, pair->acc_f16 ? 16 : 32));
      nir_store_var(b, pair->in_matrix, nir_imm_true(b), 0x1);
      pair->known = MMA_IN_MATRIX;
      return true;
   }
   nir_def *base = mma_stage_base(pb);
   for (unsigned h = 0; h < MMA_TILES; h++) {
      struct mma_frag *frag = pair->frag[h];
      if (!frag) {
         stage_c_tile(pb, base, pair->acc_f16, NULL, h);
         continue;
      }
      const struct ptx_operand *src = start[h] ? &start[h]->ops[3] : frag->op;
      unsigned first = start[h] ? 0 : frag->first;
      nir_def *c[MMA_FRAG_MAX_REGS];
      for (unsigned i = 0; i < frag->count; i++) {
         c[i] = ptx_load_operand(pb, &src->vec.elems[first + i], PTX_TYPE_B32);
         if (!c[i])
            return false;
      }
      stage_c_regs(pb, base, pair, c, h);
   }
   nir_deref_instr *cm = nir_build_deref_var(b, pair->cmat);
   acc_load_tile(pb, cm, base, pair->acc_f16);
   nir_store_var(b, pair->in_matrix, nir_imm_true(b), 0x1);
   if (after)
      branch_end(pb, after);
   pair->known = MMA_IN_MATRIX;
   return true;
}

static void
collect_pairs(struct ptx_builder *pb, const struct ptx_operand *op, bool *marks)
{
   switch (op->kind) {
   case PTX_OPERAND_REG: {
      struct mma_frag *frag = frag_for_reg(pb, op);
      if (frag && frag->eligible)
         marks[frag->pair] = true;
      break;
   }
   case PTX_OPERAND_VEC:
      for (unsigned i = 0; i < op->vec.num; i++)
         collect_pairs(pb, &op->vec.elems[i], marks);
      break;
   case PTX_OPERAND_ADDR: {
      if (op->addr.base_reg) {
         struct ptx_operand reg = ptx_addr_base_reg(op);
         collect_pairs(pb, &reg, marks);
      }
      for (unsigned i = 0; i < op->addr.num_coords; i++)
         collect_pairs(pb, &op->addr.coords[i], marks);
      break;
   }
   default:
      break;
   }
}

static bool
may_touch_shared(const struct ptx_instr *instr)
{
   static const char *const opcodes[] = {"bar", "barrier", "membar", "fence", "cp", "wmma", "call", "ret", "exit", "trap"};
   for (unsigned i = 0; i < ARRAY_SIZE(opcodes); i++)
      if (strcmp(instr->opcode, opcodes[i]) == 0)
         return true;
   if (strcmp(instr->opcode, "st") == 0 || strcmp(instr->opcode, "atom") == 0 || strcmp(instr->opcode, "red") == 0)
      return !ptx_instr_has_mod(instr, ".global") && !ptx_instr_has_mod(instr, ".local") &&
             !ptx_instr_has_mod(instr, ".param");
   return false;
}

void
ptx_mma_before_instr(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   struct ptx_mma_state *mma = pb->mma;
   if (!mma)
      return;
   if (mma->shared_epoch && may_touch_shared(instr))
      nir_store_var(&pb->b, mma->shared_epoch, nir_iadd_imm(&pb->b, nir_load_var(&pb->b, mma->shared_epoch), 1), 0x1);
   if (!mma->num_pairs || instr == mma->skip)
      return;
   struct mma_pair *pair;
   unsigned tiles;
   bool resident = resident_lookup(pb, instr, &pair, &tiles);
   bool start = resident && link_start(pb, instr);
   memset(mma->marks, 0, mma->num_pairs * sizeof(*mma->marks));
   for (unsigned i = 0; i < instr->num_ops; i++) {
      if (resident && !start && (i == 0 || i == 3))
         continue;
      collect_pairs(pb, &instr->ops[i], mma->marks);
   }
   for (unsigned i = 0; i < mma->num_pairs; i++)
      if (mma->marks[i])
         materialize(pb, &mma->pairs[i]);
}

static unsigned
other_tiles(unsigned tiles)
{
   return tiles ^ ((1u << MMA_TILES) - 1);
}

static unsigned
single_tile(unsigned tiles)
{
   return tiles == 2 ? 1 : 0;
}

static const struct ptx_instr *
fusable_next(struct ptx_builder *pb, const struct ptx_instr *instr, struct mma_pair *pair, unsigned tiles)
{
   unsigned idx;
   if (tiles == 3 || !pair->frag[1] || !instr_index(pb, instr, &idx) || idx + 1 >= pb->entry->num_items)
      return NULL;
   const struct ptx_block_item *item = &pb->entry->items[idx + 1];
   if (item->is_label || item->instr.guard || !same_mma_form(instr, &item->instr) ||
       !operands_equal(&instr->ops[1], &item->instr.ops[1]))
      return NULL;
   struct mma_pair *next_pair;
   unsigned next_tiles;
   if (!resident_lookup(pb, &item->instr, &next_pair, &next_tiles) || next_pair != pair ||
       next_tiles != other_tiles(tiles))
      return NULL;
   if (link_start(pb, instr) != link_start(pb, &item->instr) ||
       (link_start(pb, &item->instr) && operand_touches_resident(pb, &item->instr.ops[3])))
      return NULL;
   return &item->instr;
}

static void
ldm_record_addr(struct ptx_builder *pb, const struct ptx_operand *reg, nir_def *addr)
{
   struct ldm_reg *e = ldm_lookup(pb, reg, false);
   if (e && e->valid) {
      nir_store_var(&pb->b, e->addr, addr, 0x1);
      nir_store_var(&pb->b, e->epoch, nir_load_var(&pb->b, pb->mma->shared_epoch), 0x1);
   }
}

static bool
ldm_rows_intact(struct ptx_builder *pb, const struct ldm_reg *e, unsigned use_idx)
{
   if (!e->producer || e->producer_idx >= use_idx)
      return false;
   const struct ptx_block_item *items = pb->entry->items;
   for (unsigned i = e->producer_idx + 1; i < use_idx; i++)
      if (items[i].is_label || may_touch_shared(&items[i].instr))
         return false;
   return true;
}

/* regs[t][r]: PTX fragment registers, r = rowhalf + 2 * kblock for A and r = kblock for B
 * (tile t); NULL entries read as zero. Returns the condition under which the ldmatrix rows
 * can be reloaded, or NULL if they cannot; all_static is set when the rows are known intact. */
static nir_def *
ldm_fusable(struct ptx_builder *pb, const struct ptx_instr *use, const struct ptx_operand *regs[MMA_TILES][MMA_FRAG_MAX_REGS],
            struct ldm_reg *e[MMA_TILES][MMA_FRAG_MAX_REGS], bool *all_static)
{
   nir_builder *b = &pb->b;
   unsigned use_idx;
   if (!instr_index(pb, use, &use_idx))
      return NULL;
   *all_static = true;
   for (unsigned t = 0; t < MMA_TILES; t++)
      for (unsigned r = 0; r < MMA_FRAG_MAX_REGS; r++) {
         e[t][r] = NULL;
         if (!regs[t][r])
            continue;
         e[t][r] = ldm_lookup(pb, regs[t][r], false);
         if (!e[t][r] || !e[t][r]->valid)
            return NULL;
         if (!ldm_rows_intact(pb, e[t][r], use_idx))
            *all_static = false;
      }
   if (*all_static)
      return nir_imm_true(b);
   nir_def *now = nir_load_var(b, pb->mma->shared_epoch);
   nir_def *cond = NULL;
   for (unsigned t = 0; t < MMA_TILES; t++)
      for (unsigned r = 0; r < MMA_FRAG_MAX_REGS; r++) {
         if (!e[t][r])
            continue;
         nir_def *same = nir_ieq(b, nir_load_var(b, e[t][r]->epoch), now);
         cond = cond ? nir_iand(b, cond, same) : same;
      }
   return cond;
}

static bool
ldm_same_producer(struct ldm_reg *e[MMA_TILES][MMA_FRAG_MAX_REGS])
{
   const struct ptx_instr *producer = NULL;
   for (unsigned t = 0; t < MMA_TILES; t++)
      for (unsigned r = 0; r < MMA_FRAG_MAX_REGS; r++) {
         if (!e[t][r])
            continue;
         if (producer && e[t][r]->producer != producer)
            return false;
         producer = e[t][r]->producer;
      }
   return true;
}

static void
fused_ldm_build(struct ptx_builder *pb, struct ldm_reg *e[MMA_TILES][MMA_FRAG_MAX_REGS], bool is_b,
                nir_deref_instr *cm)
{
   nir_builder *b = &pb->b;
   const unsigned elems = cmat_ab_lane_elems(pb);

   nir_def *lane = ptx_warp_lane(pb);
   nir_def *line = nir_iand_imm(b, lane, 15);
   nir_def *line_hi = nir_ige_imm(b, line, 8);
   nir_def *line_lo8 = nir_iand_imm(b, lane, 7);
   nir_cmat_construct(b, &cm->def, nir_imm_intN_t(b, 0, 16));
   const bool same_producer = ldm_same_producer(e);

   for (unsigned kb = 0; kb < elems / 8; kb++) {
      nir_def *kblock = elems == 8 ? nir_ushr_imm(b, lane, 4) : nir_imm_int(b, kb);
      nir_def *kblock_hi = nir_ine_imm(b, kblock, 0);
      nir_def *addr[2], *mat[2], *present[2];
      bool identity = true;
      for (unsigned kh = 0; kh < 2; kh++) {
         nir_def *a[2], *m[2], *p[2];
         for (unsigned lh = 0; lh < 2; lh++) {
            struct ldm_reg *reg = is_b ? e[lh][kh] : e[0][lh + 2 * kh];
            if (reg) {
               a[lh] = nir_load_var(b, reg->addr);
               m[lh] = nir_imm_int(b, reg->matrix);
               p[lh] = nir_imm_true(b);
               if (reg->matrix != lh + 2 * kh)
                  identity = false;
            } else {
               a[lh] = nir_imm_int(b, 0);
               m[lh] = nir_imm_int(b, 0);
               p[lh] = nir_imm_false(b);
            }
         }
         addr[kh] = nir_bcsel(b, line_hi, a[1], a[0]);
         mat[kh] = nir_bcsel(b, line_hi, m[1], m[0]);
         present[kh] = nir_bcsel(b, line_hi, p[1], p[0]);
      }
      nir_def *row_addr = nir_bcsel(b, kblock_hi, addr[1], addr[0]);
      nir_def *matrix = nir_bcsel(b, kblock_hi, mat[1], mat[0]);
      nir_def *have = nir_bcsel(b, kblock_hi, present[1], present[0]);
      if (!identity) {
         nir_def *src_lane = nir_iadd(b, nir_imul_imm(b, matrix, 8), line_lo8);
         src_lane = nir_iadd(b, src_lane, ptx_warp_base(pb));
         if (same_producer) {
            row_addr = nir_shuffle(b, row_addr, src_lane);
         } else {
            nir_def *sel = NULL;
            for (unsigned kh = 0; kh < 2; kh++)
               for (unsigned lh = 0; lh < 2; lh++) {
                  struct ldm_reg *reg = is_b ? e[lh][kh] : e[0][lh + 2 * kh];
                  if (!reg)
                     continue;
                  nir_def *v = nir_shuffle(b, nir_load_var(b, reg->addr), src_lane);
                  nir_def *is_this = nir_iand(b, nir_ieq_imm(b, kblock, kh), lh ? line_hi : nir_inot(b, line_hi));
                  sel = sel ? nir_bcsel(b, is_this, v, sel) : v;
               }
            row_addr = sel;
         }
      }
      nir_def *data = nir_load_shared(b, 4, 32, row_addr, .align_mul = 16);
      for (unsigned i = 0; i < 8; i++) {
         nir_def *val = half_of(b, nir_channel(b, data, i / 2), i & 1);
         val = nir_bcsel(b, have, val, nir_imm_intN_t(b, 0, 16));
         nir_cmat_insert(b, &cm->def, val, &cm->def, nir_imm_int(b, kb * 8 + i));
      }
   }
}

struct ab_source {
   nir_def *cond;
   bool is_static;
   struct ldm_reg *e[MMA_TILES][MMA_FRAG_MAX_REGS];
};

static void
fragment_regs(const struct ptx_operand *op, unsigned first, unsigned count, const struct ptx_operand *out[MMA_FRAG_MAX_REGS])
{
   for (unsigned r = 0; r < MMA_FRAG_MAX_REGS; r++)
      out[r] = r < count && op && op->kind == PTX_OPERAND_VEC && first + r < op->vec.num ? &op->vec.elems[first + r] : NULL;
}

/* Builds the A (or both B tiles) of a unit into cm, from ldmatrix rows under src->cond and
 * from the fragment registers otherwise. */
static void
build_ab_operand(struct ptx_builder *pb, nir_def *base, unsigned slot, const struct mma_unit *u,
                 const struct ab_types *types, bool is_b, struct ab_source *src, nir_def **a,
                 nir_def **tile[MMA_TILES], nir_deref_instr *cm[2])
{
   const struct mma_form *f = &u->f;
   if (src->cond)
      cm[0] = cmat_ab_temp(pb, types->base, is_b);
   nir_block *else_block = NULL, *after = NULL;
   if (src->cond && !src->is_static)
      after = branch_begin_else(pb, src->cond, &else_block);
   if (src->cond)
      fused_ldm_build(pb, src->e, is_b, cm[0]);
   if (after) {
      nir_goto(&pb->b, after);
      set_cursor(pb, else_block);
   }
   if (!src->cond || !src->is_static) {
      nir_deref_instr *tmp[2];
      nir_deref_instr **dst = src->cond ? tmp : cm;
      if (ab_direct(pb, f)) {
         if (is_b) {
            nir_def *lo[2] = {tile[0] ? tile[0][0] : NULL, tile[0] ? tile[0][1] : NULL};
            nir_def *hi[2] = {tile[1] ? tile[1][0] : NULL, tile[1] ? tile[1][1] : NULL};
            direct_ab_fp8(pb, lo, hi, true, types->base, dst);
         } else {
            nir_def *lo[2] = {a[0], a[2]}, *hi[2] = {a[1], a[3]};
            direct_ab_fp8(pb, lo, hi, false, types->base, dst);
         }
      } else if (is_b) {
         for (unsigned t = 0; t < MMA_TILES; t++)
            stage_b(pb, base, slot, f, tile[t], t);
         load_ab(pb, base, slot, types, f->k_halves, NULL, dst);
      } else {
         stage_a(pb, base, slot, f, a);
         load_ab(pb, base, slot, types, f->k_halves, dst, NULL);
      }
      if (src->cond)
         nir_cmat_copy(&pb->b, &cm[0]->def, &tmp[0]->def);
   }
   if (after)
      branch_end(pb, after);
}

static bool
stage_unit(struct ptx_builder *pb, nir_def *base, unsigned slot, struct mma_unit *u, const struct mma_unit *prev)
{
   const struct ptx_instr *instr = u->instr;
   const struct mma_form *f = &u->f;
   const bool is_wmma = strcmp(instr->opcode, "wmma") == 0;
   const bool share_a = prev && same_mma_form(prev->instr, instr) && operands_equal(&prev->instr->ops[1], &instr->ops[1]);
   nir_def *a[MMA_WMMA_REGS], *bf[MMA_WMMA_REGS], *bf2[MMA_FRAG_MAX_REGS];
   if ((!share_a && !load_fragment(pb, instr, &instr->ops[1], is_wmma ? MMA_WMMA_REGS : f->a_regs, a)) ||
       !load_fragment(pb, instr, &instr->ops[2], is_wmma ? MMA_WMMA_REGS : f->b_regs, bf))
      return false;
   struct mma_pair *pair;
   unsigned tiles;
   if (!resident_lookup(pb, instr, &pair, &tiles))
      return ptx_fail(pb, instr, "accumulator residency lost");
   nir_def **tile[MMA_TILES] = {NULL, NULL};
   if (is_wmma) {
      tile[0] = &bf[0];
      tile[1] = &bf[2];
   } else {
      unsigned h = single_tile(tiles);
      tile[h] = bf;
      if (u->second) {
         if (!load_fragment(pb, u->second, &u->second->ops[2], f->b_regs, bf2))
            return false;
         tile[1 - h] = bf2;
      }
   }
   struct ab_types types;
   if (!ab_operand_types(pb, instr, f, &types))
      return false;
   struct ab_source src_a = {NULL}, src_b = {NULL};
   if (!f->fp8 && pb->mma->ldm_regs) {
      const struct ptx_operand *regs[MMA_TILES][MMA_FRAG_MAX_REGS] = {{NULL}};
      if (!share_a) {
         fragment_regs(&instr->ops[1], 0, f->a_regs, regs[0]);
         src_a.cond = ldm_fusable(pb, instr, regs, src_a.e, &src_a.is_static);
      }
      if (is_wmma) {
         fragment_regs(&instr->ops[2], 0, 2, regs[0]);
         fragment_regs(&instr->ops[2], 2, 2, regs[1]);
      } else {
         unsigned h = single_tile(tiles);
         fragment_regs(&instr->ops[2], 0, f->b_regs, regs[h]);
         fragment_regs(u->second ? &u->second->ops[2] : NULL, 0, f->b_regs, regs[1 - h]);
      }
      src_b.cond = ldm_fusable(pb, instr, regs, src_b.e, &src_b.is_static);
   }
   if (!share_a)
      build_ab_operand(pb, base, slot, u, &types, false, &src_a, a, tile, u->cm_a);
   build_ab_operand(pb, base, slot, u, &types, true, &src_b, a, tile, u->cm_b);
   if (share_a)
      for (unsigned h = 0; h < 2; h++)
         u->cm_a[h] = prev->cm_a[h];
   return true;
}

/* Collects the straight-line run of resident mma instructions starting at instr, so that
 * their operands can share one staging pass. */
static bool
mma_run_start(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   struct ptx_mma_state *mma = pb->mma;
   unsigned idx = 0;
   bool indexed = instr_index(pb, instr, &idx);
   unsigned count = 0;
   const struct ptx_block_item *items = pb->entry->items;
   unsigned i = idx;
   while (count < mma->run_max) {
      const struct ptx_instr *cur = count == 0 ? instr : &items[i].instr;
      if (count > 0 && (!indexed || i >= pb->entry->num_items || items[i].is_label || cur->guard))
         break;
      struct mma_unit *u = &mma->run.units[count];
      bool is_wmma;
      if (!mma_candidate_form(pb, cur, &u->f, &is_wmma))
         break;
      struct mma_pair *pair;
      unsigned tiles;
      if (!resident_lookup(pb, cur, &pair, &tiles))
         break;
      if (count > 0 && (operand_touches_resident(pb, &cur->ops[1]) || operand_touches_resident(pb, &cur->ops[2])))
         break;
      u->instr = cur;
      u->second = fusable_next(pb, cur, pair, tiles);
      u->pair = pair - mma->pairs;
      if (u->second && operand_touches_resident(pb, &u->second->ops[2]))
         u->second = NULL;
      count++;
      i += u->second ? 2 : 1;
      if (!indexed)
         break;
   }
   if (!count)
      return ptx_fail(pb, instr, "cannot stage the matrix multiply");

   for (unsigned r = 0; r < count; r++)
      mma->run.units[r].staged = false;
   if (mma->stage_slots) {
      nir_def *base = mma_stage_base(pb);
      for (unsigned r = 0; r < count; r++) {
         if (!stage_unit(pb, base, r, &mma->run.units[r], r ? &mma->run.units[r - 1] : NULL))
            return false;
         mma->run.units[r].staged = true;
      }
   }
   mma->run.count = count;
   mma->run.next = 0;
   return true;
}

static bool
mma_resident(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   struct ptx_mma_state *mma = pb->mma;
   if (!mma->run.count || mma->run.next >= mma->run.count || mma->run.units[mma->run.next].instr != instr) {
      mma->run.count = 0;
      if (!mma_run_start(pb, instr))
         return false;
   }
   unsigned slot = mma->run.next;
   struct mma_unit *u = &mma->run.units[mma->run.next++];
   if (!u->staged) {
      struct mma_unit *prev = slot ? &mma->run.units[slot - 1] : NULL;
      if (!stage_unit(pb, mma_stage_base(pb), slot, u, prev && prev->staged ? prev : NULL))
         return false;
      u->staged = true;
   }
   if (mma->run.next == mma->run.count)
      mma->run.count = 0;
   struct mma_pair *pair = &mma->pairs[u->pair];
   mma->skip = u->second;

   unsigned tiles;
   struct mma_pair *found;
   if (!resident_lookup(pb, instr, &found, &tiles) || found != pair)
      return ptx_fail(pb, instr, "accumulator residency lost");
   unsigned tile0 = single_tile(tiles);
   const struct ptx_instr *start[MMA_TILES] = {NULL, NULL};
   if (link_start(pb, instr))
      start[tile0] = instr;
   if (u->second && link_start(pb, u->second))
      start[1 - tile0] = u->second;
   if (!ensure_matrix(pb, pair, start))
      return false;
   nir_deref_instr *cm = nir_build_deref_var(b, pair->cmat);
   for (unsigned h = 0; h < u->f.k_halves; h++)
      nir_cmat_muladd(b, &cm->def, &u->cm_a[h]->def, &u->cm_b[h]->def, &cm->def);
   link_advance(pb, instr);
   if (u->second)
      link_advance(pb, u->second);
   return !pb->failed;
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

   struct mma_pair *pair;
   unsigned tiles;
   if (resident_lookup(pb, instr, &pair, &tiles))
      return mma_resident(pb, instr);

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

   struct mma_pair *pair;
   unsigned tiles;
   if (resident_lookup(pb, instr, &pair, &tiles))
      return mma_resident(pb, instr);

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
      if (!trans && pb->mma)
         ldm_record_addr(pb, reg, addr);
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
