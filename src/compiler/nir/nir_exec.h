/*
 * Copyright © 2016 Broadcom
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef _NIR_EXEC_H
#define _NIR_EXEC_H

#include "nir.h"

#ifdef __cplusplus
extern "C" {
#endif

/* For nir_exec, we run 4 instances of the shader at a time, so we can do
 * ddx/ddy and texture LOD selection correctly.  It also reduces some of the
 * overhead of control flow for switching on alu operations.
 */
#define NIR_EXEC_WAVESIZE           4
#define NIR_EXEC_MAX_VERTEX_STREAMS 4
#define NIR_EXEC_NUM_CHANNELS       4
#define NIR_EXEC_LANE_FULL 0xf

/* Maximum nesting depth for loop and condition masks. */
#define NIR_EXEC_MAX_NESTING 32
/* Maximum input and output attributes per vertex. */
#define NIR_EXEC_MAX_INPUT_ATTRIBS  32
#define NIR_EXEC_MAX_OUTPUT_ATTRIBS 32

/* Maximum render targets. */
#define NIR_EXEC_MAX_RT 8

typedef uint8_t nir_exec_mask_t;
typedef struct nir_exec_state nir_exec_state;

/* Callback values use component-major arrays: value[component][lane]. */
typedef struct nir_exec_value {
   unsigned ncomp;
   unsigned bit_size;
   nir_const_value value[NIR_MAX_VEC_COMPONENTS][NIR_EXEC_WAVESIZE];
} nir_exec_vector;

/* The executor fetches sources and stores results. Callbacks process lanes in
 * mask; stores and atomics receive only active non-helper lanes. Source values
 * include the whole quad for implicit texture LOD computation. Source and result
 * buffers are valid only during the call.
 */
typedef struct nir_exec_callbacks {
   void (*unit_test_uniform_input)(void *data, unsigned base, nir_exec_vector *result);
   void (*unit_test_divergent_input)(void *data, unsigned base, nir_exec_vector *result);
   void (*unit_test_assert_eq)(void *data, const nir_exec_vector *actual,
                               const nir_exec_vector *expected, nir_exec_mask_t mask);
   void (*unit_test_store_outputs)(void *data, unsigned base,
                                   const nir_exec_vector *value, nir_exec_mask_t mask);

   /* Receives image intrinsics;
    * image_*, image_deref_*, loads, stores, atomics and queries.
    * src[0]: resolved image units.
    * src[i]: match instr->src[i].
    * result is NULL for stores.
    */
   void (*image)(void *data, const nir_intrinsic_instr *instr,
                 const nir_exec_vector *src, nir_exec_mask_t mask,
                 nir_exec_vector *result);

   /* Receives texture instructions; 
    * src[i] holds values for instr->src[i].
    * Helper lanes are included unless instr->skip_helpers is set.
    */
   void (*tex)(void *data, const nir_tex_instr *instr, const nir_exec_vector *src,
               nir_exec_mask_t mask, nir_exec_vector *result);
} nir_exec_callbacks;

typedef enum nir_exec_status {
   NIR_EXEC_STATUS_HALT,
   NIR_EXEC_STATUS_RUN,
   NIR_EXEC_STATUS_WAIT_BARRIER,
} nir_exec_status;

/* Buffer resources available to the shader. */
typedef struct nir_exec_buffer_info {
   const void *ptr;
   uint32_t size;
} nir_exec_buffer_info;

/* Evaluate at a chosen position as a0 + dadx * x + dady * y. */
typedef struct nir_exec_interp_coef {
   float a0[NIR_EXEC_NUM_CHANNELS];
   float dadx[NIR_EXEC_NUM_CHANNELS];
   float dady[NIR_EXEC_NUM_CHANNELS];
} nir_exec_interp_coef;

/* Interpolated value = value + b1 * delta[0] + b2 * delta[1]. */
typedef struct nir_exec_input_delta {
   float value[NIR_EXEC_NUM_CHANNELS];
   float delta[2][NIR_EXEC_NUM_CHANNELS];
} nir_exec_input_delta;

/* Shared execution object. */
typedef struct nir_exec {
   /* Mapping from SSA index to offset in state->storage. */
   uint32_t *ssa;
   unsigned storage_size;

   nir_shader *s;
   nir_function_impl *impl;
   nir_exec_callbacks *callbacks;

   /* Uniform buffers. */
   unsigned num_uniform_buffers;
   nir_exec_buffer_info *uniform_buffer_infos;

   /* Shader storage buffers. */
   unsigned num_storage_buffers;
   nir_exec_buffer_info *storage_buffer_infos;

   /* Opaque driver context passed to callbacks. */
   void *private_data;
} nir_exec;

/* Persistent execution position and lane masks. */
typedef struct nir_exec_cursor {
   /* Current control flow position. */
   nir_cf_node *cf_node;
   nir_block *block;
   nir_instr *instr;

   /* exec_mask = cond_mask & loop_mask & ~kill_mask.
    * cond_mask selects the current if/else path.
    * loop_mask selects lanes participating in the current loop.
    * cont_mask selects lanes continuing the current loop.
    * kill_mask records lanes terminated for the rest of the shader run.
    */
   nir_exec_mask_t exec_mask;
   nir_exec_mask_t cond_mask;
   nir_exec_mask_t loop_mask;
   nir_exec_mask_t cont_mask;
   nir_exec_mask_t kill_mask;

   /* Non-helper lanes, used for helper queries and side effects. */
   nir_exec_mask_t current_non_helper_mask;

   /* Saved masks for nested conditions and loops. */
   nir_exec_mask_t cond_stack[NIR_EXEC_MAX_NESTING];
   nir_exec_mask_t loop_stack[NIR_EXEC_MAX_NESTING];
   nir_exec_mask_t cont_stack[NIR_EXEC_MAX_NESTING];

   /* The loop and continue stacks share loop_sp. */
   int cond_sp;
   int loop_sp;
} nir_exec_cursor;

/* Execution state for a four-lane group. */
struct nir_exec_state {
   nir_exec *exec;
   nir_exec_cursor cursor;
   nir_exec_status status;
   uint32_t *storage;

   union {
      struct {
         const void *inputs;
         unsigned input_stride;
         void *outputs;
         unsigned output_stride;
         /* Valid lanes. */
         unsigned num_lanes;
         int instance_id;
         int first_vertex;
         int base_vertex;
         unsigned base_instance;
         unsigned draw_id;
         int vertex_id[NIR_EXEC_WAVESIZE];
         int vertex_id_zero_base[NIR_EXEC_WAVESIZE];
      } vs;

      struct {
         const void *inputs;
         int primitive_id;
         int invocation_id;
         unsigned input_stride;
         unsigned num_input_vertices;
         unsigned max_primitives;
         unsigned *primitives[NIR_EXEC_MAX_VERTEX_STREAMS];
         unsigned *primitive_offsets[NIR_EXEC_MAX_VERTEX_STREAMS];

         void *outputs;
         unsigned num_outputs;
         unsigned output_stride;
         unsigned max_output_vertices;
         unsigned output_vertex_count[NIR_EXEC_MAX_VERTEX_STREAMS];
         unsigned output_primitive_count[NIR_EXEC_MAX_VERTEX_STREAMS];
         uint32_t current_vertex[NIR_EXEC_MAX_OUTPUT_ATTRIBS][NIR_EXEC_NUM_CHANNELS];
      } gs;

      struct {
         /* Integer gl_FragCoord origin for lane 0. */
         int x0, y0;
         /* Used for origin_upper_left convention. */
         unsigned height;

         /* Fragment shader inputs. */
         bool front_face;
         unsigned layer;
         unsigned viewport_index;
         unsigned primitive_id;
         nir_exec_input_delta *input_deltas;

         /* Interpolation coefficients. */
         nir_exec_interp_coef position_coef;
         nir_exec_interp_coef point_coord_coef;
         nir_exec_interp_coef barycentric_coef;
         float vertex_inv_w[3];

         /* gl_SampleID and gl_SampleMaskIn. */
         unsigned sample_id[NIR_EXEC_WAVESIZE];
         uint32_t sample_mask_in[NIR_EXEC_WAVESIZE];
         /* gl_NumSamples from framebuffer state. */
         unsigned num_samples;
         /* The x and y components of gl_SamplePosition. */
         const float (*sample_positions)[2];

         /* Fragment shader outputs. */
         float color[NIR_EXEC_MAX_RT][NIR_EXEC_NUM_CHANNELS][NIR_EXEC_WAVESIZE];
         float depth[NIR_EXEC_WAVESIZE];
         uint8_t stencil[NIR_EXEC_WAVESIZE];
         /* gl_SampleMask. */
         uint32_t sample_mask[NIR_EXEC_WAVESIZE];
      } fs;

      struct {
         /* Compute shader system values in x/y/z. */
         unsigned workgroup_id[3];
         unsigned num_workgroups[3];
         unsigned workgroup_size[3];
         /* Local invocation IDs are indexed by [axis][lane]. */
         unsigned local_invocation_id[3][NIR_EXEC_WAVESIZE];
         /* Valid lanes at workgroup boundaries. */
         nir_exec_mask_t lane_mask;
         /* Workgroup shared memory. */
         void *local_mem;
         unsigned local_mem_size;
         /* Whether execution has halted. */
         bool done;
      } cs;
   } stage;
};

typedef struct nir_exec_options {
   bool skip_opt;
   bool skip_vec_to_scalar;
} nir_exec_options;

/* Lower the shader in place and create execution data. */
nir_exec *
nir_exec_create(nir_shader *s,
                nir_exec_callbacks *callbacks,
                void *private_data,
                const nir_exec_options *options);

void
nir_exec_destroy(nir_exec *exec);

/* Create per-quad state; the caller destroys each state separately. */
nir_exec_state *
nir_exec_create_state(nir_exec *exec);

void
nir_exec_destroy_state(nir_exec_state *state);

/* Run active lanes; only non_helper_mask lanes may commit side effects. */
nir_exec_status
nir_exec_run(nir_exec_state *state,
             nir_exec_mask_t active_mask,
             nir_exec_mask_t non_helper_mask);

/* Resume after a barrier stop. */
nir_exec_status
nir_exec_resume(nir_exec_state *state);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* NIR_EXEC_H */
