/*
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "kk_device.h"
#include "kk_physical_device.h"
#include "kk_shader.h"

#include "kosmickrisp/clc/kk_precompiled_shader.h"

#include "libkk_shaders.h"

#include "kosmickrisp/bridge/mtl_bridge.h"

#include "nir/nir.h"
#include "nir/nir_builder.h"

#include "kk_debug.h"

static VkResult
build_precompiled_shaders(struct kk_device *dev)
{
   struct kk_physical_device *pdev = kk_device_physical(dev);

   uint32_t i = 0u;
   for (; i < LIBKK_NUM_PROGRAMS; ++i) {
      const uint32_t *bin = libkk_AppleSilicon[i];
      const struct kk_precompiled_info *info = (void *)bin;
      const char *msl = (const char *)bin + sizeof(*info);

      mtl_library *library = mtl_new_library(
         dev->mtl_compiler_handle, msl, pdev->info.msl_version,
         MTL_MATH_MODE_FAST, MTL_MATH_FLOATING_POINT_FUNCTIONS_FAST);
      if (library == NULL)
         goto fail;

      struct kk_precompiled_shader *shader = &dev->precompiled_cache.shaders[i];

      /* TODO_KOSMICKRISP Do not hardcode the entrypoint */
      mtl_function_descriptor *function =
         mtl_new_library_function_descriptor(library, "main_entrypoint");
      uint32_t local_size_threads = info->workgroup_size[0] *
                                    info->workgroup_size[1] *
                                    info->workgroup_size[2];
      shader->pipeline = mtl_new_compute_pipeline_state(
         dev->mtl_compiler_handle, function, local_size_threads);
      mtl_release(function);
      mtl_release(library);

      if (!shader->pipeline)
         goto fail;

      memcpy(&shader->info, info, sizeof(*info));
   }

   return VK_SUCCESS;

fail:
   for (uint32_t j = 0u; j < i; ++j)
      mtl_release(dev->precompiled_cache.shaders[j].pipeline);
   return vk_error(dev, VK_ERROR_INVALID_SHADER_NV);
}

/* Fills an indirect command buffer from indirect draw commands inside the
 * render pass.  It runs as a rasterizer-disabled vertex shader with one
 * vertex per draw, from first_draw on.  The first one writes the execution
 * range, which is empty if all of these draws are past the draw count or
 * conditional rendering discards them.  Every vertex below the draw count
 * encodes its draw, or resets its command if the draw is empty.
 * kk_icb_gen_args_msl must match struct kk_icb_gen_args in kk_device.h, which
 * nothing checks.
 */
static const char kk_icb_gen_msl[] =
   "#include <metal_stdlib>\n"
   "using namespace metal;\n"
   "struct kk_icb_gen_args_msl {\n"
   "   command_buffer icb;\n"
   "   device const uint *count_ptr;\n"
   "   device const uint *indirect_data;\n"
   "   device uint2 *range_out;\n"
   "   device const void *index_buffer;\n"
   "   device const ulong *root_table;\n"
   "   device const ulong *sampler_table;\n"
   "   device const uchar *per_draw_static;\n"
   "   device uchar *per_draw_out;\n"
   "   device const uint *per_draw_tmpl;\n"
   "   device const uint *cond_ptr;\n"
   "   uint max_draws;\n"
   "   uint in_stride_el;\n"
   "   uint index_el_size_B;\n"
   "   uint prim_type;\n"
   "   uint per_draw_size_el;\n"
   "   uint cond_inverted;\n"
   "   uint first_draw;\n"
   "   uint num_draws;\n"
   "   uint first_command;\n"
   "   uint pad;\n"
   "};\n"
   "static inline uint eval_draw_count(device const kk_icb_gen_args_msl &a)\n"
   "{\n"
   "   if (a.cond_ptr) {\n"
   "      bool cond_val = (*a.cond_ptr != 0u);\n"
   "      if (a.cond_inverted) cond_val = !cond_val;\n"
   "      if (!cond_val) return 0u;\n"
   "   }\n"
   "   return min(*a.count_ptr, a.max_draws);\n"
   "}\n"
   "vertex void kk_icb_gen_vs(uint i [[vertex_id]],\n"
   "                          device const kk_icb_gen_args_msl &a [[buffer(0)]])\n"
   "{\n"
   "   uint actual_count = eval_draw_count(a);\n"
   "   if (i == a.first_draw) {\n"
   "      uint left = actual_count - min(actual_count, a.first_draw);\n"
   "      *a.range_out = uint2(a.first_command, min(left, a.num_draws));\n"
   "   }\n"
   "   if (i >= actual_count)\n"
   "      return;\n"
   "   render_command cmd(a.icb, a.first_command + i - a.first_draw);\n"
   "   device const uint *d = a.indirect_data + (uint64_t)i * a.in_stride_el;\n"
   "   uint count        = d[0];\n"
   "   uint instance_cnt = d[1];\n"
   "   uint first_val    = d[2];\n"
   "   if (instance_cnt == 0u || count == 0u) {\n"
   "      cmd.reset();\n"
   "      return;\n"
   "   }\n"
   "   device const uchar *pd = a.per_draw_static;\n"
   "   if (a.per_draw_size_el) {\n"
   "      device uint *o = (device uint *)(a.per_draw_out + (uint64_t)i * a.per_draw_size_el * 4u);\n"
   "      device const uint *tmpl = a.per_draw_tmpl;\n"
   "      for (uint k = 1u; k < a.per_draw_size_el; k++)\n"
   "         o[k] = tmpl[k];\n"
   "      o[0] = i;\n"
   "      pd = (device const uchar *)o;\n"
   "   }\n"
   "   cmd.set_vertex_buffer(a.root_table, 0);\n"
   "   cmd.set_vertex_buffer(a.sampler_table, 1);\n"
   "   cmd.set_vertex_buffer(pd, 2);\n"
   "   cmd.set_fragment_buffer(a.root_table, 0);\n"
   "   cmd.set_fragment_buffer(a.sampler_table, 1);\n"
   "   cmd.set_fragment_buffer(pd, 2);\n"
   "   primitive_type prim = static_cast<primitive_type>(a.prim_type);\n"
   "   if (a.index_el_size_B == 2) {\n"
   "      cmd.draw_indexed_primitives(prim, count,\n"
   "         (device const ushort *)a.index_buffer + first_val,\n"
   "         instance_cnt, as_type<int>(d[3]), d[4]);\n"
   "   } else if (a.index_el_size_B == 4) {\n"
   "      cmd.draw_indexed_primitives(prim, count,\n"
   "         (device const uint *)a.index_buffer + first_val,\n"
   "         instance_cnt, as_type<int>(d[3]), d[4]);\n"
   "   } else {\n"
   "      cmd.draw_primitives(prim, first_val, count, instance_cnt, d[3]);\n"
   "   }\n"
   "}\n";

static VkResult
build_icb_generator(struct kk_device *dev)
{
   struct kk_physical_device *pdev = kk_device_physical(dev);

   dev->icb.enabled = false;
   if (KK_DEBUG(NO_ICB))
      return VK_SUCCESS;

   /* Without the generator, draws take the existing indirect-count path */
   mtl_library *library = mtl_new_library(
      dev->mtl_compiler_handle, kk_icb_gen_msl, pdev->info.msl_version,
      MTL_MATH_MODE_SAFE, MTL_MATH_FLOATING_POINT_FUNCTIONS_PRECISE);
   if (library == NULL)
      return VK_SUCCESS;

   mtl_function_descriptor *fn_main =
      mtl_new_library_function_descriptor(library, "kk_icb_gen_vs");
   mtl_render_pipeline_descriptor *pdesc =
      mtl_new_render_pipeline_descriptor();
   mtl_render_pipeline_descriptor_set_vertex_shader(pdesc, fn_main);
   mtl_render_pipeline_descriptor_set_rasterization_enabled(pdesc, false);
   dev->icb.gen_vs = mtl_new_render_pipeline(dev->mtl_compiler_handle, pdesc);
   mtl_release(pdesc);
   mtl_release(fn_main);
   mtl_release(library);

   dev->icb.enabled = dev->icb.gen_vs != NULL;
   return VK_SUCCESS;
}

VkResult
kk_device_init_lib(struct kk_device *dev)
{
   VkResult result = build_precompiled_shaders(dev);
   if (result != VK_SUCCESS)
      return result;

   return build_icb_generator(dev);
}

void
kk_device_finish_lib(struct kk_device *dev)
{
   for (uint32_t i = 0; i < LIBKK_NUM_PROGRAMS; ++i)
      mtl_release(dev->precompiled_cache.shaders[i].pipeline);

   if (dev->icb.gen_vs)
      mtl_release(dev->icb.gen_vs);
}
