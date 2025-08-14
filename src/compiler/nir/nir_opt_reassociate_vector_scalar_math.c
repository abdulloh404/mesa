/*
 * Copyright (c) 2019 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "nir.h"
#include "nir_builder.h"
#include "nir_search_helpers.h"

static int
get_scalar_src_of_vector_alu(const nir_alu_instr *alu)
{
   bool scalar[2];

   for (unsigned i = 0; i < 2; i++) {
      const unsigned num_components = nir_op_infos[alu->op].input_sizes[i] != 0
         ? nir_op_infos[alu->op].input_sizes[i]
         : alu->def.num_components;

      scalar[i] = is_scalar(NULL, alu, i, num_components, alu->src[i].swizzle);
   }

   if (scalar[0] == scalar[1])
      return -1;

   return scalar[0] ? 0 : 1;
}

static bool
nir_opt_reassociate_vector_scalar_math_instr(nir_builder *bld,
                                             nir_alu_instr *alu,
                                             UNUSED void *cb_data)
{
   /* FINISHME: This code is not clever enough to reassociate s1 * (abs(s2 *
    * v)) to (fabs(s2) * s1) * fabs(v) or s1 + -(s2 + v) to (s1 + -s2) + -v,
    * but this is possible.
    *
    * FINISHME: This code is not clever enough to reassociate (distribute)
    * min(const_s1, max(const_v, s2)) to max(min(const_s1, const_v),
    * min(const_s1, s2)).  I don't know how practical this would be, and I
    * also don't know if it would help anything.  Similar things could be done
    * with const_s1 * (const_v + s2) to (const_s1 * const_v) + (const_s1 *
    * s2).  Probably best as its own pass.
    */
   const nir_op_algebraic_property alg_prop =
      nir_op_infos[alu->op].algebraic_properties;

   if (alu->exact) {
      if ((alg_prop & NIR_OP_IS_ASSOCIATIVE) == 0)
         return false;
   } else {
      if ((alg_prop & (NIR_OP_IS_ASSOCIATIVE | NIR_OP_IS_INEXACT_ASSOCIATIVE)) == 0)
         return false;
   }

   /* Currently there are no associative 3-source instructions (though it
    * seems like nir_op_[fiu]{max,min}3 could be), but this protects against
    * future changes.  It should be possible to add support for 3-source
    * instructions should the need arise.
    */
   if (nir_op_infos[alu->op].num_inputs != 2)
      return false;

   /* Does the instruction produce a vector result? */
   if (alu->def.num_components == 1)
      return false;

   /* Is the instruction vector-scalar operation? */
   const int scalar_src = get_scalar_src_of_vector_alu(alu);
   if (scalar_src == -1)
      return false;

   /* Is the vector source the result of an instruction with the same opcode? */
   nir_alu_instr *child_alu = nir_src_as_alu_instr(alu->src[1 - scalar_src].src);
   if (child_alu == NULL || child_alu->op != alu->op)
      return false;

   if (!is_used_once(child_alu))
      return false;

   if (child_alu->exact)
      return false;

   /* Is the vector source also a vector-scalar operation? */
   const int child_scalar_src = get_scalar_src_of_vector_alu(child_alu);
   if (child_scalar_src == -1)
      return false;

   bld->cursor = nir_before_instr(&alu->instr);

   nir_def *result = NULL;
   const unsigned components = alu->def.num_components;
   static const unsigned s_swizzle[NIR_MAX_VEC_COMPONENTS] = { 0, };

   /* There are four possible permutations:
    *
    * 00: (s0, (s1, v)) => (v, (s0, s1))    op must be commutative
    * 01: (s0, (v, s1)) => (v, (s0, s1))
    * 10: ((s1, v), s0) => ((s1, s0), v)
    * 11: ((v, s1), s0) => ((s1, s0), v)    op must be commutative
    *
    * The permutations that require op be commutative are the ones where
    * scalar_src == child_scalar_src.
    */
   const unsigned permutation = (scalar_src << 1) | child_scalar_src;

   if (scalar_src == child_scalar_src &&
       (nir_op_infos[alu->op].algebraic_properties &
        NIR_OP_IS_2SRC_COMMUTATIVE) == 0) {
      return false;
   }

   /* Generate SSA defs for s0, s1, and v. */
   nir_def *s0 = nir_mov_alu(bld, alu->src[scalar_src], 1);
   nir_def *s1 = nir_mov_alu(bld, child_alu->src[child_scalar_src], 1);

   /* Apply both swizzles to properly handle cases like (a.xxxx * (b.yy *
    * c.wx).yxyx).
    */
   unsigned v_swizzle[NIR_MAX_VEC_COMPONENTS];

   for (unsigned i = 0; i < components; i++) {
      unsigned src_swiz = alu->src[1 - scalar_src].swizzle[i];

      v_swizzle[i] = child_alu->src[1 - child_scalar_src].swizzle[src_swiz];
   }

   nir_def *v = nir_swizzle(bld, child_alu->src[1 - child_scalar_src].src.ssa,
                            v_swizzle, components);

   switch (permutation) {
   case 0:
      /* (s0, (s1, v)) => (v, (s0, s1)) */
   case 1: {
      /* (s0, (v, s1)) => (v, (s0, s1)) */
      nir_def *scalar = nir_build_alu2(bld, alu->op, s0, s1);

      result = nir_build_alu2(bld, alu->op,
                              v,
                              nir_swizzle(bld, scalar, s_swizzle, components));
      break;
   }

   case 2:
      /* ((s1, v), s0) => ((s1, s0), v) */
   case 3: {
      /* ((v, s1), s0) => ((s1, s0), v) */
      nir_def *scalar = nir_build_alu2(bld, alu->op, s1, s0);

      result = nir_build_alu2(bld, alu->op,
                              nir_swizzle(bld, scalar, s_swizzle, components),
                              v);
      break;
   }
   }

   nir_def_replace(&alu->def, result);
   return true;
}

bool
nir_opt_reassociate_vector_scalar_math(nir_shader *shader)
{
   return nir_shader_alu_pass(shader, nir_opt_reassociate_vector_scalar_math_instr,
                              nir_metadata_control_flow, NULL);
}
