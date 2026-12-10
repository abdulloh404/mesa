/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "nir.h"
#include "nir_builder.h"

static bool
nir_lower_decl_array_length_instr(nir_builder *b, nir_instr *instr, void *data)
{
   if (instr->type != nir_instr_type_intrinsic)
      return false;

   nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);

   if (intrin->intrinsic != nir_intrinsic_decl_array_length)
      return false;

   nir_deref_instr *deref = nir_src_as_deref(intrin->src[0]);

   nir_scalar size = {
      .def = intrin->src[1].ssa
   };
   assert(nir_scalar_is_const(size));
   uint64_t size_val = nir_scalar_as_uint(size);

   assert(deref->deref_type == nir_deref_type_var);
   assert(glsl_get_length(deref->var->type) == 0);

   deref->var->type = glsl_array_type(glsl_get_array_element(deref->var->type), size_val, glsl_get_explicit_stride(deref->var->type));

   nir_instr_remove(instr);

   return true;
}

static bool
nir_fixup_specialized_var_types(nir_builder *b, nir_instr *instr, void *data)
{
   if (instr->type != nir_instr_type_deref)
      return false;

   nir_deref_instr *deref = nir_instr_as_deref(instr);

   if (deref->deref_type != nir_deref_type_var || deref->type == deref->var->type)
      return false;

   deref->type = deref->var->type;
   return true;
}

bool
nir_lower_decl_array_length(nir_shader *shader)
{
   if (nir_shader_instructions_pass(shader, nir_lower_decl_array_length_instr, nir_metadata_control_flow, NULL)) {
      nir_shader_instructions_pass(shader, nir_fixup_specialized_var_types, nir_metadata_control_flow, NULL);
      return true;
   }
   return false;
}
