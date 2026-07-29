/*
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "mtl_compiler.h"

#include "mtl_format.h"

/* Compiler */
mtl_compiler *
mtl_new_compiler(mtl_device *device)
{
   return NULL;
}

/* Library */
mtl_library *
mtl_new_library(mtl_compiler *compiler, const char *src,
                enum mtl_math_mode math_mode,
                enum mtl_math_floating_point_functions math_fp_fns)
{
   return NULL;
}

mtl_function_descriptor *
mtl_new_library_function_descriptor(mtl_library *library,
                                    const char *entry_point)
{
   return NULL;
}

mtl_function *
mtl_new_function_with_name(mtl_library *library, const char *entry_point)
{
   return NULL;
}

/* Compute pipeline */
mtl_compute_pipeline_state *
mtl_new_compute_pipeline_state(mtl_compiler *compiler,
                               mtl_function_descriptor *function,
                               uint64_t max_total_threads_per_threadgroup,
                               uint64_t max_call_stack_depth)
{
   return NULL;
}

mtl_compute_pipeline_state *
mtl_new_compute_pipeline_state_with_linked_function(
   mtl_compiler *compiler, mtl_function_descriptor *function,
   mtl_function_descriptor *linked_function,
   uint64_t max_total_threads_per_threadgroup, uint64_t max_call_stack_depth)
{
   return NULL;
}

mtl_intersection_function_table *
mtl_new_intersection_function_table(mtl_compute_pipeline_state *pipeline,
                                    uint32_t function_count)
{
   return NULL;
}

mtl_function_handle *
mtl_compute_state_function_handle_with_function(
   mtl_compute_pipeline_state *pipeline, mtl_function *function)
{
   return NULL;
}

void
mtl_intersection_function_table_set_function(
   mtl_intersection_function_table *table, mtl_function_handle *function,
   uint32_t index)
{
}

uint64_t
mtl_intersection_function_table_get_gpu_resource_id(
   mtl_intersection_function_table *table)
{
   return 0u;
}

/* Render pipeline descriptor */
mtl_render_pipeline_descriptor *
mtl_new_render_pipeline_descriptor(void)
{
   return NULL;
}

void
mtl_render_pipeline_descriptor_set_vertex_shader(
   mtl_render_pipeline_descriptor *descriptor, mtl_function_descriptor *shader)
{
}

void
mtl_render_pipeline_descriptor_set_fragment_shader(
   mtl_render_pipeline_descriptor *descriptor, mtl_function_descriptor *shader)
{
}

void
mtl_render_pipeline_descriptor_set_input_primitive_topology(
   mtl_render_pipeline_descriptor *descriptor,
   enum mtl_primitive_topology_class topology_class)
{
}

void
mtl_render_pipeline_descriptor_set_color_attachment_format(
   mtl_render_pipeline_descriptor *descriptor, uint8_t index,
   enum mtl_pixel_format format)
{
}

void
mtl_render_pipeline_descriptor_set_raster_sample_count(
   mtl_render_pipeline_descriptor *descriptor, uint32_t sample_count)
{
}

void
mtl_render_pipeline_descriptor_set_alpha_to_coverage(
   mtl_render_pipeline_descriptor *descriptor, bool enabled)
{
}

void
mtl_render_pipeline_descriptor_set_alpha_to_one(
   mtl_render_pipeline_descriptor *descriptor, bool enabled)
{
}

void
mtl_render_pipeline_descriptor_set_rasterization_enabled(
   mtl_render_pipeline_descriptor *descriptor, bool enabled)
{
}

void
mtl_render_pipeline_descriptor_set_max_vertex_amplification_count(
   mtl_render_pipeline_descriptor *descriptor, uint32_t count)
{
}

/* Render pipeline */
mtl_render_pipeline_state *
mtl_new_render_pipeline(mtl_compiler *compiler,
                        mtl_render_pass_descriptor *descriptor)
{
   return NULL;
}
