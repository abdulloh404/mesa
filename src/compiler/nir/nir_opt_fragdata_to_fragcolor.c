/*
 * Copyright 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "nir.h"

/**
 * This pass detects shaders that write the same value to each gl_FragData,
 * and rewrites them to do a single write to gl_FragColor.
 *
 * This undoes nir_lower_fragcolor. This can be useful for vulkan drivers
 * that have the gl_FragColor behavior in hardware since zink calls
 * nir_lower_fragcolor.
 */

static ASSERTED bool
all_outputs_in_last_block(const nir_shader *nir)
{
   nir_foreach_function_impl(impl, nir) {
      nir_foreach_block(block, impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type != nir_instr_type_intrinsic)
               continue;

            nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
            assert(intrin->intrinsic != nir_intrinsic_store_deref);

            if (intrin->intrinsic == nir_intrinsic_store_output &&
                (block != nir_impl_last_block(impl) ||
                 !impl->function->is_entrypoint))
               return false;
         }
      }
   }
   return true;
}

static nir_def *
get_broadcast_value(nir_function_impl *impl)
{
   int count = 0;
   nir_def *first_store_value = NULL;
   unsigned first_write_mask;

   assert(all_outputs_in_last_block(impl->function->shader));
   nir_block *block = nir_impl_last_block(impl);
   nir_foreach_instr_reverse(instr, block) {
      if (instr->type != nir_instr_type_intrinsic)
         continue;

      nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
      if (intrin->intrinsic != nir_intrinsic_store_output)
         continue;

      nir_io_semantics sem = nir_intrinsic_io_semantics(intrin);
      if (sem.location < FRAG_RESULT_DATA0)
         continue;

      if (sem.dual_source_blend_index)
         return NULL;

      nir_def *store_value = intrin->src[0].ssa;
      unsigned write_mask = nir_intrinsic_write_mask(intrin);

      if (count == 0) {
         first_store_value = store_value;
         first_write_mask = write_mask;
      } else if (first_store_value != store_value ||
                 write_mask != first_write_mask) {
         return NULL;
      }
      count += 1;
   }
   return (count > 1) ? first_store_value : NULL;
}

static void
rewrite_stores(nir_shader *nir, nir_def *out_value)
{
   nir->info.outputs_written |= BITFIELD64_BIT(FRAG_RESULT_COLOR);

   bool first = true;
   nir_foreach_use_safe(use, out_value) {
      nir_instr *instr = nir_src_parent_instr(use);
      if (instr->type != nir_instr_type_intrinsic)
         continue;

      nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
      if (intrin->intrinsic != nir_intrinsic_store_output)
         continue;

      nir_io_semantics sem = nir_intrinsic_io_semantics(intrin);
      if (sem.location < FRAG_RESULT_DATA0)
         continue;

      nir->info.outputs_written &= ~BITFIELD64_BIT(sem.location);
      if (first) {
         first = false;
         sem.location = FRAG_RESULT_COLOR;
         nir_intrinsic_set_io_semantics(intrin, sem);
      } else {
         nir_instr_remove(&intrin->instr);
      }
   }
}

bool
nir_opt_fragdata_to_fragcolor(nir_shader *nir)
{
   assert(nir->info.stage == MESA_SHADER_FRAGMENT);

   nir_function_impl *impl = nir_shader_get_entrypoint(nir);

   nir_def *out_val = get_broadcast_value(impl);
   if (!out_val)
      return nir_no_progress(impl);

   rewrite_stores(nir, out_val);

   return nir_progress(true, impl, nir_metadata_control_flow);
}
