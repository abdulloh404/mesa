/*
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "kosmickrisp/kk_ray_tracing_common.h"
#include "util/string_buffer.h"
#include "nir.h"

struct io_slot_info {
   nir_alu_type type;
   uint32_t interpolation;
   unsigned num_components;
   bool centroid;
   bool sample;
   bool uses_interpolant;
};

struct shader_binding_table_info {
   /* Buffer binding where SBT info is stored */
   uint32_t sbt_buffer_binding;

   /* Offsets within the SBT buffer to find base addresses */
   uint32_t raygen_addr_offset;
   uint32_t miss_addr_offset;
   uint32_t hit_addr_offset;
   uint32_t callable_addr_offset;

   /* Offsets to find stride values */
   uint32_t raygen_stride_offset;
   uint32_t miss_stride_offset;
   uint32_t hit_stride_offset;
   uint32_t callable_stride_offset;

   /* Offset to ray_launch_size_addr (pointer to a four word buffer: the three
    * launch dimensions followed by the worker count the raygen grid-stride
    * loop strides by) */
   uint32_t ray_launch_size_addr_offset;

   /* Offsets to the first logical ray and ray count handled by the current
    * direct-dispatch chunk.  A zero count selects the full-launch grid-stride
    * path used by indirect dispatches. */
   uint32_t ray_launch_base_offset;
   uint32_t ray_launch_count_offset;

   /* Offset to scratch_buffer_addr (pointer to device scratch buffer) */
   uint32_t scratch_buffer_addr_offset;

   /* Offset to the per-worker scratch stride */
   uint32_t scratch_buffer_stride_offset;
};

struct kk_rt_scratch_layout {
   size_t total_size; // Total scratch size including local vars and payload

   // Per-shader-type scratch sizes (for stack_ptr management)
   uint32_t raygen_size;
   uint32_t ahit_size;
   uint32_t chit_size;
   uint32_t miss_size;
   uint32_t isec_size;
   uint32_t callable_size;
};

struct nir_to_msl_ctx {
   FILE *output;
   struct hash_table *types;
   nir_shader *shader;
   struct _mesa_string_buffer *text;
   uint64_t disabled_workarounds;
   bool uses_per_draw_data;
   unsigned short indentlevel;
   struct io_slot_info inputs_info[NUM_TOTAL_VARYING_SLOTS];
   struct io_slot_info outputs_info[NUM_TOTAL_VARYING_SLOTS];
   struct hash_table *ray_query_vars; // Maps nir_variable* -> unique ID
   unsigned ray_query_counter;
   struct kk_rt_scratch_layout scratch_layout; // For ray tracing payload offsets
   struct kk_rt_group *groups;                 // Ray tracing shader groups
   uint32_t group_count;                       // Number of groups
   uint64_t rt_pipeline_flags;

   struct shader_binding_table_info sbt;
};

#define P_IND(ctx, ...)                                                        \
   do {                                                                        \
      for (unsigned i = 0; i < (ctx)->indentlevel; i++)                        \
         _mesa_string_buffer_append((ctx)->text, "    ");                      \
      _mesa_string_buffer_printf((ctx)->text, __VA_ARGS__);                    \
   } while (0);

#define P(ctx, ...) _mesa_string_buffer_printf((ctx)->text, __VA_ARGS__);

#define P_INDENT(ctx)                                                          \
   do {                                                                        \
      for (unsigned i = 0; i < (ctx)->indentlevel; i++)                        \
         _mesa_string_buffer_append((ctx)->text, "    ");                      \
   } while (0)

/* Perform type inference. The returned value is a
 * map from nir_def* to base type.*/

struct hash_table *msl_infer_types(nir_shader *shader);

const char *msl_type_for_def(struct hash_table *types, nir_def *def);

const char *msl_uint_type(uint8_t bit_size, uint8_t num_components);

const char *msl_type_for_src(struct hash_table *types, nir_src *src);

const char *msl_bitcast_for_src(struct hash_table *types, nir_src *src);

void msl_src_as_const(struct nir_to_msl_ctx *ctx, nir_src *src);

void msl_emit_io_blocks(struct nir_to_msl_ctx *ctx, nir_shader *shader);

void msl_emit_output_var(struct nir_to_msl_ctx *ctx, nir_shader *shader);

void msl_gather_io_info(struct nir_to_msl_ctx *ctx,
                        struct io_slot_info *info_array_input,
                        struct io_slot_info *info_array_output);

void msl_input_name(struct nir_to_msl_ctx *ctx, unsigned location,
                    unsigned component);

void msl_output_name(struct nir_to_msl_ctx *ctx, unsigned location,
                     unsigned component);

uint32_t msl_input_num_components(struct nir_to_msl_ctx *ctx,
                                  uint32_t location);

uint32_t msl_output_num_components(struct nir_to_msl_ctx *ctx,
                                   uint32_t location);

bool msl_src_is_float(struct nir_to_msl_ctx *ctx, nir_src *src);
bool msl_def_is_sampler(struct nir_to_msl_ctx *ctx, nir_def *def);
bool msl_def_is_texture(struct nir_to_msl_ctx *ctx, nir_def *def);

void msl_nir_lower_subgroups(nir_shader *nir);

bool msl_nir_lower_algebraic_late(nir_shader *shader);
