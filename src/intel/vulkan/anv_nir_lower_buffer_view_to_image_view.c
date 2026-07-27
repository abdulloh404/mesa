/* Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "anv_nir.h"

#include "nir/nir_builder.h"
#include "nir/nir_builtin_builder.h"

/* This pass implements larger buffer view support by using image view instead
 * of buffer view, working around the HW limit of the HW of (1 << 27).
 */
static bool
lower_buffer_view_to_image_view(nir_builder *b,
                                nir_intrinsic_instr *intrin,
                                void *data)
{
   switch (intrin->intrinsic) {
   case nir_intrinsic_image_deref_load:
   case nir_intrinsic_image_deref_store:
   case nir_intrinsic_image_deref_atomic:
   case nir_intrinsic_image_deref_atomic_swap:
   case nir_intrinsic_image_deref_sparse_load:
      break;

   default:
      return false;
   }

   if (nir_intrinsic_image_dim(intrin) != GLSL_SAMPLER_DIM_BUF)
      return false;

   b->cursor = nir_before_instr(&intrin->instr);

   nir_def *deref = intrin->src[0].ssa;
   nir_def *offset = nir_channel(b, intrin->src[1].ssa, 0);

   nir_def *buf_size =
      nir_image_deref_load_param_intel(
         b, 1, 32, deref, .base = ISL_SURF_PARAM_SOFTWARE_SIZE);

   nir_def *is_oob = nir_ige(b, offset, buf_size);

   /* Reposition offset 0 for OOB */
   offset = nir_bcsel(b, is_oob, nir_imm_int(b, 0), offset);

   nir_def *z = nir_udiv_imm(b, offset, 16384 * 16384);
   nir_def *in_plane_offset = nir_isub(b, offset, nir_imul_imm(b, z, 16384 * 16384));
   nir_def *y = nir_udiv_imm(b, in_plane_offset, 16384);
   nir_def *x = nir_umod_imm(b, in_plane_offset, 16384);

   const struct intel_device_info *devinfo = data;
   const bool use_jay = intel_use_jay(devinfo, b->shader->info.stage);

   /* Leave the last component as undef to workaround BRW's broken handling on
    * convergent/constant values, turning it into a constant would break lots
    * of tests like :
    *
    *   dEQP-VK.api.buffer_view.access.storage_texel_buffer.r16g16b16a16_uint
    */
   nir_def *img_coord = nir_vec4(b, x, y, z,
                                 use_jay ?
                                 nir_b2i32(b, is_oob) :
                                 nir_undef(b, 1, x->bit_size));

   nir_src_rewrite(&intrin->src[1], img_coord);
   nir_intrinsic_set_image_dim(intrin, GLSL_SAMPLER_DIM_2D);
   nir_intrinsic_set_image_array(intrin, true);

   if (!use_jay) {
      if (nir_intrinsic_infos[intrin->intrinsic].has_dest) {
         /* Return 0 if OOB */
         b->cursor = nir_after_instr(&intrin->instr);
         nir_def *new_val = nir_bcsel(b, is_oob,
                                      nir_imm_zero(b,
                                                   intrin->def.num_components,
                                                   intrin->def.bit_size),
                                      &intrin->def);
         nir_def_rewrite_uses_after_instr(&intrin->def,
                                          new_val, nir_def_instr(new_val));
      } else {
         /* Wrap the store if OOB */
         b->cursor = nir_instr_remove(&intrin->instr);
         nir_push_if(b, nir_inot(b, is_oob));
         {
            nir_builder_instr_insert(b, &intrin->instr);
         }
         nir_pop_if(b, NULL);
      }
   }

   return true;
}

bool
anv_nir_lower_buffer_view_to_image_view(nir_shader *nir,
                                        const struct intel_device_info *devinfo)
{
   return nir_shader_intrinsics_pass(nir,
                                     lower_buffer_view_to_image_view,
                                     intel_use_jay(devinfo, nir->info.stage) ?
                                     nir_metadata_control_flow : nir_metadata_none,
                                     (void *)devinfo);
}
