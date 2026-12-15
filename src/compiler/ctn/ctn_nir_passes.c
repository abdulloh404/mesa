/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ctn_nir_passes.h"
#include "nir_builder.h"

static bool
ctn_nir_convert_deref_to_32bit(nir_builder *b, nir_instr *instr, void *data)
{
   if (instr->type != nir_instr_type_deref)
      return false;

   nir_deref_instr *deref = nir_instr_as_deref(instr);

   if (util_bitcount(deref->modes) > 1) {
      nir_print_shader(b->shader, stderr);
      fprintf(stderr, "ctn: error: Invalid deref modes for %%%u!\n", deref->def.index);
      exit(1);
   }
   if (nir_deref_mode_is(deref, nir_var_mem_global))
      return false;

   if (deref->deref_type == nir_deref_type_array || deref->deref_type == nir_deref_type_ptr_as_array) {
      b->cursor = nir_before_instr(&deref->instr);
      nir_src_rewrite(&deref->arr.index, nir_i2i32(b, deref->arr.index.ssa));
   }

   deref->def.bit_size = 32;
   nir_foreach_use_safe (src, &deref->def) {
      nir_instr *use_instr = nir_src_use_instr(src);
      b->cursor = nir_before_instr(use_instr);
      if (use_instr->type != nir_instr_type_deref && use_instr->type != nir_instr_type_intrinsic)
         nir_src_rewrite(src, nir_i2i64(b, &deref->def));
   }
   return true;
}

bool
ctn_nir_convert_derefs_to_32bit(nir_shader *shader)
{
   return nir_shader_instructions_pass(shader, ctn_nir_convert_deref_to_32bit, nir_metadata_control_flow, NULL);
}

static bool ctn_nir_fixup_deref_modes_instr(nir_builder *b, nir_instr *instr, void *data);

static bool
ctn_nir_fixup_deref_modes_with_parent(nir_builder *b, nir_deref_instr *child, nir_deref_instr *parent)
{
   if (!nir_deref_mode_may_be(parent, child->modes) &&
       (parent->modes != nir_var_mem_generic || child->modes != nir_var_mem_push_const) &&
       (child->modes != nir_var_mem_generic || parent->modes != nir_var_mem_push_const)) {
      nir_print_shader(b->shader, stderr);
      fprintf(stderr, "ctn: error: Could not reconcile deref modes between def %u and parent %u!\n", child->def.index,
              parent->def.index);
      exit(1);
   }

   if (parent->modes == child->modes)
      return false;

   if (util_bitcount(parent->modes) < util_bitcount(child->modes)) {
      child->modes = parent->modes;
   } else {
      parent->modes = child->modes;
      ctn_nir_fixup_deref_modes_instr(b, &parent->instr, NULL);
   }
   return true;
}

static bool
ctn_nir_fixup_deref_modes_with_phi(nir_builder *b, nir_deref_instr *child, nir_phi_instr *parent)
{
   bool progress = false;

   nir_foreach_phi_src (src, parent) {
      nir_scalar src_scalar = {
         .def = src->src.ssa,
      };
      src_scalar = nir_scalar_chase_movs(src_scalar);
      assert(src_scalar.comp == 0);

      nir_deref_instr *parent = nir_def_as_deref_or_null(src_scalar.def);
      if (!parent)
         continue;

      progress |= ctn_nir_fixup_deref_modes_with_parent(b, child, parent);
   }

   return progress;
}

static bool
ctn_nir_fixup_deref_modes_instr(nir_builder *b, nir_instr *instr, void *data)
{
   if (instr->type != nir_instr_type_deref)
      return false;
   nir_deref_instr *deref = nir_instr_as_deref(instr);

   bool progress = false;

   nir_def *parent = deref->parent.ssa;
   if (!parent)
      return false;

   nir_alu_instr *parent_alu = nir_def_as_alu_or_null(parent);
   while (parent_alu && parent_alu->op == nir_op_mov && parent_alu->src[0].swizzle[0] == 0) {
      parent = parent_alu->src[0].src.ssa;
      parent_alu = nir_def_as_alu_or_null(parent);
   }

   nir_deref_instr *parent_deref = nir_def_as_deref_or_null(parent);
   if (parent_deref) {
      progress |= ctn_nir_fixup_deref_modes_instr(b, &parent_deref->instr, data);
      progress |= ctn_nir_fixup_deref_modes_with_parent(b, deref, parent_deref);
   }

   nir_phi_instr *parent_phi = nir_def_as_phi_or_null(parent);
   if (parent_phi)
      progress |= ctn_nir_fixup_deref_modes_with_phi(b, deref, parent_phi);

   return progress;
}

bool
ctn_nir_fixup_deref_modes(nir_shader *shader)
{
   return nir_shader_instructions_pass(shader, ctn_nir_fixup_deref_modes_instr, nir_metadata_control_flow, NULL);
}

void
ctn_postprocess_nir(nir_shader *shader)
{
   NIR_PASS(_, shader, nir_lower_continue_constructs);
   NIR_PASS(_, shader, nir_lower_returns);

   /* need to fixup deref modes after inlining, before validating another time */
   nir_inline_functions(shader);
   ctn_nir_fixup_deref_modes(shader);
   nir_validate_shader(shader, "after inlining functions");

   nir_foreach_function_safe (func, shader) {
      if (!func->is_entrypoint && !func->is_exported)
         exec_node_remove(&func->node);
   }
   if (exec_list_is_empty(&shader->functions)) {
      fprintf(stderr, "ctn: warning: Compiled module is empty\n");
      return;
   }

   NIR_PASS(_, shader, nir_lower_global_vars_to_local);
   NIR_PASS(_, shader, nir_lower_indirect_derefs_to_if_else_trees, nir_var_function_temp | nir_var_mem_constant,
            256);

   /* This needs to run multiple times to resolve pointer chains.
    * nir_lower_vars_to_ssa and nir_opt_deref may set progress even if nothing
    * changed
    */
   for (uint32_t i = 0; i < 10; ++i) {
      NIR_PASS(_, shader, nir_lower_vars_to_ssa);
      NIR_PASS(_, shader, nir_opt_dce);
      NIR_PASS(_, shader, nir_opt_copy_prop);
      NIR_PASS(_, shader, ctn_nir_fixup_deref_modes);
      NIR_PASS(_, shader, nir_opt_deref);
   }

   NIR_PASS(_, shader, nir_fixup_deref_modes);
   NIR_PASS(_, shader, ctn_nir_fixup_deref_modes);
   NIR_PASS(_, shader, nir_opt_dead_write_vars);
   NIR_PASS(_, shader, nir_opt_constant_folding_unspecialized);
   nir_opt_peephole_select_options peephole_options = {
      .limit = 15,
   };
   NIR_PASS(_, shader, nir_opt_peephole_select, &peephole_options);
   NIR_PASS(_, shader, nir_opt_algebraic);
   NIR_PASS(_, shader, nir_opt_dce);
   NIR_PASS(_, shader, nir_opt_dead_cf);

   NIR_PASS(_, shader, nir_lower_explicit_io, nir_var_mem_constant, nir_address_format_32bit_offset_as_64bit);
   NIR_PASS(_, shader, nir_remove_dead_variables, nir_var_mem_constant, NULL);

   NIR_PASS(_, shader, ctn_nir_convert_derefs_to_32bit);
   NIR_PASS(_, shader, nir_opt_cse);
   nir_validate_shader(shader, "after postprocessing");
}
