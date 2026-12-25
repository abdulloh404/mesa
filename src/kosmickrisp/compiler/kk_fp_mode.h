/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Floating-point mode and form decisions for one NIR ALU instruction, shared
 * by the MSL printer (nir_to_msl.c) and the AIR emitter (air_emit.c), so
 * both paths make the same fast-math choices.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "nir.h"

/* The Metal fp math_mode the instruction runs under. */
enum kk_fp_mode {
   KK_FP_MODE_FAST,    /* no pragma: the shader-wide fast math */
   KK_FP_MODE_RELAXED, /* #pragma METAL fp math_mode(relaxed) */
   KK_FP_MODE_SAFE,    /* #pragma METAL fp math_mode(safe) */
};

/* How the instruction is written out. Each field is only read by the ops
 * named in its comment; the others ignore it.
 */
struct kk_fp_form {
   /* 32-bit math call: precise:: in MSL. Also set for ops nir_to_msl never
    * prints with precise:: (ffract, fsat, fround_even, ftrunc), so the AIR
    * call name comes only from kk_fp_air_uses_fast_variant(). Never set for
    * other bit sizes. */
   bool precise;
   /* KK_WORKAROUND_14, fmul/imul and the c operand of an expanded flrp,
    * only when one of the op's sources is a constant:
    * "!&buf0.contents[0] ? 1 : x". */
   bool wa14_guard;
   /* KK_WORKAROUND_17, every float compare the instruction prints
    * (flt, fge, feq, fneu, and the equality test of an expanded fmin/fmax):
    * isnan() guards on both operands. */
   bool fcmp_nan_guard;
   /* feq/fneu with both sources equal: !isnan(x) / isnan(x). Read before
    * fcmp_nan_guard: when set, no compare is printed at all. */
   bool isnan_self;
   /* ffract: x - floor(x) instead of fract(x).
    * flrp: a + (b - a) * c instead of mix(a, b, c).
    * fmin/fmax: equal-operand test + bitwise or/and before fmin/fmax, so
    * signed zeroes are kept. */
   bool expand;
};

enum kk_fp_mode kk_fp_mode_for_alu(const nir_alu_instr *alu,
                                   uint64_t disabled_workarounds);

/* The pragma argument for a mode, or NULL for KK_FP_MODE_FAST. */
const char *kk_fp_mode_pragma(enum kk_fp_mode mode);

struct kk_fp_form kk_fp_form_for_alu(const nir_alu_instr *alu,
                                     uint64_t disabled_workarounds);

/* LLVM bitcode fast-math flag bits Apple's front end puts on fadd, fsub,
 * fmul, fdiv, fcmp, float phi/select and int-to-float air.convert calls under
 * this mode (see the probe table in kk_fp_mode.c).
 */
uint64_t kk_fp_mode_llvm_flags(enum kk_fp_mode mode);

/* Flags on the float calls that don't come from an ALU instruction (derivatives,
 * interpolation, float reductions): the relaxed ones, so that a NAN or INF
 * result is kept. Calls that only move a value take no flags. */
uint64_t kk_fp_call_llvm_flags(void);

/* True when the math call for this op is air.fast_<name>.f32: a 32-bit op
 * with a fast_ variant, and either form.precise not set or an op nir_to_msl
 * never prints with precise:: (ffract, fsat, fround_even, ftrunc). 16-bit
 * calls always use air.<name>.f16. The floor inside an expanded ffract is
 * printed without precise:: too, so it is air.fast_floor.f32. */
bool kk_fp_air_uses_fast_variant(const nir_alu_instr *alu,
                                 const struct kk_fp_form *form);
