/*
 * Copyright © 2025 Imagination Technologies Ltd.
 * Copyright (C) 2020-2021 Collabora, Ltd.
 * Copyright © 2020 Valve Corporation
 * Copyright 2026 LunarG, Inc.
 * Copyright 2026 Google LLC
 * SPDX-License-Identifier: MIT
 */
#include "kk_shader.h"

#include "kosmickrisp/compiler/nir_to_msl.h"
#include "kk_cmd_buffer.h"

#include "compiler/nir/nir.h"
#include "compiler/nir/nir_builder.h"

static int
standin_index_for_handle(const nir_intrinsic_instr *handle_intr)
{
   enum glsl_sampler_dim dim = nir_intrinsic_image_dim(handle_intr);
   bool is_array = nir_intrinsic_image_array(handle_intr);

   if (handle_intr->intrinsic == nir_intrinsic_load_depth_texture_kk) {
      switch (dim) {
      case GLSL_SAMPLER_DIM_2D:
         return is_array ? KK_NULL_TEX_DEPTH_2D_ARRAY : KK_NULL_TEX_DEPTH_2D;
      case GLSL_SAMPLER_DIM_CUBE:
         return is_array ? KK_NULL_TEX_DEPTH_CUBE_ARRAY
                         : KK_NULL_TEX_DEPTH_CUBE;
      case GLSL_SAMPLER_DIM_MS:
         return is_array ? -1 : KK_NULL_TEX_DEPTH_2D_MS;
      default:
         return -1;
      }
   }

   if (handle_intr->intrinsic != nir_intrinsic_load_texture_handle_kk)
      return -1;

   enum msl_tex_access_flag access = nir_intrinsic_flags(handle_intr);
   if ((access == MSL_ACCESS_WRITE || access == MSL_ACCESS_READ_WRITE) &&
       (dim == GLSL_SAMPLER_DIM_CUBE || dim == GLSL_SAMPLER_DIM_MS))
      return -1;

   int sc = -1;
   switch (nir_intrinsic_dest_type(handle_intr)) {
   case nir_type_float16:
   case nir_type_float32:
      sc = 0;
      break;
   case nir_type_int16:
   case nir_type_int32:
      sc = 1;
      break;
   case nir_type_uint16:
   case nir_type_uint32:
      sc = 2;
      break;
   default:
      return -1;
   }

   switch (dim) {
   case GLSL_SAMPLER_DIM_2D:
      return (is_array ? KK_NULL_TEX_2D_ARRAY_FLOAT : KK_NULL_TEX_2D_FLOAT) +
             sc;
   case GLSL_SAMPLER_DIM_3D:
      return is_array ? -1 : (KK_NULL_TEX_3D_FLOAT + sc);
   case GLSL_SAMPLER_DIM_CUBE:
      return (is_array ? KK_NULL_TEX_CUBE_ARRAY_FLOAT
                       : KK_NULL_TEX_CUBE_FLOAT) +
             sc;
   case GLSL_SAMPLER_DIM_MS:
      return (is_array ? KK_NULL_TEX_2D_MS_ARRAY_FLOAT
                       : KK_NULL_TEX_2D_MS_FLOAT) +
             sc;
   case GLSL_SAMPLER_DIM_BUF:
      return is_array ? -1 : (KK_NULL_TEX_BUFFER_FLOAT + sc);
   default:
      return -1;
   }
}

static bool
lower_read_or_query(nir_builder *b, nir_instr *instr, nir_src *handle_src,
                    nir_def *def)
{
   nir_instr *parent = nir_def_instr(handle_src->ssa);
   if (parent->type != nir_instr_type_intrinsic)
      return false;

   nir_intrinsic_instr *handle_intr = nir_instr_as_intrinsic(parent);
   int slot = standin_index_for_handle(handle_intr);
   if (slot < 0)
      return false;

   b->cursor = nir_before_instr(instr);

   nir_def *orig_addr = handle_intr->src[0].ssa;
   nir_def *rid = nir_build_load_global_constant(
      b, 1, 64, orig_addr, .align_mul = 8, .access = ACCESS_CAN_SPECULATE);
   nir_def *is_null = nir_ieq_imm(b, rid, 0);

   nir_def *root = nir_load_buffer_ptr_kk(b, 1, 64, .binding = 0);
   nir_def *table_base = nir_build_load_global_constant(
      b, 1, 64,
      nir_iadd_imm(b, root,
                   offsetof(struct kk_root_descriptor_table, null_textures)),
      .align_mul = 8, .access = ACCESS_CAN_SPECULATE);
   nir_def *standin_addr =
      nir_iadd_imm(b, table_base, (uint64_t)slot * sizeof(uint64_t));
   nir_def *safe_addr = nir_bcsel(b, is_null, standin_addr, orig_addr);

   nir_intrinsic_instr *clone =
      nir_instr_as_intrinsic(nir_instr_clone(b->shader, &handle_intr->instr));
   clone->src[0] = nir_src_for_ssa(safe_addr);
   nir_builder_instr_insert(b, &clone->instr);
   nir_src_rewrite(handle_src, &clone->def);

   b->cursor = nir_after_instr(instr);
   nir_def *zero = nir_imm_zero(b, def->num_components, def->bit_size);
   nir_def *masked = nir_bcsel(b, is_null, zero, def);
   nir_def_rewrite_uses_after(def, masked);

   return true;
}

static nir_def *
tex_handle_to_resource_id(nir_builder *b, nir_def *handle)
{
   /* Work backwards from the handle to the descriptor address it was loaded
    * from, and load the plain resource ID */
   const nir_instr *instr = nir_def_instr_const(handle);
   nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
   return nir_load_global_constant(b, 1, 64, intr->src[0].ssa);
}

static bool
try_hoist_fence_into_prev_if(nir_intrinsic_instr *fence_intr)
{
   nir_instr *instr = &fence_intr->instr;
   if (instr != nir_block_first_instr(instr->block))
      return false;

   nir_cf_node *prev = nir_cf_node_prev(&instr->block->cf_node);
   if (!prev || prev->type != nir_cf_node_if)
      return false;

   nir_if *nif = nir_cf_node_as_if(prev);
   nir_block *then_block = nir_if_last_then_block(nif);
   nir_instr *last = nir_block_last_instr(then_block);
   if (!last || last->type != nir_instr_type_intrinsic)
      return false;

   nir_intrinsic_instr *prev_intr = nir_instr_as_intrinsic(last);
   switch (prev_intr->intrinsic) {
   case nir_intrinsic_bindless_image_store:
   case nir_intrinsic_bindless_image_atomic:
   case nir_intrinsic_bindless_image_atomic_swap:
      if (prev_intr->src[0].ssa != fence_intr->src[0].ssa)
         return false;
      nir_instr_remove(instr);
      nir_instr_insert(nir_after_block(then_block), instr);
      return true;
   default:
      return false;
   }
}

static bool
lower(nir_builder *b, nir_instr *instr, UNUSED void *data)
{
   if (instr->type == nir_instr_type_intrinsic &&
       nir_instr_as_intrinsic(instr)->intrinsic ==
          nir_intrinsic_bindless_image_fence_kk &&
       try_hoist_fence_into_prev_if(nir_instr_as_intrinsic(instr)))
      return true;

   b->cursor = nir_before_instr(instr);

   nir_def *def = NULL;
   nir_src *read_handle_src = NULL;
   nir_def *handle = NULL;

   if (instr->type == nir_instr_type_intrinsic) {
      nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
      switch (intr->intrinsic) {
      case nir_intrinsic_bindless_image_load:
      case nir_intrinsic_bindless_image_size:
      case nir_intrinsic_bindless_image_samples:
      case nir_intrinsic_bindless_image_levels:
         def = &intr->def;
         read_handle_src = &intr->src[0];
         handle = intr->src[0].ssa;
         break;

      case nir_intrinsic_bindless_image_sparse_load:
      case nir_intrinsic_bindless_image_store:
      case nir_intrinsic_bindless_image_atomic:
      case nir_intrinsic_bindless_image_atomic_swap:
      case nir_intrinsic_bindless_image_fence_kk:
         if (nir_intrinsic_infos[intr->intrinsic].has_dest)
            def = &intr->def;

         handle = intr->src[0].ssa;
         break;

      default:
         break;
      }
   } else if (instr->type == nir_instr_type_tex) {
      nir_tex_instr *tex = nir_instr_as_tex(instr);
      def = &tex->def;

      int idx = nir_tex_instr_src_index(tex, nir_tex_src_texture_handle);
      if (idx >= 0) {
         handle = tex->src[idx].src.ssa;
         if (!tex->is_sparse)
            read_handle_src = &tex->src[idx].src;
      }
   }

   if (!handle)
      return false;

   if (read_handle_src && def &&
       lower_read_or_query(b, instr, read_handle_src, def))
      return true;

   nir_def *resource_id = tex_handle_to_resource_id(b, handle);
   nir_def *is_null = nir_ieq_imm(b, resource_id, 0);

   nir_def *zero = NULL;
   nir_if *nif = nir_push_if(b, nir_inot(b, is_null));
   nir_instr_remove(instr);
   nir_builder_instr_insert(b, instr);
   if (def) {
      nir_push_else(b, nif);
      zero = nir_imm_zero(b, def->num_components, def->bit_size);
   }
   nir_pop_if(b, nif);

   if (def) {
      nir_def *phi = nir_if_phi(b, def, zero);

      /* We can't use nir_def_rewrite_uses_after on phis, so use the global
       * version and fixup the phi manually
       */
      nir_def_rewrite_uses(def, phi);

      nir_instr *phi_instr = nir_def_instr(phi);
      nir_phi_instr *phi_as_phi = nir_instr_as_phi(phi_instr);
      nir_phi_src *phi_src =
         nir_phi_get_src_from_block(phi_as_phi, instr->block);
      nir_src_rewrite(&phi_src->src, def);
   }

   return true;
}

bool
kk_nir_lower_null_images(nir_shader *shader)
{
   return nir_shader_instructions_pass(shader, lower, nir_metadata_none, NULL);
}
