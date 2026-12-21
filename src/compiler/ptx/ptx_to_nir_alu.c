/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <math.h>
#include <string.h>

#include "ptx_private.h"

static bool
has_directed_rounding(const struct ptx_instr *instr)
{
   return ptx_instr_has_mod(instr, ".rz") || ptx_instr_has_mod(instr, ".rm") || ptx_instr_has_mod(instr, ".rp");
}

static bool
packed_fp16(struct ptx_builder *pb)
{
   return pb->opts->hw_features & PTX_HW_PACKED_FP16;
}

static nir_def *
unpack_f16x2(struct ptx_builder *pb, nir_def *v)
{
   nir_def *halves = nir_unpack_32_2x16(&pb->b, v);
   return packed_fp16(pb) ? halves : nir_f2f32(&pb->b, halves);
}

static nir_def *
pack_f16x2(struct ptx_builder *pb, nir_def *v)
{
   if (v->bit_size == 32)
      v = nir_f2f16_rtne(&pb->b, v);
   return nir_pack_32_2x16(&pb->b, v);
}

static bool
load_srcs(struct ptx_builder *pb, const struct ptx_instr *instr, unsigned first, unsigned count, enum ptx_type type,
          nir_def **out)
{
   if (type == PTX_TYPE_NONE)
      return ptx_fail(pb, instr, "missing type");
   if (instr->num_ops < first + count)
      return ptx_fail(pb, instr, "expected %u operands", first + count);
   for (unsigned i = 0; i < count; i++) {
      out[i] = ptx_load_operand(pb, &instr->ops[first + i], type);
      if (!out[i])
         return false;
      if (type == PTX_TYPE_F16X2)
         out[i] = unpack_f16x2(pb, out[i]);
   }
   return true;
}

static nir_def *
finish_float(struct ptx_builder *pb, const struct ptx_instr *instr, nir_def *val)
{
   if (ptx_instr_has_mod(instr, ".sat"))
      val = nir_fsat(&pb->b, val);
   return val;
}

static nir_def *
apply_relu(struct ptx_builder *pb, nir_def *val)
{
   nir_builder *b = &pb->b;
   nir_def *zero = nir_imm_zero(b, val->num_components, val->bit_size);
   return nir_bcsel(b, nir_fneu(b, val, val), val, nir_fmax(b, val, zero));
}

static bool
store(struct ptx_builder *pb, const struct ptx_instr *instr, nir_def *val)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (ptx_instr_has_mod(instr, ".relu") && strcmp(instr->opcode, "cvt") != 0 &&
       (type == PTX_TYPE_F16X2 || ptx_type_is_float(type)) && val->bit_size >= 16)
      val = apply_relu(pb, val);
   if (type == PTX_TYPE_F16X2 && val->num_components == 2)
      val = pack_f16x2(pb, val);
   ptx_store_reg(pb, &instr->ops[0], val);
   return !pb->failed;
}

static bool
prmt_selector_is_plain(const struct ptx_operand *op)
{
   if (op->kind != PTX_OPERAND_IMM)
      return false;
   for (unsigned i = 0; i < 4; i++)
      if ((op->imm.bits >> (i * 4)) & 0x8)
         return false;
   return true;
}

static bool
emit_prmt(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   static const char *modes[] = {".f4e", ".b4e", ".rc8", ".ecl", ".ecr", ".rc16"};
   for (unsigned i = 0; i < ARRAY_SIZE(modes); i++)
      if (ptx_instr_has_mod(instr, modes[i]))
         return ptx_fail(pb, instr, "unsupported prmt mode");
   nir_def *src[3];
   if (!load_srcs(pb, instr, 1, 3, PTX_TYPE_B32, src))
      return false;

   if (pb->opts->byte_perm && prmt_selector_is_plain(&instr->ops[3])) {
      uint32_t sel = 0;
      for (unsigned i = 0; i < 4; i++)
         sel |= ((instr->ops[3].imm.bits >> (i * 4)) & 0x7) << (i * 8);
      return store(pb, instr, pb->opts->byte_perm(b, src[1], src[0], nir_imm_int(b, sel)));
   }

   nir_def *pair = nir_pack_64_2x32_split(b, src[0], src[1]);
   nir_def *result = nir_imm_int(b, 0);
   for (unsigned i = 0; i < 4; i++) {
      nir_def *nibble = nir_iand_imm(b, nir_ushr_imm(b, src[2], i * 4), 0xf);
      nir_def *shift = nir_imul_imm(b, nir_iand_imm(b, nibble, 7), 8);
      nir_def *byte = nir_iand_imm(b, nir_u2u32(b, nir_ushr(b, pair, shift)), 0xff);
      nir_def *sign = nir_bcsel(b, nir_test_mask(b, byte, 0x80), nir_imm_int(b, 0xff), nir_imm_int(b, 0));
      nir_def *sel = nir_bcsel(b, nir_test_mask(b, nibble, 8), sign, byte);
      result = nir_ior(b, result, nir_ishl_imm(b, sel, i * 8));
   }
   return store(pb, instr, result);
}

static nir_def *
extract_lane(nir_builder *b, nir_def *v, unsigned idx, unsigned bits, bool is_signed)
{
   nir_def *shifted = nir_ushr_imm(b, v, idx * bits);
   nir_def *narrow = nir_u2uN(b, shifted, bits);
   return is_signed ? nir_i2i32(b, narrow) : nir_u2u32(b, narrow);
}

static bool
emit_dp(struct ptx_builder *pb, const struct ptx_instr *instr, bool four)
{
   nir_builder *b = &pb->b;
   enum ptx_type atype = ptx_instr_type(instr, 0);
   enum ptx_type btype = ptx_instr_type(instr, 1);
   if ((atype != PTX_TYPE_U32 && atype != PTX_TYPE_S32) || (btype != PTX_TYPE_U32 && btype != PTX_TYPE_S32))
      return ptx_fail(pb, instr, "expected .u32/.s32 types");
   bool a_signed = atype == PTX_TYPE_S32, b_signed = btype == PTX_TYPE_S32;
   nir_def *src[3];
   if (!load_srcs(pb, instr, 1, 3, PTX_TYPE_B32, src))
      return false;

   unsigned n = four ? 4 : 2;
   unsigned a_bits = four ? 8 : 16;
   unsigned b_first = (!four && ptx_instr_has_mod(instr, ".hi")) ? 2 : 0;

   if (pb->opts->hw_features & (four ? PTX_HW_DOT4_8BIT : PTX_HW_DOT2_16BIT)) {
      if (four && !a_signed && !b_signed)
         return store(pb, instr, nir_udot_4x8_uadd(b, src[0], src[1], src[2]));
      if (four && a_signed && b_signed)
         return store(pb, instr, nir_sdot_4x8_iadd(b, src[0], src[1], src[2]));
      if (four && a_signed && !b_signed)
         return store(pb, instr, nir_sudot_4x8_iadd(b, src[0], src[1], src[2]));
      if (!four && a_signed == b_signed) {
         nir_def *b0 = extract_lane(b, src[1], b_first, 8, b_signed);
         nir_def *b1 = extract_lane(b, src[1], b_first + 1, 8, b_signed);
         nir_def *packed = nir_pack_32_2x16_split(b, nir_u2u16(b, b0), nir_u2u16(b, b1));
         return store(pb, instr, a_signed ? nir_sdot_2x16_iadd(b, src[0], packed, src[2])
                                          : nir_udot_2x16_uadd(b, src[0], packed, src[2]));
      }
   }

   nir_def *sum = src[2];
   for (unsigned i = 0; i < n; i++) {
      nir_def *av = extract_lane(b, src[0], i, a_bits, a_signed);
      nir_def *bv = extract_lane(b, src[1], b_first + i, 8, b_signed);
      sum = nir_iadd(b, sum, nir_imul(b, av, bv));
   }
   return store(pb, instr, sum);
}

static bool
emit_dp2a(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_dp(pb, instr, false);
}

static bool
emit_dp4a(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_dp(pb, instr, true);
}

static bool
emit_bfe(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[3];
   if (!load_srcs(pb, instr, 1, 3, type, src))
      return false;
   nir_def *off = nir_u2u32(&pb->b, src[1]);
   nir_def *len = nir_u2u32(&pb->b, src[2]);
   nir_def *r = ptx_type_is_signed(type) ? nir_ibfe(&pb->b, src[0], off, len) : nir_ubfe(&pb->b, src[0], off, len);
   return store(pb, instr, r);
}

static bool
emit_bfi(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[4];
   if (!load_srcs(pb, instr, 1, 4, type, src))
      return false;
   nir_def *off = nir_u2u32(&pb->b, src[2]);
   nir_def *len = nir_u2u32(&pb->b, src[3]);
   return store(pb, instr, nir_bitfield_insert(&pb->b, src[1], src[0], off, len));
}

static nir_def *
exact_alu1(struct ptx_builder *pb, nir_op op, nir_def *a)
{
   nir_fp_math_control saved = pb->b.fp_math_ctrl;
   pb->b.fp_math_ctrl = nir_fp_no_fast_math;
   nir_def *r = nir_build_alu1(&pb->b, op, a);
   pb->b.fp_math_ctrl = saved;
   return r;
}

static nir_def *
exact_alu2(struct ptx_builder *pb, nir_op op, nir_def *a, nir_def *c)
{
   nir_fp_math_control saved = pb->b.fp_math_ctrl;
   pb->b.fp_math_ctrl = nir_fp_no_fast_math;
   nir_def *r = nir_build_alu2(&pb->b, op, a, c);
   pb->b.fp_math_ctrl = saved;
   return r;
}

static nir_def *
apply_directed_rounding(struct ptx_builder *pb, const struct ptx_instr *instr, nir_def *s, nir_def *err)
{
   nir_builder *b = &pb->b;
   unsigned bits = s->bit_size;
   nir_def *zero = nir_imm_zero(b, 1, bits);
   nir_def *err_pos = nir_flt(b, zero, err);
   nir_def *err_neg = nir_flt(b, err, zero);
   nir_def *s_pos = nir_flt(b, zero, s);
   nir_def *s_neg = nir_flt(b, s, zero);
   nir_def *s_zero = nir_feq(b, s, zero);
   nir_def *toward_zero = nir_iadd_imm(b, s, -1);
   nir_def *away_from_zero = nir_iadd_imm(b, s, 1);
   nir_def *min_pos = nir_imm_intN_t(b, 1, bits);
   nir_def *min_neg = nir_imm_intN_t(b, (1ull << (bits - 1)) | 1, bits);

   if (ptx_instr_has_mod(instr, ".rz")) {
      nir_def *fix = nir_ior(b, nir_iand(b, err_pos, s_neg), nir_iand(b, err_neg, s_pos));
      return nir_bcsel(b, fix, toward_zero, s);
   }
   if (ptx_instr_has_mod(instr, ".rm")) {
      nir_def *fixed = nir_bcsel(b, s_pos, toward_zero, nir_bcsel(b, s_zero, min_neg, away_from_zero));
      return nir_bcsel(b, err_neg, fixed, s);
   }
   nir_def *fixed = nir_bcsel(b, s_neg, toward_zero, nir_bcsel(b, s_zero, min_pos, away_from_zero));
   return nir_bcsel(b, err_pos, fixed, s);
}

static nir_def *
directed_float_binop(struct ptx_builder *pb, const struct ptx_instr *instr, nir_op fop, nir_def *a, nir_def *c)
{
   nir_builder *b = &pb->b;
   nir_fp_math_control saved = b->fp_math_ctrl;
   b->fp_math_ctrl = nir_fp_no_fast_math;

   nir_def *s, *err;
   if (fop == nir_op_fmul) {
      s = nir_fmul(b, a, c);
      err = nir_ffma(b, a, c, nir_fneg(b, s));
   } else {
      if (fop == nir_op_fsub)
         c = nir_fneg(b, c);
      s = nir_fadd(b, a, c);
      nir_def *bb = nir_fsub(b, s, a);
      err = nir_fadd(b, nir_fsub(b, a, nir_fsub(b, s, bb)), nir_fsub(b, c, bb));
   }
   nir_def *r = apply_directed_rounding(pb, instr, s, err);
   b->fp_math_ctrl = saved;
   return r;
}

static bool
emit_binop(struct ptx_builder *pb, const struct ptx_instr *instr, nir_op fop, nir_op sop, nir_op uop)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   bool directed = ptx_type_is_float(type) && has_directed_rounding(instr);
   if (directed && fop != nir_op_fadd && fop != nir_op_fsub && fop != nir_op_fmul)
      return ptx_fail(pb, instr, "unsupported rounding mode");

   nir_def *src[2];
   if (!load_srcs(pb, instr, 1, 2, type, src))
      return false;

   nir_def *r;
   if (directed)
      r = finish_float(pb, instr, directed_float_binop(pb, instr, fop, src[0], src[1]));
   else if (ptx_type_is_float(type))
      r = finish_float(pb, instr, nir_build_alu2(&pb->b, fop, src[0], src[1]));
   else
      r = nir_build_alu2(&pb->b, ptx_type_is_signed(type) ? sop : uop, src[0], src[1]);
   return store(pb, instr, r);
}

static bool
emit_unop(struct ptx_builder *pb, const struct ptx_instr *instr, nir_op fop, nir_op iop)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[1];
   if (!load_srcs(pb, instr, 1, 1, type, src))
      return false;
   nir_def *r = nir_build_alu1(&pb->b, ptx_type_is_float(type) ? fop : iop, src[0]);
   if (ptx_type_is_float(type))
      r = finish_float(pb, instr, r);
   return store(pb, instr, r);
}

static bool
emit_add(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (!ptx_type_is_float(type) && ptx_instr_has_mod(instr, ".sat"))
      return emit_binop(pb, instr, nir_op_fadd, nir_op_iadd_sat, nir_op_uadd_sat);
   return emit_binop(pb, instr, nir_op_fadd, nir_op_iadd, nir_op_iadd);
}

static bool
emit_sub(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (!ptx_type_is_float(type) && ptx_instr_has_mod(instr, ".sat"))
      return emit_binop(pb, instr, nir_op_fsub, nir_op_isub_sat, nir_op_usub_sat);
   return emit_binop(pb, instr, nir_op_fsub, nir_op_isub, nir_op_isub);
}

static bool
emit_min(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_binop(pb, instr, nir_op_fmin, nir_op_imin, nir_op_umin);
}

static bool
emit_max(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_binop(pb, instr, nir_op_fmax, nir_op_imax, nir_op_umax);
}

static bool
emit_neg(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_unop(pb, instr, nir_op_fneg, nir_op_ineg);
}

static bool
emit_abs(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_unop(pb, instr, nir_op_fabs, nir_op_iabs);
}

static nir_def *
widen(nir_builder *b, nir_def *v, enum ptx_type type)
{
   unsigned bits = v->bit_size * 2;
   return ptx_type_is_signed(type) ? nir_i2iN(b, v, bits) : nir_u2uN(b, v, bits);
}

static nir_def *
int_mul(struct ptx_builder *pb, const struct ptx_instr *instr, enum ptx_type type, nir_def *x, nir_def *y)
{
   nir_builder *b = &pb->b;
   if (ptx_instr_has_mod(instr, ".wide"))
      return nir_imul(b, widen(b, x, type), widen(b, y, type));
   if (ptx_instr_has_mod(instr, ".hi"))
      return ptx_type_is_signed(type) ? nir_imul_high(b, x, y) : nir_umul_high(b, x, y);
   return nir_imul(b, x, y);
}

static bool
emit_mul(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (ptx_type_is_float(type))
      return emit_binop(pb, instr, nir_op_fmul, nir_op_imul, nir_op_imul);
   nir_def *src[2];
   if (!load_srcs(pb, instr, 1, 2, type, src))
      return false;
   return store(pb, instr, int_mul(pb, instr, type, src[0], src[1]));
}

static bool
emit_mad(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (ptx_type_is_float(type) && has_directed_rounding(instr))
      return ptx_fail(pb, instr, "unsupported rounding mode");
   nir_def *src[3];
   if (!load_srcs(pb, instr, 1, 3, type, src))
      return false;
   nir_def *r;
   if (ptx_type_is_float(type))
      r = finish_float(pb, instr, nir_ffma(&pb->b, src[0], src[1], src[2]));
   else
      r = nir_iadd(&pb->b, int_mul(pb, instr, type, src[0], src[1]), src[2]);
   return store(pb, instr, r);
}

static bool
emit_fma(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (has_directed_rounding(instr))
      return ptx_fail(pb, instr, "unsupported rounding mode");
   nir_def *src[3];
   if (!load_srcs(pb, instr, 1, 3, type, src))
      return false;
   return store(pb, instr, finish_float(pb, instr, nir_ffma(&pb->b, src[0], src[1], src[2])));
}

static bool
emit_div(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (ptx_type_is_float(type) && has_directed_rounding(instr))
      return ptx_fail(pb, instr, "unsupported rounding mode");
   nir_def *src[2];
   if (!load_srcs(pb, instr, 1, 2, type, src))
      return false;
   nir_def *r;
   if (!ptx_type_is_float(type))
      r = ptx_type_is_signed(type) ? nir_idiv(&pb->b, src[0], src[1]) : nir_udiv(&pb->b, src[0], src[1]);
   else if (ptx_instr_has_mod(instr, ".rn"))
      r = exact_alu2(pb, nir_op_fdiv, src[0], src[1]);
   else
      r = nir_fdiv(&pb->b, src[0], src[1]);
   return store(pb, instr, r);
}

static bool
emit_rem(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_binop(pb, instr, nir_op_fmod, nir_op_irem, nir_op_umod);
}

static bool
emit_float_unary(struct ptx_builder *pb, const struct ptx_instr *instr, nir_op op, bool exact_if_rn)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (has_directed_rounding(instr))
      return ptx_fail(pb, instr, "unsupported rounding mode");
   nir_def *src[1];
   if (!load_srcs(pb, instr, 1, 1, type, src))
      return false;
   nir_def *r = exact_if_rn && ptx_instr_has_mod(instr, ".rn") ? exact_alu1(pb, op, src[0])
                                                                : nir_build_alu1(&pb->b, op, src[0]);
   return store(pb, instr, r);
}

static bool
emit_sqrt(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_float_unary(pb, instr, nir_op_fsqrt, true);
}

static bool
emit_rsqrt(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_float_unary(pb, instr, nir_op_frsq, false);
}

static bool
emit_rcp(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_float_unary(pb, instr, nir_op_frcp, true);
}

static bool
emit_sin(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_float_unary(pb, instr, nir_op_fsin, false);
}

static bool
emit_cos(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_float_unary(pb, instr, nir_op_fcos, false);
}

static bool
emit_lg2(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_float_unary(pb, instr, nir_op_flog2, false);
}

static bool
emit_ex2(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_float_unary(pb, instr, nir_op_fexp2, false);
}

static bool
emit_tanh(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[1];
   if (!load_srcs(pb, instr, 1, 1, type, src))
      return false;
   nir_def *x = src[0]->bit_size == 32 ? src[0] : nir_f2f32(b, src[0]);
   nir_def *e = nir_fexp2(b, nir_fmul_imm(b, nir_fabs(b, x), 2.0 * M_LOG2E));
   nir_def *mag = nir_fsub_imm(b, 1.0, nir_fmul_imm(b, nir_frcp(b, nir_fadd_imm(b, e, 1.0)), 2.0));
   nir_def *r = nir_ior(b, mag, nir_iand_imm(b, x, 0x80000000));
   if (src[0]->bit_size == 16)
      r = nir_f2f16_rtne(b, r);
   return store(pb, instr, r);
}

static bool
emit_copysign(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (type != PTX_TYPE_F32 && type != PTX_TYPE_F64)
      return ptx_fail(pb, instr, "unsupported copysign type");
   nir_def *src[2];
   if (!load_srcs(pb, instr, 1, 2, type, src))
      return false;
   unsigned bits = ptx_type_bits(type);
   nir_def *sign = nir_iand_imm(b, src[0], (uint64_t)1 << (bits - 1));
   nir_def *mag = nir_iand_imm(b, src[1], ((uint64_t)1 << (bits - 1)) - 1);
   return store(pb, instr, nir_ior(b, mag, sign));
}

static bool
emit_logic(struct ptx_builder *pb, const struct ptx_instr *instr, nir_op op)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[2];
   if (!load_srcs(pb, instr, 1, 2, type, src))
      return false;
   return store(pb, instr, nir_build_alu2(&pb->b, op, src[0], src[1]));
}

static bool
emit_and(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_logic(pb, instr, nir_op_iand);
}

static bool
emit_or(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_logic(pb, instr, nir_op_ior);
}

static bool
emit_xor(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_logic(pb, instr, nir_op_ixor);
}

static bool
emit_not(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_unop(pb, instr, nir_op_inot, nir_op_inot);
}

static bool
emit_cnot(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[1];
   if (!load_srcs(pb, instr, 1, 1, type, src))
      return false;
   nir_def *r = nir_b2iN(&pb->b, nir_ieq_imm(&pb->b, src[0], 0), src[0]->bit_size);
   return store(pb, instr, r);
}

static bool
emit_shift(struct ptx_builder *pb, const struct ptx_instr *instr, bool left)
{
   nir_builder *b = &pb->b;
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[2];
   if (!load_srcs(pb, instr, 1, 2, type, src))
      return false;
   nir_def *amount = nir_u2u32(b, src[1]);
   unsigned bits = src[0]->bit_size;
   nir_def *overflow = nir_uge_imm(b, amount, bits);
   nir_def *r, *fill;
   if (left) {
      r = nir_ishl(b, src[0], amount);
      fill = nir_imm_intN_t(b, 0, bits);
   } else if (ptx_type_is_signed(type)) {
      r = nir_ishr(b, src[0], amount);
      fill = nir_ishr_imm(b, src[0], bits - 1);
   } else {
      r = nir_ushr(b, src[0], amount);
      fill = nir_imm_intN_t(b, 0, bits);
   }
   return store(pb, instr, nir_bcsel(b, overflow, fill, r));
}

static bool
emit_shl(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_shift(pb, instr, true);
}

static bool
emit_shr(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_shift(pb, instr, false);
}

static bool
emit_popc(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[1];
   if (!load_srcs(pb, instr, 1, 1, type, src))
      return false;
   return store(pb, instr, nir_bit_count(&pb->b, src[0]));
}

static bool
emit_clz(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[1];
   if (!load_srcs(pb, instr, 1, 1, type, src))
      return false;
   nir_def *r = nir_uclz(b, nir_u2u32(b, src[0]));
   if (src[0]->bit_size == 64) {
      nir_def *hi = nir_unpack_64_2x32_split_y(b, src[0]);
      nir_def *lo = nir_unpack_64_2x32_split_x(b, src[0]);
      nir_def *hi_clz = nir_uclz(b, hi);
      nir_def *lo_clz = nir_iadd_imm(b, nir_uclz(b, lo), 32);
      r = nir_bcsel(b, nir_ieq_imm(b, hi, 0), lo_clz, hi_clz);
   }
   return store(pb, instr, r);
}

static bool
emit_brev(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[1];
   if (!load_srcs(pb, instr, 1, 1, type, src))
      return false;
   if (src[0]->bit_size != 32)
      return ptx_fail(pb, instr, "only 32-bit brev is supported");
   return store(pb, instr, nir_bitfield_reverse(&pb->b, src[0]));
}

struct cmp_op {
   const char *name;
   nir_op fop, sop, uop;
   bool swap, unordered, is_num, is_nan;
};

static const struct cmp_op cmp_table[] = {
   {".eq", nir_op_feq, nir_op_ieq, nir_op_ieq},
   {".ne", nir_op_fneo, nir_op_ine, nir_op_ine},
   {".lt", nir_op_flt, nir_op_ilt, nir_op_ult},
   {".le", nir_op_fge, nir_op_ige, nir_op_uge, .swap = true},
   {".gt", nir_op_flt, nir_op_ilt, nir_op_ult, .swap = true},
   {".ge", nir_op_fge, nir_op_ige, nir_op_uge},
   {".lo", nir_op_flt, nir_op_ult, nir_op_ult},
   {".ls", nir_op_fge, nir_op_uge, nir_op_uge, .swap = true},
   {".hi", nir_op_flt, nir_op_ult, nir_op_ult, .swap = true},
   {".hs", nir_op_fge, nir_op_uge, nir_op_uge},
   {".equ", nir_op_feq, nir_op_ieq, nir_op_ieq, .unordered = true},
   {".neu", nir_op_fneu, nir_op_ine, nir_op_ine, .unordered = true},
   {".ltu", nir_op_flt, nir_op_ilt, nir_op_ult, .unordered = true},
   {".leu", nir_op_fge, nir_op_ige, nir_op_uge, .swap = true, .unordered = true},
   {".gtu", nir_op_flt, nir_op_ilt, nir_op_ult, .swap = true, .unordered = true},
   {".geu", nir_op_fge, nir_op_ige, nir_op_uge, .unordered = true},
   {".num", nir_op_feq, nir_op_ieq, nir_op_ieq, .is_num = true},
   {".nan", nir_op_feq, nir_op_ieq, nir_op_ieq, .is_nan = true},
};

static const struct cmp_op *
find_cmp_mod(const struct ptx_instr *instr)
{
   for (unsigned i = 0; i < instr->num_mods; i++)
      for (unsigned j = 0; j < ARRAY_SIZE(cmp_table); j++)
         if (strcmp(instr->mods[i], cmp_table[j].name) == 0)
            return &cmp_table[j];
   return NULL;
}

static nir_def *
emit_cmp(struct ptx_builder *pb, const struct ptx_instr *instr, const struct cmp_op *cmp, enum ptx_type type,
         nir_def *x, nir_def *y)
{
   nir_builder *b = &pb->b;
   bool is_float = ptx_type_is_float(type);
   if (cmp->is_num || cmp->is_nan) {
      if (!is_float) {
         ptx_fail(pb, instr, "%s needs a float type", cmp->name);
         return NULL;
      }
      nir_def *num = nir_iand(b, nir_feq(b, x, x), nir_feq(b, y, y));
      return cmp->is_nan ? nir_inot(b, num) : num;
   }
   nir_op op = is_float ? cmp->fop : ptx_type_is_signed(type) ? cmp->sop : cmp->uop;
   nir_def *r = cmp->swap ? nir_build_alu2(b, op, y, x) : nir_build_alu2(b, op, x, y);
   if (cmp->unordered && is_float)
      r = nir_ior(b, r, nir_funord(b, x, y));
   return r;
}

static bool
emit_setp(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   enum ptx_type type = ptx_instr_type(instr, 0);
   if (type == PTX_TYPE_F16X2)
      return ptx_fail(pb, instr, "unsupported: setp.f16x2");
   const struct cmp_op *cmp = find_cmp_mod(instr);
   if (!cmp)
      return ptx_fail(pb, instr, "missing comparison");

   unsigned num_dsts = 1;
   if (instr->num_ops >= 2 && instr->ops[1].second_dst)
      num_dsts = 2;

   nir_def *src[2];
   if (!load_srcs(pb, instr, num_dsts, 2, type, src))
      return false;

   nir_def *r = emit_cmp(pb, instr, cmp, type, src[0], src[1]);
   if (!r)
      return false;

   nir_op boolop = ptx_instr_has_mod(instr, ".and")   ? nir_op_iand
                   : ptx_instr_has_mod(instr, ".or")  ? nir_op_ior
                   : ptx_instr_has_mod(instr, ".xor") ? nir_op_ixor
                                                      : nir_num_opcodes;
   nir_def *r2 = NULL;
   if (boolop != nir_num_opcodes) {
      if (instr->num_ops != num_dsts + 3)
         return ptx_fail(pb, instr, "expected predicate operand for the boolean operation");
      nir_def *c = ptx_load_operand(pb, &instr->ops[num_dsts + 2], PTX_TYPE_PRED);
      if (!c)
         return false;
      if (num_dsts == 2)
         r2 = nir_build_alu2(b, boolop, nir_inot(b, r), c);
      r = nir_build_alu2(b, boolop, r, c);
   } else if (num_dsts == 2) {
      r2 = nir_inot(b, r);
   }

   ptx_store_reg(pb, &instr->ops[0], r);
   if (num_dsts == 2)
      ptx_store_reg(pb, &instr->ops[1], r2);
   return !pb->failed;
}

static bool
emit_set(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   enum ptx_type dtype = ptx_instr_type(instr, 0);
   enum ptx_type stype = ptx_instr_type(instr, 1);
   if (dtype == PTX_TYPE_NONE || stype == PTX_TYPE_NONE)
      return ptx_fail(pb, instr, "expected two types");
   const struct cmp_op *cmp = find_cmp_mod(instr);
   if (!cmp)
      return ptx_fail(pb, instr, "missing comparison");
   nir_def *src[2];
   if (!load_srcs(pb, instr, 1, 2, stype, src))
      return false;
   if (instr->num_ops != 3)
      return ptx_fail(pb, instr, "unsupported set form");

   nir_def *cond = emit_cmp(pb, instr, cmp, stype == PTX_TYPE_F16X2 ? PTX_TYPE_F32 : stype, src[0], src[1]);
   if (!cond)
      return false;

   if (stype == PTX_TYPE_F16X2) {
      nir_def *halves;
      if (dtype == PTX_TYPE_F16X2)
         halves = nir_bcsel(b, cond, nir_imm_float16(b, 1.0), nir_imm_float16(b, 0.0));
      else if (dtype == PTX_TYPE_U32 || dtype == PTX_TYPE_B32 || dtype == PTX_TYPE_S32)
         halves = nir_bcsel(b, cond, nir_imm_intN_t(b, 0xffff, 16), nir_imm_intN_t(b, 0, 16));
      else
         return ptx_fail(pb, instr, "unsupported set.f16x2 destination type");
      ptx_store_reg(pb, &instr->ops[0], nir_pack_32_2x16(b, halves));
      return !pb->failed;
   }

   unsigned bits = ptx_type_bits(dtype);
   nir_def *r;
   if (ptx_type_is_float(dtype))
      r = nir_bcsel(b, cond, nir_imm_floatN_t(b, 1.0, bits), nir_imm_floatN_t(b, 0.0, bits));
   else
      r = nir_bcsel(b, cond, nir_imm_intN_t(b, BITFIELD64_MASK(bits), bits), nir_imm_intN_t(b, 0, bits));
   return store(pb, instr, r);
}

static bool
emit_selp(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type type = ptx_instr_type(instr, 0);
   nir_def *src[2];
   if (!load_srcs(pb, instr, 1, 2, type, src))
      return false;
   if (instr->num_ops != 4)
      return ptx_fail(pb, instr, "expected four operands");
   nir_def *c = ptx_load_operand(pb, &instr->ops[3], PTX_TYPE_PRED);
   if (!c)
      return false;
   return store(pb, instr, nir_bcsel(&pb->b, c, src[0], src[1]));
}

static bool
emit_slct(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   enum ptx_type dtype = ptx_instr_type(instr, 0);
   enum ptx_type ctype = ptx_instr_type(instr, 1);
   if (dtype == PTX_TYPE_NONE || ctype == PTX_TYPE_NONE)
      return ptx_fail(pb, instr, "expected two types");
   nir_def *src[2];
   if (!load_srcs(pb, instr, 1, 2, dtype, src))
      return false;
   if (instr->num_ops != 4)
      return ptx_fail(pb, instr, "expected four operands");
   nir_def *c = ptx_load_operand(pb, &instr->ops[3], ctype);
   if (!c)
      return false;
   nir_def *cond = ptx_type_is_float(ctype) ? nir_fge_imm(&pb->b, c, 0.0) : nir_ige_imm(&pb->b, c, 0);
   return store(pb, instr, nir_bcsel(&pb->b, cond, src[0], src[1]));
}

static nir_def *
clamp_to_int_range(nir_builder *b, nir_def *v, enum ptx_type dst, bool from_float)
{
   unsigned bits = ptx_type_bits(dst);
   bool is_signed = ptx_type_is_signed(dst);
   if (from_float) {
      double lo = is_signed ? -(double)(1ull << (bits - 1)) : 0.0;
      double hi = is_signed ? (double)((1ull << (bits - 1)) - 1) : (double)((bits == 64 ? 0 : (1ull << bits)) - 1);
      if (bits == 64 && !is_signed)
         hi = 18446744073709551615.0;
      return nir_fclamp(b, v, nir_imm_floatN_t(b, lo, v->bit_size), nir_imm_floatN_t(b, hi, v->bit_size));
   }
   if (v->bit_size <= bits)
      return v;
   int64_t lo = is_signed ? -(int64_t)(1ull << (bits - 1)) : 0;
   int64_t hi = is_signed ? (int64_t)((1ull << (bits - 1)) - 1) : (int64_t)((1ull << bits) - 1);
   return nir_iclamp(b, v, nir_imm_intN_t(b, lo, v->bit_size), nir_imm_intN_t(b, hi, v->bit_size));
}

static nir_def *
f32_to_f16(struct ptx_builder *pb, const struct ptx_instr *instr, nir_def *v)
{
   return ptx_instr_has_mod(instr, ".rz") ? nir_f2f16_rtz(&pb->b, v) : nir_f2f16_rtne(&pb->b, v);
}

static bool
is_fp8(enum ptx_type t)
{
   return t == PTX_TYPE_E4M3X2 || t == PTX_TYPE_E5M2X2;
}

nir_def *
ptx_fp8_to_f32(struct ptx_builder *pb, enum ptx_type type, nir_def *byte)
{
   nir_builder *b = &pb->b;
   if (pb->opts->hw_features & PTX_HW_FP8)
      return type == PTX_TYPE_E4M3X2 ? nir_e4m3fn2f(b, byte) : nir_e5m22f(b, byte);

   bool e4m3 = type == PTX_TYPE_E4M3X2;
   unsigned ebits = e4m3 ? 4 : 5, mbits = e4m3 ? 3 : 2, bias = e4m3 ? 7 : 15;
   nir_def *v = nir_u2u32(b, byte);
   nir_def *sign = nir_ishl_imm(b, nir_ushr_imm(b, v, 7), 31);
   nir_def *exp = nir_iand_imm(b, nir_ushr_imm(b, v, mbits), BITFIELD_MASK(ebits));
   nir_def *mant = nir_iand_imm(b, v, BITFIELD_MASK(mbits));
   nir_def *normal = nir_ior(b, nir_ishl_imm(b, nir_iadd_imm(b, exp, 127 - bias), 23), nir_ishl_imm(b, mant, 23 - mbits));
   nir_def *denorm = nir_fmul_imm(b, nir_u2f32(b, mant), ldexp(1.0, -(int)(bias - 1 + mbits)));
   nir_def *max_exp = nir_ieq_imm(b, exp, BITFIELD_MASK(ebits));
   nir_def *inf = nir_imm_int(b, 0x7f800000);
   nir_def *nan = nir_imm_int(b, 0x7fc00000);
   nir_def *special, *special_bits;
   if (e4m3) {
      special = nir_iand(b, max_exp, nir_ieq_imm(b, mant, 7));
      special_bits = nan;
   } else {
      special = max_exp;
      special_bits = nir_bcsel(b, nir_ieq_imm(b, mant, 0), inf, nan);
   }
   nir_def *mag = nir_bcsel(b, special, special_bits, nir_bcsel(b, nir_ieq_imm(b, exp, 0), denorm, normal));
   return nir_ior(b, mag, sign);
}

static nir_def *
f32_to_fp8(struct ptx_builder *pb, enum ptx_type type, nir_def *v)
{
   nir_builder *b = &pb->b;
   if (pb->opts->hw_features & PTX_HW_FP8)
      return type == PTX_TYPE_E4M3X2 ? nir_f2e4m3fn_sat(b, v) : nir_f2e5m2_sat(b, v);

   bool e4m3 = type == PTX_TYPE_E4M3X2;
   unsigned mbits = e4m3 ? 3 : 2, bias = e4m3 ? 7 : 15;
   float max_finite = e4m3 ? 448.0f : 57344.0f;
   unsigned nan_bits = e4m3 ? 0x7f : 0x7e;
   unsigned shift = 23 - mbits;
   nir_def *sign = nir_ishl_imm(b, nir_ushr_imm(b, v, 31), 7);
   nir_def *x = nir_fmin(b, nir_fabs(b, v), nir_imm_float(b, max_finite));
   nir_def *lsb = nir_iand_imm(b, nir_ushr_imm(b, x, shift), 1);
   nir_def *rounded = nir_ushr_imm(b, nir_iadd(b, nir_iadd_imm(b, x, (1u << (shift - 1)) - 1), lsb), shift);
   nir_def *exp = nir_iadd_imm(b, nir_ushr_imm(b, rounded, mbits), (int)bias - 127);
   nir_def *normal =
      nir_iand_imm(b, nir_ior(b, nir_ishl_imm(b, exp, mbits), nir_iand_imm(b, rounded, BITFIELD_MASK(mbits))), 0x7f);
   nir_def *denorm = nir_f2u32(b, nir_fround_even(b, nir_fmul_imm(b, x, ldexp(1.0, bias - 1 + mbits))));
   nir_def *is_denorm = nir_flt(b, x, nir_imm_float(b, ldexp(1.0f, 1 - (int)bias)));
   nir_def *mag = nir_bcsel(b, nir_fneu(b, v, v), nir_imm_int(b, nan_bits), nir_bcsel(b, is_denorm, denorm, normal));
   return nir_u2u8(b, nir_ior(b, mag, sign));
}

static bool
emit_cvt_packed(struct ptx_builder *pb, const struct ptx_instr *instr, enum ptx_type dst, enum ptx_type src_t)
{
   nir_builder *b = &pb->b;
   if (dst == PTX_TYPE_F16X2 && src_t == PTX_TYPE_F32) {
      nir_def *src[2];
      if (!load_srcs(pb, instr, 1, 2, src_t, src))
         return false;
      nir_def *hi = f32_to_f16(pb, instr, src[0]);
      nir_def *lo = f32_to_f16(pb, instr, src[1]);
      return store(pb, instr, nir_pack_32_2x16_split(b, lo, hi));
   }
   if (dst == PTX_TYPE_F16X2 && is_fp8(src_t)) {
      nir_def *packed = NULL;
      if (!load_srcs(pb, instr, 1, 1, PTX_TYPE_B16, &packed))
         return false;
      nir_def *lo8 = nir_u2u8(b, packed);
      nir_def *hi8 = nir_u2u8(b, nir_ushr_imm(b, packed, 8));
      nir_def *lo = nir_f2f16_rtne(b, ptx_fp8_to_f32(pb, src_t, lo8));
      nir_def *hi = nir_f2f16_rtne(b, ptx_fp8_to_f32(pb, src_t, hi8));
      return store(pb, instr, nir_pack_32_2x16_split(b, lo, hi));
   }
   if (is_fp8(dst) && (src_t == PTX_TYPE_F32 || src_t == PTX_TYPE_F16X2)) {
      nir_def *hi, *lo;
      if (src_t == PTX_TYPE_F32) {
         nir_def *src[2];
         if (!load_srcs(pb, instr, 1, 2, src_t, src))
            return false;
         hi = src[0];
         lo = src[1];
      } else {
         nir_def *packed = NULL;
         if (!load_srcs(pb, instr, 1, 1, PTX_TYPE_B32, &packed))
            return false;
         nir_def *halves = nir_f2f32(b, nir_unpack_32_2x16(b, packed));
         lo = nir_channel(b, halves, 0);
         hi = nir_channel(b, halves, 1);
      }
      if (ptx_instr_has_mod(instr, ".relu")) {
         lo = apply_relu(pb, lo);
         hi = apply_relu(pb, hi);
      }
      if (pb->opts->hw_features & PTX_HW_FP8) {
         nir_def *pair = nir_vec2(b, lo, hi);
         if (dst != PTX_TYPE_E4M3X2)
            return store(pb, instr, nir_f2e5m2_sat_pk(b, pair));
         if (ptx_debug_flags() & PTX_DEBUG_SATFINITE)
            return store(pb, instr, nir_f2e4m3fn_sat_pk(b, pair));
         return store(pb, instr, nir_f2e4m3fn_satfn_pk(b, pair));
      }
      nir_def *lo8 = nir_u2u16(b, f32_to_fp8(pb, dst, lo));
      nir_def *hi8 = nir_u2u16(b, f32_to_fp8(pb, dst, hi));
      return store(pb, instr, nir_ior(b, lo8, nir_ishl_imm(b, hi8, 8)));
   }
   return ptx_fail(pb, instr, "unsupported packed conversion");
}

static bool
emit_cvt(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   enum ptx_type dst = ptx_instr_type(instr, 0);
   enum ptx_type src_t = ptx_instr_type(instr, 1);
   if (dst == PTX_TYPE_NONE || src_t == PTX_TYPE_NONE)
      return ptx_fail(pb, instr, "expected two types");
   if (dst == PTX_TYPE_F16X2 || src_t == PTX_TYPE_F16X2 || is_fp8(dst) || is_fp8(src_t))
      return emit_cvt_packed(pb, instr, dst, src_t);

   nir_def *v = NULL;
   if (!load_srcs(pb, instr, 1, 1, src_t, &v))
      return false;
   unsigned dbits = ptx_type_bits(dst);
   bool sat = ptx_instr_has_mod(instr, ".sat");
   bool dfloat = ptx_type_is_float(dst);
   bool sfloat = ptx_type_is_float(src_t);
   nir_def *r;

   if (dfloat && sfloat) {
      if (ptx_instr_has_mod(instr, ".rni"))
         v = nir_fround_even(b, v);
      else if (ptx_instr_has_mod(instr, ".rzi"))
         v = nir_ftrunc(b, v);
      else if (ptx_instr_has_mod(instr, ".rmi"))
         v = nir_ffloor(b, v);
      else if (ptx_instr_has_mod(instr, ".rpi"))
         v = nir_fceil(b, v);
      if (dbits == v->bit_size) {
         r = v;
      } else if (dbits == 16 && ptx_instr_has_mod(instr, ".rz")) {
         r = nir_f2f16_rtz(b, v);
      } else if (has_directed_rounding(instr)) {
         return ptx_fail(pb, instr, "unsupported rounding mode");
      } else {
         r = nir_f2fN(b, v, dbits);
      }
      if (sat)
         r = nir_fsat(b, r);
   } else if (dfloat) {
      if (has_directed_rounding(instr))
         return ptx_fail(pb, instr, "unsupported rounding mode");
      r = ptx_type_is_signed(src_t) ? nir_i2fN(b, v, dbits) : nir_u2fN(b, v, dbits);
      if (sat)
         r = nir_fsat(b, r);
   } else if (sfloat) {
      if (ptx_instr_has_mod(instr, ".rni"))
         v = nir_fround_even(b, v);
      else if (ptx_instr_has_mod(instr, ".rmi"))
         v = nir_ffloor(b, v);
      else if (ptx_instr_has_mod(instr, ".rpi"))
         v = nir_fceil(b, v);
      if (sat)
         v = clamp_to_int_range(b, v, dst, true);
      r = ptx_type_is_signed(dst) ? nir_f2iN(b, v, dbits) : nir_f2uN(b, v, dbits);
   } else {
      if (sat)
         v = clamp_to_int_range(b, v, dst, false);
      if (dbits == v->bit_size)
         r = v;
      else if (dbits < v->bit_size)
         r = nir_u2uN(b, v, dbits);
      else
         r = ptx_type_is_signed(src_t) ? nir_i2iN(b, v, dbits) : nir_u2uN(b, v, dbits);
   }
   return store(pb, instr, r);
}

static const struct {
   const char *name;
   ptx_emit_fn emit;
} alu_table[] = {
   {"add", emit_add},         {"sub", emit_sub},   {"mul", emit_mul},   {"mad", emit_mad},   {"fma", emit_fma},
   {"div", emit_div},         {"rem", emit_rem},   {"min", emit_min},   {"max", emit_max},   {"neg", emit_neg},
   {"abs", emit_abs},         {"sqrt", emit_sqrt}, {"rsqrt", emit_rsqrt}, {"rcp", emit_rcp}, {"sin", emit_sin},
   {"cos", emit_cos},         {"lg2", emit_lg2},   {"ex2", emit_ex2},   {"tanh", emit_tanh}, {"and", emit_and},
   {"or", emit_or},           {"xor", emit_xor},   {"not", emit_not},   {"cnot", emit_cnot}, {"shl", emit_shl},
   {"shr", emit_shr},         {"popc", emit_popc}, {"clz", emit_clz},   {"brev", emit_brev}, {"setp", emit_setp},
   {"selp", emit_selp},       {"slct", emit_slct}, {"cvt", emit_cvt},   {"bfe", emit_bfe},   {"bfi", emit_bfi},
   {"set", emit_set},         {"prmt", emit_prmt}, {"dp2a", emit_dp2a}, {"dp4a", emit_dp4a},
   {"copysign", emit_copysign},
};

ptx_emit_fn
ptx_alu_emitter(const char *opcode)
{
   for (unsigned i = 0; i < ARRAY_SIZE(alu_table); i++)
      if (strcmp(alu_table[i].name, opcode) == 0)
         return alu_table[i].emit;
   return NULL;
}
