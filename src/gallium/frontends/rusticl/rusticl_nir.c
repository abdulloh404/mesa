/*
 * Copyright 2022 Red Hat.
 *
 * SPDX-License-Identifier: MIT
 */

#include "CL/cl.h"

#include "nir.h"
#include "nir_builder.h"

#include "rusticl_nir.h"

static bool
rusticl_lower_intrinsics_filter(const nir_instr* instr, const void* state)
{
   return instr->type == nir_instr_type_intrinsic;
}

static nir_def*
rusticl_lower_intrinsics_instr(
   nir_builder *b,
   nir_instr *instr,
   void* _state
) {
   nir_intrinsic_instr *intrins = nir_instr_as_intrinsic(instr);
   struct rusticl_lower_state *state = _state;

   switch (intrins->intrinsic) {
   case nir_intrinsic_image_deref_format:
   case nir_intrinsic_image_deref_order: {
      int32_t offset;
      nir_deref_instr *deref;
      nir_def *val;
      nir_variable *var;

      if (intrins->intrinsic == nir_intrinsic_image_deref_format) {
         offset = CL_SNORM_INT8;
         var = nir_find_variable_with_location(b->shader, nir_var_uniform, state->format_arr_loc);
      } else {
         offset = CL_R;
         var = nir_find_variable_with_location(b->shader, nir_var_uniform, state->order_arr_loc);
      }

      val = intrins->src[0].ssa;

      if (nir_def_is_deref(val)) {
         nir_deref_instr *deref = nir_def_as_deref(val);
         nir_variable *var = nir_deref_instr_get_variable(deref);
         assert(var);
         val = nir_imm_intN_t(b, var->data.binding, val->bit_size);
      }

      // we put write images after read images
      if (glsl_type_is_image(var->type)) {
         val = nir_iadd_imm(b, val, b->shader->info.num_textures);
      }

      deref = nir_build_deref_var(b, var);
      deref = nir_build_deref_array(b, deref, val);
      val = nir_u2uN(b, nir_load_deref(b, deref), 32);

      // we have to fix up the value base
      val = nir_iadd_imm(b, val, -offset);

      return val;
   }
   case nir_intrinsic_load_global_invocation_id:
      if (intrins->def.bit_size == 64)
         return nir_u2u64(b, nir_load_global_invocation_id(b, 32));
      return NULL;
   case nir_intrinsic_load_base_global_invocation_id:
      return nir_load_var(b, nir_find_variable_with_location(b->shader, nir_var_uniform, state->base_global_invoc_id_loc));
   case nir_intrinsic_load_base_workgroup_id:
      return nir_load_var(b, nir_find_variable_with_location(b->shader, nir_var_uniform, state->base_workgroup_id_loc));
   case nir_intrinsic_load_global_size:
      return nir_load_var(b, nir_find_variable_with_location(b->shader, nir_var_uniform, state->global_size_loc));
   case nir_intrinsic_load_num_workgroups:
      return nir_load_var(b, nir_find_variable_with_location(b->shader, nir_var_uniform, state->num_workgroups_loc));
   case nir_intrinsic_load_constant_base_ptr:
      return nir_load_var(b, nir_find_variable_with_location(b->shader, nir_var_uniform, state->const_buf_loc));
   case nir_intrinsic_load_printf_buffer_address:
      return nir_load_var(b, nir_find_variable_with_location(b->shader, nir_var_uniform, state->printf_buf_loc));
   case nir_intrinsic_load_work_dim:
      assert(nir_find_variable_with_location(b->shader, nir_var_uniform, state->work_dim_loc));
      return nir_u2uN(b, nir_load_var(b, nir_find_variable_with_location(b->shader, nir_var_uniform, state->work_dim_loc)),
                  intrins->def.bit_size);
   default:
      return NULL;
   }
}

bool
rusticl_lower_intrinsics(nir_shader *nir, struct rusticl_lower_state* state)
{
   return nir_shader_lower_instructions(
      nir,
      rusticl_lower_intrinsics_filter,
      rusticl_lower_intrinsics_instr,
      state
   );
}

static bool
rusticl_lower_input_instr(struct nir_builder *b, nir_intrinsic_instr *intrins, void *_)
{
   switch (intrins->intrinsic) {
   case nir_intrinsic_load_kernel_input: {
      b->cursor = nir_after_instr(&intrins->instr);

      nir_def *ubo_idx = nir_imm_int(b, 0);
      nir_def *uniform_offset = intrins->src[0].ssa;

      assert(intrins->def.bit_size >= 8);
      nir_def *load_result =
         nir_load_ubo(b, intrins->num_components, intrins->def.bit_size,
                         ubo_idx, nir_iadd_imm(b, uniform_offset, nir_intrinsic_base(intrins)));

      nir_intrinsic_instr *load = nir_def_as_intrinsic(load_result);

      nir_intrinsic_set_align_mul(load, nir_intrinsic_align_mul(intrins));
      nir_intrinsic_set_align_offset(load, nir_intrinsic_align_offset(intrins));
      nir_intrinsic_set_range_base(load, nir_intrinsic_base(intrins));
      nir_intrinsic_set_range(load, nir_intrinsic_range(intrins));

      nir_def_replace(&intrins->def, load_result);
      return true;
   }
   case nir_intrinsic_load_ubo: {
      b->cursor = nir_before_instr(&intrins->instr);
      nir_def *new_index = nir_iadd_imm(b, intrins->src[0].ssa, 1);
      nir_src_rewrite(&intrins->src[0], new_index);
      return true;
   }
   default:
      return false;
   }
}

bool
rusticl_lower_inputs(nir_shader *shader)
{
   bool progress = false;

   assert(!shader->info.first_ubo_is_default_ubo);

   progress = nir_shader_intrinsics_pass(
      shader,
      rusticl_lower_input_instr,
      nir_metadata_control_flow,
      NULL
   );

   nir_foreach_variable_with_modes(var, shader, nir_var_mem_ubo) {
      var->data.binding++;
      var->data.driver_location++;
   }
   shader->info.num_ubos++;

   if (shader->num_uniforms > 0) {
      const struct glsl_type *type = glsl_array_type(glsl_uint8_t_type(), shader->num_uniforms, 1);
      nir_variable *ubo = nir_variable_create(shader, nir_var_mem_ubo, type, "kernel_input");
      ubo->data.location = -1;
      ubo->data.driver_location = 0;
      ubo->data.binding = 0;
      ubo->data.explicit_binding = 1;
   }

   shader->info.first_ubo_is_default_ubo = true;
   return progress;
}

struct promote_constant_state
{
   uint32_t max_ubos;
   uint32_t max_ubo_size;
   uint32_t curr_ubo;
};

typedef struct ubo_ref
{
   nir_def *index;
   nir_def *address;
} ubo_ref;

static struct ubo_ref
try_promote_and_fix_address(nir_builder *b, struct promote_constant_state *state, nir_instr *use)
{
   struct ubo_ref ref = {};

   switch (use->type) {
   case nir_instr_type_alu: {
      nir_alu_instr *alu = nir_instr_as_alu(use);
      if (alu->op != nir_op_iadd)
         return ref;

      /* It should be impossible to get vectored addresses? */
      if (alu->def.num_components != 1)
         return ref;

      int src = 1;
      ubo_ref new_ref = try_promote_and_fix_address(b, state, nir_def_instr(alu->src[0].src.ssa));
      if (!new_ref.index) {
         src = 0;
         new_ref = try_promote_and_fix_address(b, state, nir_def_instr(alu->src[1].src.ssa));
      }
      if (!new_ref.index)
         return ref;

      b->cursor = nir_after_instr(use);
      ref.index = new_ref.index;
      ref.address = nir_iadd(b, new_ref.address, nir_u2u32(b, alu->src[src].src.ssa));
      return ref;
   }
   case nir_instr_type_intrinsic: {
      nir_intrinsic_instr *intrins = nir_instr_as_intrinsic(use);
      if (intrins->intrinsic != nir_intrinsic_load_deref)
         return ref;

      nir_deref_instr *deref = nir_src_as_deref(intrins->src[0]);
      if (deref->deref_type != nir_deref_type_var)
         return ref;

      nir_variable *var = deref->var;
      if (var->data.mode != nir_var_uniform)
         return ref;

      nir_variable *ubo = nir_find_variable_with_location(
         b->shader, nir_var_mem_ubo, var->data.location
      );

      if (!ubo) {
         if (state->curr_ubo >= state->max_ubos)
            return ref;

         const glsl_type *type = glsl_array_type(glsl_uint8_t_type(), state->max_ubo_size, 1);
         ubo = nir_variable_create(b->shader, nir_var_mem_ubo, type, NULL);
         ubo->data.location = var->data.location;
         ubo->data.binding = state->curr_ubo++;
         ubo->data.driver_location = ubo->data.binding;
         b->shader->info.num_ubos++;
      }

      b->cursor = nir_after_instr(use);
      ref.index = nir_imm_int(b, ubo->data.binding);
      ref.address = nir_imm_zero(b, 1, 32);
      return ref;
   }
   default:
      return ref;
   }
}

static bool
rusticl_promote_constant_cb(struct nir_builder *b, nir_intrinsic_instr *intrins, void *_state)
{
   if (intrins->intrinsic != nir_intrinsic_load_global_constant)
      return false;

   struct promote_constant_state *state = _state;
   ubo_ref new_ref = try_promote_and_fix_address(b, state, nir_def_instr(intrins->src[0].ssa));
   if (!new_ref.index)
      return false;

   b->cursor = nir_before_instr(&intrins->instr);
   nir_def *new_load = nir_load_ubo(b,
      intrins->def.num_components, intrins->def.bit_size,
      new_ref.index, new_ref.address
   );

   nir_intrinsic_instr *load_ubo = nir_def_as_intrinsic(new_load);
   nir_intrinsic_copy_const_indices(load_ubo, intrins);
   nir_intrinsic_set_range(load_ubo, state->max_ubo_size);

   nir_def_rewrite_uses(&intrins->def, new_load);

   /* Let's clean up here so we don't have to go through opt loops and the entire chains should be
    * dead anyway in most cases */
   nir_instr_free_and_dce(&intrins->instr);
   return true;
}

bool
rusticl_promote_constant_to_ubo(nir_shader *nir, uint32_t max_ubos, uint32_t max_ubo_size)
{
   struct promote_constant_state state = {
      .max_ubos = max_ubos,
      .max_ubo_size = max_ubo_size,
      .curr_ubo = 0,
   };

   return nir_shader_intrinsics_pass(
      nir,
      rusticl_promote_constant_cb,
      nir_metadata_control_flow,
      &state
   );
}
