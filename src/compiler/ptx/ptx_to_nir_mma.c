/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include "ptx_private.h"

#define MMA_TILES 2
#define MMA_FRAG_MAX_REGS 4
#define MMA_WMMA_REGS 8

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

bool
ptx_emit_mma(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   unsigned k = find_shape_k(instr);
   if (!k)
      return ptx_fail(pb, instr, "unsupported mma shape");
   if (!ptx_instr_has_mod(instr, ".row") || !ptx_instr_has_mod(instr, ".col"))
      return ptx_fail(pb, instr, "unsupported mma layout");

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
