/*
 * SPDX-License-Identifier: MIT
 */

/* On a5xx, an atomic.s whose UAV operand is a register rather than an
 * immediate addresses memory directly (the global atomic form), so an image
 * or SSBO atomic with a dynamic index can't just put its index in a register.
 * Lower such atomics to a binary-search if-ladder of atomics with constant
 * indices, the same way nir_lower_indirect_derefs_to_if_else_trees does for
 * derefs.
 *
 * An index beyond the last image/SSBO ends up at the last one, which is fine
 * since out-of-bounds array indexing is undefined.
 */

#include "compiler/nir/nir_builder.h"
#include "ir3_nir.h"

static nir_def *
emit_ladder(nir_builder *b, nir_intrinsic_instr *intr, nir_def *index,
            unsigned start, unsigned end)
{
   assert(start < end);

   if (start == end - 1) {
      nir_def *const_index = nir_imm_int(b, start);
      nir_intrinsic_instr *atomic =
         nir_instr_as_intrinsic(nir_instr_clone(b->shader, &intr->instr));
      atomic->src[0] = nir_src_for_ssa(const_index);
      nir_builder_instr_insert(b, &atomic->instr);
      return &atomic->def;
   }

   unsigned mid = start + (end - start) / 2;

   nir_push_if(b, nir_ult_imm(b, index, mid));
   nir_def *then_def = emit_ladder(b, intr, index, start, mid);
   nir_push_else(b, NULL);
   nir_def *else_def = emit_ladder(b, intr, index, mid, end);
   nir_pop_if(b, NULL);

   return nir_if_phi(b, then_def, else_def);
}

static bool
lower_dynamic_uav_atomic(nir_builder *b, nir_intrinsic_instr *intr,
                         void *data)
{
   unsigned count;
   switch (intr->intrinsic) {
   case nir_intrinsic_image_atomic:
   case nir_intrinsic_image_atomic_swap:
      count = b->shader->info.num_images;
      break;
   case nir_intrinsic_ssbo_atomic:
   case nir_intrinsic_ssbo_atomic_swap:
      count = b->shader->info.num_ssbos;
      break;
   default:
      return false;
   }

   if (nir_src_is_const(intr->src[0]))
      return false;

   assert(count > 0);

   b->cursor = nir_before_instr(&intr->instr);
   nir_def *result = emit_ladder(b, intr, intr->src[0].ssa, 0, count);
   nir_def_replace(&intr->def, result);

   return true;
}

bool
ir3_nir_lower_dynamic_uav_atomics(nir_shader *shader)
{
   return nir_shader_intrinsics_pass(shader, lower_dynamic_uav_atomic,
                                     nir_metadata_none, NULL);
}
