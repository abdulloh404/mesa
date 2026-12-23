/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Floating-point mode and form decisions, moved out of nir_to_msl.c so the
 * AIR emitter makes the same choices. nir_to_msl prints exactly what it
 * printed before the move.
 *
 * Probe table: Apple's AIR for each form, from the Metal front end at -O0
 * with the driver's runtime flags (-std=metal4.1 -fmetal-math-mode=fast
 * -fmetal-math-fp32-functions=fast) then sroa. Metal toolchain 27.2.47,
 * macOS 27.2, 15 Nov 2026 (324 kernels:
 * every op below x {fast, relaxed, safe} x {f32, f16}).
 *
 *   flags            FAST    RELAXED                          SAFE
 *   fadd fsub fmul   fast    reassoc nsz arcp contract afn     (none)
 *   fdiv ("/")       fast    reassoc nsz arcp contract afn     (none)
 *   fcmp (all)       fast    reassoc nsz arcp contract afn     (none)
 *   float phi/select fast    reassoc nsz arcp contract afn     (none)
 *   air.convert.f.*  fast    reassoc nsz arcp contract afn     (none)
 *     (int to float; float to int and fptrunc/fpext carry no flags)
 *
 *   Not affected by the pragma, only by -fmetal-math-mode:
 *   fneg             fneg fast
 *   air.* math calls call fast
 *     The emitter gives them the instruction's mode instead, with the flags
 *     -fmetal-math-mode=relaxed and =safe produce. With "fast", a compare of
 *     abs(x) ignores NAN even if the shader asks for NANs to be preserved.
 *   a*b+c in SAFE    @llvm.fmuladd (contraction stays on); in FAST and
 *                    RELAXED it is fmul + fadd with the mode's flags
 *   1/x              air.convert.f.fN.s.i32(i32 1) with the mode's flags,
 *                    then fdiv with the mode's flags
 *
 *   Call names (f32 / f16):
 *   fmin fmax sqrt rsqrt exp2 log2 sin cos pow floor ceil fabs fmod ldexp:
 *                    air.fast_<name>.f32, precise:: -> air.<name>.f32
 *   fract saturate rint trunc (nir_to_msl never prints precise:: for them):
 *                    air.fast_<name>.f32
 *   all of the above in f16: air.<name>.f16
 *   fma sign mix:    air.<name>.fN (precise::fma is the same as fma)
 *
 *   Integer-test forms (no float compare, mode does not matter):
 *   f32: bitcast to i32, and 0x7fffffff, then
 *     isnan icmp ugt 0x7f800000; isfinite icmp ult 0x7f800000;
 *     isnormal sub 0x800000, icmp ult 0x7f000000
 *   f16: bitcast to i16, zext to i32, and 0xffff7fff (-32769), then
 *     isnan icmp sgt 0x7c00; isfinite icmp slt 0x7c00;
 *     isnormal sub nsw 0x400, trunc/zext through i16, icmp slt 0x7800
 *   (the f16 forms are Apple's -O0 output, nsw included; the emitter's
 *   rule "never nsw" is checked against this when it emits them)
 *   WA17 guards      short-circuit branches: isnan test per operand, then
 *                    the fcmp, joined by an i1 phi (as in probe 3a)
 */

#include "kk_fp_mode.h"

#include "kk_air_types.h"

enum kk_fp_mode
kk_fp_mode_for_alu(const nir_alu_instr *alu, uint64_t disabled_workarounds)
{
   unsigned fp_math_ctrl = alu->fp_math_ctrl;

   /* A select only moves bits, but Metal puts the fast math flags on it and
    * then assumes that the result is never NAN. */
   if (alu->op == nir_op_bcsel)
      return KK_FP_MODE_SAFE;

   /* KK_WORKAROUND_14 Since comparison operations must always preserve NANs,
    * this is always applied */
   if (!(disabled_workarounds & BITFIELD64_BIT(14))) {
      bool is_min_max_sz = (alu->op == nir_op_fmin || alu->op == nir_op_fmax) &&
                           (fp_math_ctrl & nir_fp_preserve_signed_zero);
      if (is_min_max_sz || nir_alu_instr_is_comparison(alu))
         return KK_FP_MODE_SAFE;
   }

   if (fp_math_ctrl & (nir_fp_no_contract | nir_fp_no_reassoc))
      return KK_FP_MODE_SAFE;

   /* TODO_KOSMICKRISP nir_fp_preserve_signed_zero should be preserved even if
    * fast math, but we are just being overly cautious here, probably not
    * needed. */
   if (fp_math_ctrl & (nir_fp_preserve_inf | nir_fp_preserve_nan |
                       nir_fp_preserve_signed_zero))
      return KK_FP_MODE_RELAXED;
   return KK_FP_MODE_FAST;
}

const char *
kk_fp_mode_pragma(enum kk_fp_mode mode)
{
   switch (mode) {
   case KK_FP_MODE_RELAXED:
      return "relaxed";
   case KK_FP_MODE_SAFE:
      return "safe";
   case KK_FP_MODE_FAST:
   default:
      return NULL;
   }
}

/* KK_WORKAROUND_14 only guards an fmul/imul (sources a, b) or an expanded
 * flrp (sources a, b, c) when one of those sources is a constant. */
static bool
kk_fp_has_const_src(const nir_alu_instr *alu)
{
   unsigned count = alu->op == nir_op_flrp ? 3 : 2;
   if (count > nir_op_infos[alu->op].num_inputs)
      count = nir_op_infos[alu->op].num_inputs;
   for (unsigned i = 0; i < count; i++)
      if (nir_src_is_const(alu->src[i].src))
         return true;
   return false;
}

struct kk_fp_form
kk_fp_form_for_alu(const nir_alu_instr *alu, uint64_t disabled_workarounds)
{
   const bool inf_nan = nir_alu_instr_is_inf_preserve(alu) ||
                        nir_alu_instr_is_nan_preserve(alu);
   const bool sz = nir_alu_instr_is_signed_zero_preserve(alu);
   struct kk_fp_form form = {
      /* Metal's precise:: functions are fp32 only */
      .precise = alu->def.bit_size == 32 && inf_nan,
      .wa14_guard = !(disabled_workarounds & BITFIELD64_BIT(14)) && inf_nan &&
                    kk_fp_has_const_src(alu),
      /* KK_WORKAROUND_17 Follow up to KK_WORKAROUND_14 since the safe pragma
       * is not enough in macOS26 */
      .fcmp_nan_guard = !(disabled_workarounds & BITFIELD64_BIT(17)),
   };

   switch (alu->op) {
   case nir_op_feq:
   case nir_op_fneu:
      /* "x == x" / "x != x" are special cases checking for NANs */
      form.isnan_self = nir_alu_srcs_equal(alu, alu, 0, 1);
      break;
   case nir_op_ffract:
      /* Metal's fract returns values [0, 1] disregarding INFs and NANs */
      form.expand = inf_nan;
      break;
   case nir_op_flrp:
      /* Metal's mix may be "a * (1 - c) + b * c", which loses -0.0; see
       * nir_to_msl.c for the full case. */
      form.expand = sz || inf_nan;
      break;
   case nir_op_fmin:
   case nir_op_fmax:
      /* Metal does not preserve signed zeroes for min/max */
      form.expand = sz;
      break;
   default:
      break;
   }
   return form;
}

/* Bit 0 (legacy UnsafeAlgebra) stays clear: the reader would expand it. */
#define KK_FMF_RELAXED                                                        \
   (KK_LLVM_FMF_ALLOW_REASSOC | KK_LLVM_FMF_NO_SIGNED_ZEROS |                 \
    KK_LLVM_FMF_ALLOW_RECIP | KK_LLVM_FMF_ALLOW_CONTRACT |                    \
    KK_LLVM_FMF_APPROX_FUNC)

uint64_t
kk_fp_mode_llvm_flags(enum kk_fp_mode mode)
{
   switch (mode) {
   case KK_FP_MODE_FAST:
      return KK_LLVM_FMF_FAST;
   case KK_FP_MODE_RELAXED:
      return KK_FMF_RELAXED;
   case KK_FP_MODE_SAFE:
   default:
      return 0;
   }
}

uint64_t
kk_fp_call_llvm_flags(void)
{
   return KK_FMF_RELAXED;
}

bool
kk_fp_air_uses_fast_variant(const nir_alu_instr *alu,
                            const struct kk_fp_form *form)
{
   switch (alu->op) {
   /* nir_to_msl prints these without precise:: */
   case nir_op_ffract:
   case nir_op_fsat:
   case nir_op_fround_even:
   case nir_op_ftrunc:
      return alu->def.bit_size == 32;
   default:
      break;
   }

   if (alu->def.bit_size != 32 || form->precise)
      return false;

   switch (alu->op) {
   case nir_op_fmin:
   case nir_op_fmax:
   case nir_op_fsqrt:
   case nir_op_frsq:
   case nir_op_fexp2:
   case nir_op_flog2:
   case nir_op_fsin:
   case nir_op_fcos:
   case nir_op_fpow:
   case nir_op_ffloor:
   case nir_op_fceil:
   case nir_op_fabs:
   case nir_op_frem:
   case nir_op_ldexp:
      return true;
   default:
      /* ffma, fsign, flrp (mix) have no fast_ variant */
      return false;
   }
}
