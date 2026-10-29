/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include "nir_builder.h"

#include "radv_nir.h"
#include "radv_nvx.h"

struct lower_ptx_state {
   bool use_64bit_texturing;
};

static nir_def *
load_push_u64(nir_builder *b, unsigned offset)
{
   return nir_load_push_constant(b, 1, 64, nir_imm_int(b, offset), .base = 0, .range = sizeof(struct radv_nvx_push));
}

static nir_def *
handle_to_address(nir_builder *b, const struct lower_ptx_state *state, nir_def *handle)
{
   if (state->use_64bit_texturing)
      return nir_u2u64(b, handle);

   nir_def *index = nir_u2u64(b, nir_u2u32(b, handle));
   nir_def *pool = load_push_u64(b, offsetof(struct radv_nvx_push, pool_va));
   return nir_iadd(b, pool, nir_imul_imm(b, index, sizeof(struct radv_nvx_slot)));
}

static nir_def *
load_image_desc(nir_builder *b, nir_def *slot, unsigned offset)
{
   return nir_build_load_global_constant(b, 8, 32, nir_iadd_imm(b, slot, offset), .align_mul = 32);
}

static nir_def *
load_sampler_desc(nir_builder *b, nir_def *slot)
{
   nir_def *addr = nir_iadd_imm(b, slot, offsetof(struct radv_nvx_slot, sampler_desc));
   return nir_build_load_global_constant(b, 4, 32, addr, .align_mul = 16);
}

static bool
is_raw_handle(nir_def *def)
{
   return def->num_components == 1 && (def->bit_size == 64 || def->bit_size == 32);
}

static bool
lower_tex(nir_builder *b, nir_tex_instr *tex, const struct lower_ptx_state *state)
{
   int tex_idx = nir_tex_instr_src_index(tex, nir_tex_src_texture_handle);
   if (tex_idx < 0 || !is_raw_handle(tex->src[tex_idx].src.ssa))
      return false;

   b->cursor = nir_before_instr(&tex->instr);
   nir_def *slot = handle_to_address(b, state, tex->src[tex_idx].src.ssa);
   nir_src_rewrite(&tex->src[tex_idx].src, load_image_desc(b, slot, offsetof(struct radv_nvx_slot, image_desc)));

   int samp_idx = nir_tex_instr_src_index(tex, nir_tex_src_sampler_handle);
   if (samp_idx >= 0)
      nir_src_rewrite(&tex->src[samp_idx].src, load_sampler_desc(b, slot));
   return true;
}

static bool
lower_intrin(nir_builder *b, nir_intrinsic_instr *intrin, const struct lower_ptx_state *state)
{
   switch (intrin->intrinsic) {
   case nir_intrinsic_load_kernel_input: {
      b->cursor = nir_before_instr(&intrin->instr);
      nir_def *kernarg = load_push_u64(b, offsetof(struct radv_nvx_push, kernarg_va));
      nir_def *offset = nir_u2u64(b, intrin->src[0].ssa);
      nir_def *addr = nir_iadd(b, kernarg, offset);
      unsigned align = MIN2(nir_intrinsic_align_mul(intrin), 16);
      nir_def *val = nir_build_load_global(b, intrin->def.num_components, intrin->def.bit_size, addr,
                                           .align_mul = align ? align : 4);
      nir_def_replace(&intrin->def, val);
      return true;
   }
   case nir_intrinsic_ptx_module_data_base: {
      b->cursor = nir_before_instr(&intrin->instr);
      nir_def_replace(&intrin->def, load_push_u64(b, offsetof(struct radv_nvx_push, module_data_va)));
      return true;
   }
   case nir_intrinsic_ptx_surface_log2_bpp: {
      b->cursor = nir_before_instr(&intrin->instr);
      nir_def *slot = handle_to_address(b, state, intrin->src[0].ssa);
      nir_def *addr = nir_iadd_imm(b, slot, offsetof(struct radv_nvx_slot, log2_bpp));
      nir_def *val = nir_build_load_global_constant(b, 1, 32, addr, .align_mul = 4);
      nir_def_replace(&intrin->def, val);
      return true;
   }
   case nir_intrinsic_bindless_image_load:
   case nir_intrinsic_bindless_image_store: {
      if (!is_raw_handle(intrin->src[0].ssa))
         return false;
      b->cursor = nir_before_instr(&intrin->instr);
      nir_intrinsic_instr *raw = nir_src_as_intrinsic(intrin->src[0]);
      nir_def *desc;
      if (raw && raw->intrinsic == nir_intrinsic_ptx_surface_raw_handle)
         desc =
            load_image_desc(b, handle_to_address(b, state, raw->src[0].ssa), offsetof(struct radv_nvx_slot, raw_desc));
      else
         desc = load_image_desc(b, handle_to_address(b, state, intrin->src[0].ssa),
                                offsetof(struct radv_nvx_slot, image_desc));
      nir_src_rewrite(&intrin->src[0], desc);
      return true;
   }
   default:
      return false;
   }
}

static bool
lower_instr(nir_builder *b, nir_instr *instr, void *data)
{
   const struct lower_ptx_state *state = data;
   if (instr->type == nir_instr_type_tex)
      return lower_tex(b, nir_instr_as_tex(instr), state);
   if (instr->type == nir_instr_type_intrinsic)
      return lower_intrin(b, nir_instr_as_intrinsic(instr), state);
   return false;
}

bool
radv_nir_lower_ptx(nir_shader *nir, bool use_64bit_texturing)
{
   struct lower_ptx_state state = {
      .use_64bit_texturing = use_64bit_texturing,
   };
   bool progress = false;

   assert(nir->info.stage == MESA_SHADER_KERNEL);

   NIR_PASS(progress, nir, nir_lower_explicit_io, nir_var_uniform, nir_address_format_32bit_offset_as_64bit);
   NIR_PASS(progress, nir, nir_shader_instructions_pass, lower_instr, nir_metadata_control_flow, &state);
   NIR_PASS(progress, nir, nir_opt_dce);
   NIR_PASS(progress, nir, nir_remove_dead_variables, nir_var_uniform, NULL);
   return progress;
}
