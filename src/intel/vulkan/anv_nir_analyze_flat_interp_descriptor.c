/* Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "anv_nir.h"

#include "nir/nir_deref.h"
#include "nir/nir_worklist.h"

static bool
def_is_flat_access(nir_instr *start,
                   BITSET_WORD *defs)
{
   bool flat_accessed = false;

   nir_instr_worklist wl;
   nir_instr_worklist_init(&wl);
   nir_instr_worklist_add_ssa_srcs(&wl, start);

   nir_foreach_instr_in_worklist(instr, &wl) {
      nir_def *def = nir_instr_def(instr);
      if (BITSET_TEST(defs, def->index))
         continue;

      BITSET_SET(defs, def->index);

      if (instr->type == nir_instr_type_deref) {
         nir_deref_instr *deref = nir_instr_as_deref(instr);
         if (deref->deref_type == nir_deref_type_var &&
             (deref->var->data.mode & nir_var_shader_in) &&
             deref->var->data.interpolation == INTERP_MODE_FLAT) {
            flat_accessed = true;
            break;
         }
      }

      nir_instr_worklist_add_ssa_srcs(&wl, instr);
   }
   nir_instr_worklist_fini(&wl);

   return flat_accessed;
}

static bool
deref_flat_access(nir_deref_instr *deref,
                  BITSET_WORD *defs)
{
   bool flat_accessed = false;

   nir_deref_path path;
   nir_deref_path_init(&path, deref, NULL);

   for (nir_deref_instr **p = &path.path[0]; *p != NULL; p++) {
      if ((*p)->deref_type != nir_deref_type_array)
         continue;

      if (def_is_flat_access(nir_def_instr(deref->arr.index.ssa), defs)) {
         flat_accessed = true;
         break;
      }
   }

   nir_deref_path_finish(&path);

   return flat_accessed;
}

bool
anv_nir_has_flat_interp_descriptor(nir_shader *shader)
{
   bool flat_accessed = false;

   nir_foreach_function_impl(impl, shader) {
      BITSET_WORD *defs = BITSET_CALLOC(impl->ssa_alloc);

      nir_foreach_block(block, impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type != nir_instr_type_deref)
               continue;

            BITSET_CLEAR_COUNT(defs, 0, impl->ssa_alloc);

            nir_deref_instr *deref = nir_instr_as_deref(instr);
            if (nir_deref_mode_is_one_of(deref,
                                         nir_var_image |
                                         nir_var_mem_ubo |
                                         nir_var_mem_ssbo |
                                         nir_var_resource_heap |
                                         nir_var_sampler_heap) &&
                deref_flat_access(deref, defs))
               flat_accessed = true;

            if (flat_accessed)
               break;
         }

         if (flat_accessed)
            break;
      }

      free(defs);
   }

   return flat_accessed;
}
