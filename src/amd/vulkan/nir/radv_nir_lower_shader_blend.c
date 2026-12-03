/*
 * Copyright © 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "nir/nir.h"
#include "nir/nir_builder.h"
#include "nir/nir_lower_blend.h"
#include "radv_constants.h"
#include "radv_nir.h"
#include "radv_shader.h"
#include "radv_shader_args.h"

#define GET_PARAM(params, field)                                                                                       \
   nir_ubfe_imm(b, params, SHADER_BLEND_##field##__SHIFT, util_bitcount(SHADER_BLEND_##field##__MASK))
#define TEST_PARAM(params, field)                                                                                      \
   nir_test_mask(b, params, SHADER_BLEND_##field##__MASK << SHADER_BLEND_##field##__SHIFT)

struct shader_blend_output {
   nir_intrinsic_instr *stores[4];
   unsigned num_stores;
};

/* Load the destination color of the current sample, like a subpass input attachment. */
static nir_def *
load_dst_color(nir_builder *b, unsigned location, nir_def *params, bool msaa, bool use_fmask)
{
   const unsigned desc_offset = RADV_SHADER_BLEND_DESC_OFFSET + location * RADV_SHADER_BLEND_DESC_SIZE;
   nir_def *zero = nir_imm_int(b, 0);
   nir_def *pixel_coord = nir_u2u32(b, nir_load_pixel_coord(b));
   nir_def *coords = nir_vec4(b, nir_channel(b, pixel_coord, 0), nir_channel(b, pixel_coord, 1), nir_load_layer_id(b),
                              nir_undef(b, 1, 32));
   nir_def *desc = nir_load_shader_blend_amd(b, 8, .base = desc_offset);
   nir_def *ms_color, *color;

   if (!msaa) {
      return nir_bindless_image_load(b, 4, 32, desc, coords, zero, zero, .image_dim = GLSL_SAMPLER_DIM_2D,
                                     .image_array = true, .access = ACCESS_CAN_REORDER, .dest_type = nir_type_float32);
   }

   nir_push_if(b, TEST_PARAM(params, MSAA));
   {
      nir_def *sample_id = nir_load_sample_id(b);

      if (use_fmask) {
         nir_def *fmask_desc = nir_load_shader_blend_amd(b, 8, .base = desc_offset + RADV_SHADER_BLEND_FMASK_OFFSET);
         nir_def *fmask = nir_bindless_image_fragment_mask_load_amd(
            b, fmask_desc, coords, .image_dim = GLSL_SAMPLER_DIM_MS, .image_array = true, .access = ACCESS_CAN_REORDER);

         /* Use the identity mapping if the image doesn't have FMASK, like ACO does for
          * fragment_mask_fetch_amd.
          */
         fmask = nir_bcsel(b, nir_ine_imm(b, nir_channel(b, fmask_desc, 1), 0), fmask, nir_imm_int(b, 0x76543210));

         sample_id = nir_ubfe(b, fmask, nir_ishl_imm(b, sample_id, 2), nir_imm_int(b, 3));
      }

      ms_color =
         nir_bindless_image_load(b, 4, 32, desc, coords, sample_id, zero, .image_dim = GLSL_SAMPLER_DIM_MS,
                                 .image_array = true, .access = ACCESS_CAN_REORDER, .dest_type = nir_type_float32);
   }
   nir_push_else(b, NULL);
   {
      color = nir_bindless_image_load(b, 4, 32, desc, coords, zero, zero, .image_dim = GLSL_SAMPLER_DIM_2D,
                                      .image_array = true, .access = ACCESS_CAN_REORDER, .dest_type = nir_type_float32);
   }
   nir_pop_if(b, NULL);

   return nir_if_phi(b, ms_color, color);
}

/* Clamp the source color to the range of fixed-point color attachments before blending, like
 * nir_lower_blend. The format is only known at draw time when the fragment shader is compiled
 * without the blend state.
 */
static nir_def *
clamp_src_color(nir_builder *b, nir_def *color, nir_def *params, const struct radv_graphics_state_key *gfx_state,
                unsigned location)
{
   nir_def *is_unorm, *is_snorm;

   if (gfx_state->ps.shader_blend.dynamic) {
      is_unorm = TEST_PARAM(params, COLOR_IS_UNORM);
      is_snorm = TEST_PARAM(params, COLOR_IS_SNORM);
   } else {
      is_unorm = nir_imm_bool(b, gfx_state->ps.shader_blend.color_is_unorm & BITFIELD_BIT(location));
      is_snorm = nir_imm_bool(b, gfx_state->ps.shader_blend.color_is_snorm & BITFIELD_BIT(location));
   }

   nir_def *min =
      nir_bcsel(b, is_snorm, nir_imm_floatN_t(b, -1.0, color->bit_size), nir_imm_floatN_t(b, 0.0, color->bit_size));
   nir_def *clamped = nir_fclamp(b, color, min, nir_imm_floatN_t(b, 1.0, color->bit_size));

   return nir_bcsel(b, nir_ior(b, is_unorm, is_snorm), clamped, color);
}

static void
lower_shader_blend_output(nir_builder *b, const struct shader_blend_output *output, unsigned location,
                          const struct radv_graphics_state_key *gfx_state, bool use_fmask)
{
   nir_intrinsic_instr *last = output->stores[output->num_stores - 1];
   const unsigned bit_size = nir_src_bit_size(last->src[0]);

   /* Gather all components written to this location. Unwritten components are undefined. */
   nir_def *comps[4] = {NULL};

   for (unsigned i = 0; i < output->num_stores; i++) {
      nir_intrinsic_instr *store = output->stores[i];
      const unsigned component = nir_intrinsic_component(store);

      assert(nir_src_bit_size(store->src[0]) == bit_size);

      u_foreach_bit (c, nir_intrinsic_write_mask(store))
         comps[component + c] = nir_channel(b, store->src[0].ssa, c);
   }

   for (unsigned c = 0; c < 4; c++) {
      if (!comps[c])
         comps[c] = nir_undef(b, 1, bit_size);
   }

   nir_def *color = nir_vec(b, comps, 4);
   nir_def *params = nir_load_shader_blend_amd(b, 1, .base = location * 4);

   /* Color attachments are single-sampled if the rasterization is. */
   const bool msaa = gfx_state->dynamic_rasterization_samples || gfx_state->ms.rasterization_samples > 1;
   nir_def *enable, *blended;

   if (gfx_state->ps.shader_blend.dynamic || (gfx_state->ps.shader_blend.dynamic_enable & BITFIELD_BIT(location)))
      enable = TEST_PARAM(params, ENABLE);
   else
      enable = nir_imm_true(b);

   nir_push_if(b, enable);

   nir_def *src = clamp_src_color(b, color, params, gfx_state, location);
   nir_def *dst = load_dst_color(b, location, params, msaa, use_fmask);

   if (gfx_state->ps.shader_blend.dynamic) {
      blended = nir_blend_advanced_dynamic(b, src, dst, GET_PARAM(params, MODE), TEST_PARAM(params, SRC_PREMULTIPLIED),
                                           TEST_PARAM(params, DST_PREMULTIPLIED), GET_PARAM(params, OVERLAP));

      /* VkColorBlendAdvancedEXT::clampResults */
      blended = nir_bcsel(b, TEST_PARAM(params, CLAMP_RESULTS), nir_fsat(b, blended), blended);
   } else {
      nir_lower_blend_options options = {0};

      options.rt[0].advanced_blend = true;
      options.rt[0].blend_mode = gfx_state->ps.shader_blend.mode[location];
      options.rt[0].src_premultiplied = gfx_state->ps.shader_blend.src_premultiplied & BITFIELD_BIT(location);
      options.rt[0].dst_premultiplied = gfx_state->ps.shader_blend.dst_premultiplied & BITFIELD_BIT(location);
      options.rt[0].overlap = gfx_state->ps.shader_blend.overlap[location];

      blended = nir_blend_advanced(b, &options, 0, src, dst);
   }

   nir_pop_if(b, NULL);
   blended = nir_if_phi(b, blended, color);

   /* Replace all stores by scalar stores of the new color, like nir_lower_io_to_scalar. */
   nir_io_semantics sem = nir_intrinsic_io_semantics(last);
   sem.num_slots = 1;

   for (unsigned c = 0; c < 4; c++) {
      nir_store_output(b, nir_channel(b, blended, c), nir_imm_int(b, 0), .base = nir_intrinsic_base(last),
                       .component = c, .write_mask = 0x1, .src_type = nir_intrinsic_src_type(last),
                       .io_semantics = sem);
   }

   for (unsigned i = 0; i < output->num_stores; i++)
      nir_instr_remove(&output->stores[i]->instr);
}

/* Lower advanced blend operations to framebuffer fetch and shader math. This must be done after
 * the alpha of smooth lines is computed.
 */
bool
radv_nir_lower_shader_blend(nir_shader *shader, const struct radv_graphics_state_key *gfx_state, bool use_fmask)
{
   const uint8_t blend_mask =
      gfx_state->ps.shader_blend.dynamic ? BITFIELD_MASK(MAX_RTS) : gfx_state->ps.shader_blend.mask;

   if (!blend_mask)
      return false;

   nir_function_impl *impl = nir_shader_get_entrypoint(shader);
   struct shader_blend_output outputs[MAX_RTS] = {0};

   nir_foreach_block (block, impl) {
      nir_foreach_instr (instr, block) {
         if (instr->type != nir_instr_type_intrinsic)
            continue;

         nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
         if (intrin->intrinsic != nir_intrinsic_store_output)
            continue;

         const nir_io_semantics sem = nir_intrinsic_io_semantics(intrin);

         /* Integer color attachments don't support blending. */
         if (sem.location < FRAG_RESULT_DATA0 || sem.dual_source_blend_index ||
             nir_alu_type_get_base_type(nir_intrinsic_src_type(intrin)) != nir_type_float)
            continue;

         const unsigned location = sem.location - FRAG_RESULT_DATA0;
         if (!(blend_mask & BITFIELD_BIT(location)))
            continue;

         /* nir_lower_io_vars_to_temporaries() moved all output stores to the end. */
         assert(block == nir_impl_last_block(impl));

         struct shader_blend_output *output = &outputs[location];
         assert(output->num_stores < ARRAY_SIZE(output->stores));
         output->stores[output->num_stores++] = intrin;
      }
   }

   bool progress = false;

   for (unsigned location = 0; location < MAX_RTS; location++) {
      const struct shader_blend_output *output = &outputs[location];

      if (!output->num_stores)
         continue;

      nir_builder b = nir_builder_at(nir_after_instr(&output->stores[output->num_stores - 1]->instr));
      lower_shader_blend_output(&b, output, location, gfx_state, use_fmask);
      progress = true;
   }

   /* Blending is done per sample. */
   if (progress && (gfx_state->dynamic_rasterization_samples || gfx_state->ms.rasterization_samples > 1))
      shader->info.fs.uses_sample_shading = true;

   return nir_progress(progress, impl, nir_metadata_none);
}
