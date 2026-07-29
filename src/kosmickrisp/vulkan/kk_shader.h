/*
 * Copyright © 2022 Collabora Ltd. and Red Hat Inc.
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#ifndef KK_SHADER_H
#define KK_SHADER_H 1

#include "kk_device_memory.h"
#include "kk_private.h"

#include "kosmickrisp/bridge/mtl_format.h"

#include "vk_pipeline_cache.h"

#include "vk_pipeline.h"
#include "vk_shader.h"

struct kk_cmd_buffer;

struct kk_tess_info {
   enum tess_primitive_mode mode : 8;
   enum gl_tess_spacing spacing  : 8;
   bool points;
   bool ccw;
};
static_assert(sizeof(struct kk_tess_info) == 4, "packed");

static struct kk_tess_info
kk_tess_info_merge(struct kk_tess_info a, struct kk_tess_info b)
{
   static_assert(TESS_PRIMITIVE_UNSPECIFIED == 0, "zero state");
   static_assert(TESS_SPACING_UNSPECIFIED == 0, "zero state");

   /* Just merge by OR'ing the raw bits */
   uint32_t x, y;
   memcpy(&x, &a, sizeof(x));
   memcpy(&y, &b, sizeof(y));

   x |= y;

   struct kk_tess_info out;
   memcpy(&out, &x, sizeof(out));
   return out;
}

struct kk_shader_info {
   mesa_shader_stage stage;
   bool uses_per_draw_data;

   /* Required for fragment shader cull distance discards. */
   uint8_t num_cull_distances;

   union {
      /* Vertex shader is the pipeline, store all relevant data here. */
      struct {
         /* Required to know which extra states does the pipeline contain for
          * serialization. */
         uint32_t additional_stages_bits;

         uint32_t tess_local_thread_size;

         /* Data needed to start render pass and bind pipeline. */
         uint32_t attribs_read;
         uint32_t sample_count;
         uint64_t outputs_written;

         /* Data needed for serialization. */
         enum mtl_primitive_topology_class topology;
         enum mtl_pixel_format rt_formats[MAX_DRAW_BUFFERS];
         enum mtl_pixel_format d_format;
         enum mtl_pixel_format s_format;
         uint32_t view_mask;
         VkCompareOp depth_compare_op;
         struct {
            uint8_t depth_fail;
            uint8_t fail;
            uint8_t pass;
            uint8_t compare;
            uint8_t compare_mask;
            uint8_t write_mask;
         } stencil_front, stencil_back;
         uint8_t color_attachment_count;
         bool has_ms;
         bool has_alpha_to_coverage_enabled;
         bool has_alpha_to_one_enabled;
         bool has_ds;
         bool has_depth_write;
         bool has_stencil_test;
      } vs;

      struct {
         uint64_t tcs_per_vertex_outputs;
         uint32_t tcs_output_stride;
         uint8_t tcs_output_patch_size;
         uint8_t tcs_nr_patch_outputs;

         struct kk_tess_info info;
      } tess;

      struct {
         struct mtl_size local_size;
      } cs;
      struct {
         struct mtl_size local_size;
      } rt;
   };
};

/* Metal handles for binding. */
struct kk_pipeline_handles {
   union {
      struct {
         mtl_render_pipeline_state *render;
         /* Vertex, tess ctrl and tess eval at most needed before pre-render. */
         mtl_compute_pipeline_state *pre_render[3];
         mtl_depth_stencil_state *ds_handle;
         uint32_t pre_render_count;
      } gfx;
      mtl_compute_pipeline_state *cs;
      mtl_compute_pipeline_state *rt;
   };
};

struct msl_compile_data {
   char *code;
   char *entrypoint_name;
};

struct kk_shader {
   struct vk_shader vk;

   struct kk_pipeline_handles pipeline;
   struct kk_shader_info info;
   struct msl_compile_data msl_data[MESA_SHADER_STAGES];

   /* For ray tracing: NIR is stored here until all shaders in the pipeline
    * are collected and compiled together to MSL */
   nir_shader *nir;

   const char *entrypoint_name;
   const char *msl_code;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(kk_shader, vk.base, VkShaderEXT,
                               VK_OBJECT_TYPE_SHADER_EXT);

extern const struct vk_device_shader_ops kk_device_shader_ops;

static inline nir_address_format
kk_buffer_addr_format(VkPipelineRobustnessBufferBehaviorEXT robustness)
{
   switch (robustness) {
   case VK_PIPELINE_ROBUSTNESS_BUFFER_BEHAVIOR_DISABLED:
      return nir_address_format_64bit_global_32bit_offset;
   case VK_PIPELINE_ROBUSTNESS_BUFFER_BEHAVIOR_ROBUST_BUFFER_ACCESS:
   case VK_PIPELINE_ROBUSTNESS_BUFFER_BEHAVIOR_ROBUST_BUFFER_ACCESS_2:
      return nir_address_format_64bit_bounded_global;
   default:
      UNREACHABLE("Invalid robust buffer access behavior");
   }
}

bool
kk_nir_lower_descriptors(nir_shader *nir,
                         const struct vk_pipeline_robustness_state *rs,
                         uint32_t set_layout_count,
                         struct vk_descriptor_set_layout *const *set_layouts);

bool kk_nir_lower_poly(struct nir_shader *nir);
bool kk_nir_lower_null_images(nir_shader *nir);

bool kk_nir_lower_textures(nir_shader *nir);

bool kk_nir_lower_vs_multiview(nir_shader *nir, uint32_t view_mask);
bool kk_nir_lower_fs_multiview(nir_shader *nir, uint32_t view_mask);

VkResult kk_compile_nir_shader(struct kk_device *dev, nir_shader *nir,
                               const VkAllocationCallbacks *alloc,
                               struct kk_shader **shader_out);

void kk_cmd_bind_compute_shader(struct kk_cmd_buffer *cmd,
                                struct kk_shader *shader);

/* kk_rt_stage and kk_rt_group are defined in
 * kosmickrisp/kk_ray_tracing_common.h */

struct kk_rt_pipeline {
   struct vk_pipeline base;

   /* Shader stages */
   uint32_t stage_count;
   struct kk_rt_stage *stages;

   /* Shader groups (for SBT) */
   uint32_t group_count;
   struct kk_rt_group *groups;

   /* Metal resources - compiled together */
   mtl_library *library; /* Single Metal library with all functions */
   mtl_intersection_function_table
      *intersection_table; /* Intersection function table for AABB primitives */

   /* Set when the pipeline declared
    * VK_DYNAMIC_STATE_RAY_TRACING_PIPELINE_STACK_SIZE_KHR.  Only such
    * pipelines let vkCmdSetRayTracingPipelineStackSizeKHR shrink the
    * per-worker scratch stride below the compiled layout. */
   bool dynamic_stack_size;
   size_t scratch_buffer_size; /* Per-worker scratch frame size the generated
                                  MSL was compiled against */
};

VK_DEFINE_NONDISP_HANDLE_CASTS(kk_rt_pipeline, base.base, VkPipeline,
                               VK_OBJECT_TYPE_PIPELINE)

VkResult kk_compile_shaders(struct vk_device *device, uint32_t shader_count,
                            struct vk_shader_compile_info *infos,
                            const struct vk_graphics_pipeline_state *state,
                            const struct vk_features *enabled_features,
                            const VkAllocationCallbacks *pAllocator,
                            struct vk_shader **shaders_out);

VkResult kk_compile_ray_tracing_pipeline(
   struct kk_device *device, uint32_t shader_count,
   struct vk_shader_compile_info *infos, struct kk_rt_group *groups,
   uint32_t group_count, uint32_t max_recursion_depth,
   struct vk_shader **shaders_out, size_t *scratch_buffer_size_out);

void kk_preprocess_nir(UNUSED struct vk_physical_device *vk_pdev,
                       nir_shader *nir,
                       UNUSED const struct vk_pipeline_robustness_state *rs);

#endif /* KK_SHADER_H */
