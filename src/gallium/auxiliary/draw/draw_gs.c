/**************************************************************************
 *
 * Copyright 2009 VMware, Inc.
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sub license, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.
 * IN NO EVENT SHALL VMWARE AND/OR ITS SUPPLIERS BE LIABLE FOR
 * ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 **************************************************************************/

#include "draw_gs.h"

#include "draw_private.h"
#include "draw_context.h"
#if DRAW_LLVM_AVAILABLE
#include "draw_llvm.h"
#endif

#include "tgsi/tgsi_parse.h"
#include "tgsi/tgsi_exec.h"
#include "nir/nir_to_tgsi_info.h"
#include "compiler/nir/nir.h"
#include "pipe/p_shader_tokens.h"

#include "util/u_math.h"
#include "util/u_memory.h"
#include "util/u_prim.h"
#include "util/ralloc.h"
/* fixme: move it from here */
#define MAX_PRIMITIVES 64


/**
 * We execute geometry shaders in the SOA mode, so ideally we want to
 * flush when the number of currently fetched primitives is equal to
 * the number of elements in the SOA vector. This ensures that the
 * throughput is optimized for the given vector instruction set.
 */
static inline bool
draw_gs_should_flush(const struct draw_gs_run_state *state,
                     const struct draw_geometry_shader *shader)
{
   /* TODO: should not have to switch to scalar mode for instanced GS */
   return (state->fetched_prim_count == shader->vector_length || shader->num_invocations > 1);
}


static void
gs_flush(struct draw_context *draw, const struct draw_geometry_shader *shader)
{
   struct draw_gs_run_state *state = draw->gs.run_state;
   unsigned out_prim_count[TGSI_MAX_VERTEX_STREAMS];
   unsigned i;
   unsigned input_primitives = state->fetched_prim_count;

   if (draw->collect_statistics) {
      draw->statistics.gs_invocations += input_primitives * shader->num_invocations;
   }

   assert(input_primitives > 0 &&
                input_primitives <= 4);

   for (unsigned invocation = 0; invocation < shader->num_invocations; invocation++) {
      state->invocation_id = invocation;
      shader->run(draw, shader, input_primitives, out_prim_count);
      for (i = 0; i < shader->num_vertex_streams; i++) {
         shader->fetch_outputs(draw, shader, i, out_prim_count[i],
                               &state->stream[i].tmp_output);
      }
   }

#if 0
   for (i = 0; i < shader->num_vertex_streams; i++) {
      debug_printf("stream %d: PRIM emitted prims = %d (verts=%d), cur prim count = %d\n",
                   i,
                   state->stream[i].emitted_primitives, state->stream[i].emitted_vertices,
                   out_prim_count[i]);
   }
#endif

   state->fetched_prim_count = 0;
}


static void
increment_prim(struct draw_context *draw, const struct draw_geometry_shader *shader)
{
   struct draw_gs_run_state *state = draw->gs.run_state;

   /* Primitive ID must be per-patch instead of per
    * tessellation primitive. If we have patch lengths
    * we use these to compute the primitive index.
    * See patch_lengths in llvm_pipeline_generic for
    * more info.
    */
   ++state->fetched_prim_count;
   if (state->next_patch_length) {
      state->tess_prim_idx++;
      if (state->tess_prim_idx >= *state->next_patch_length) {
         ++state->in_prim_idx;
         ++state->next_patch_length;
         state->tess_prim_idx = 0;
      }
   } else {
      ++state->in_prim_idx;
   }

   if (draw_gs_should_flush(state, shader))
      gs_flush(draw, shader);
}


static void
gs_point(struct draw_context *draw, const struct draw_geometry_shader *shader, int idx)
{
   unsigned indices[1];

   indices[0] = idx;

   shader->fetch_inputs(draw, shader, indices, 1,
                        draw->gs.run_state->fetched_prim_count);

   increment_prim(draw, shader);
}


static void
gs_line(struct draw_context *draw, const struct draw_geometry_shader *shader,
        int i0, int i1)
{
   unsigned indices[2];

   indices[0] = i0;
   indices[1] = i1;

   shader->fetch_inputs(draw, shader, indices, 2,
                        draw->gs.run_state->fetched_prim_count);

   increment_prim(draw, shader);
}


static void
gs_line_adj(struct draw_context *draw, const struct draw_geometry_shader *shader,
            int i0, int i1, int i2, int i3)
{
   unsigned indices[4];

   indices[0] = i0;
   indices[1] = i1;
   indices[2] = i2;
   indices[3] = i3;

   shader->fetch_inputs(draw, shader, indices, 4,
                        draw->gs.run_state->fetched_prim_count);

   increment_prim(draw, shader);
}


static void
gs_tri(struct draw_context *draw, const struct draw_geometry_shader *shader,
       int i0, int i1, int i2)
{
   unsigned indices[3];

   indices[0] = i0;
   indices[1] = i1;
   indices[2] = i2;

   shader->fetch_inputs(draw, shader, indices, 3,
                        draw->gs.run_state->fetched_prim_count);

   increment_prim(draw, shader);
}


static void
gs_tri_adj(struct draw_context *draw, const struct draw_geometry_shader *shader,
           int i0, int i1, int i2,
           int i3, int i4, int i5)
{
   unsigned indices[6];

   indices[0] = i0;
   indices[1] = i1;
   indices[2] = i2;
   indices[3] = i3;
   indices[4] = i4;
   indices[5] = i5;

   shader->fetch_inputs(draw, shader, indices, 6,
                        draw->gs.run_state->fetched_prim_count);

   increment_prim(draw, shader);
}

#define FUNC         gs_run
#define GET_ELT(idx) (idx)
#include "draw_gs_tmp.h"


#define FUNC         gs_run_elts
#define LOCAL_VARS   const uint16_t *elts = input_prims->elts;
#define GET_ELT(idx) (elts[idx])
#include "draw_gs_tmp.h"


/**
 * Execute geometry shader.
 */
void
draw_geometry_shader_run(struct draw_context *draw,
                         const struct draw_geometry_shader *shader,
                         const struct draw_buffer_info *constants,
                         const struct draw_vertex_info *input_verts,
                         const struct draw_prim_info *input_prim,
                         const struct tgsi_shader_info *input_info,
                         uint32_t *const *patch_lengths,
                         struct draw_vertex_info *output_verts,
                         struct draw_prim_info *output_prims)
{
   struct draw_gs_run_state *state = draw->gs.run_state;
   const float (*input)[4] = (const float (*)[4])input_verts->verts->data;
   const unsigned input_stride = input_verts->vertex_size;
   const unsigned num_outputs = draw_total_gs_outputs(draw);
   const unsigned vertex_size =
      sizeof(struct vertex_header) + num_outputs * 4 * sizeof(float);
   const unsigned num_input_verts =
      input_prim->linear ? input_verts->count : input_prim->count;
   const unsigned num_in_primitives =
      align(MAX2(u_decomposed_prims_for_vertices(input_prim->prim,
                                                 num_input_verts),
                 u_decomposed_prims_for_vertices(shader->input_primitive,
                                                 num_input_verts)),
            shader->vector_length);
   //Assume at least one primitive
   const unsigned max_out_prims =
      MAX2(1, u_decomposed_prims_for_vertices(shader->output_primitive,
                                              shader->max_output_vertices)
           * num_in_primitives);

   /* we allocate exactly one extra vertex per primitive to allow the GS to
    * emit overflown vertices into some area where they won't harm anyone */
   const unsigned total_verts_per_buffer =
      shader->primitive_boundary * num_in_primitives;


   for (int i = 0; i < shader->num_vertex_streams; i++) {
      /* write all the vertex data into all the streams */
      output_verts[i].vertex_size = vertex_size;
      output_verts[i].stride = output_verts[i].vertex_size;
      output_verts[i].verts =
         (struct vertex_header *) MALLOC(output_verts[i].vertex_size *
                                         total_verts_per_buffer *
                                         shader->num_invocations +
                                         DRAW_EXTRA_VERTICES_PADDING);
      assert(output_verts[i].verts);
   }

#if 0
   debug_printf("%s count = %d (in prims # = %d, invocs = %d, streams = %d)\n",
                __func__, num_input_verts, num_in_primitives,
                shader->num_invocations, shader->num_vertex_streams);
   debug_printf("\tlinear = %d, prim_info->count = %d\n",
                input_prim->linear, input_prim->count);
   debug_printf("\tprim pipe = %s, shader in = %s, shader out = %s\n",
                u_prim_name(input_prim->prim),
                u_prim_name(shader->input_primitive),
                u_prim_name(shader->output_primitive));
   debug_printf("\tmaxv  = %d, maxp = %d, primitive_boundary = %d, "
                "vertex_size = %d, tverts = %d\n",
                shader->max_output_vertices, max_out_prims,
                shader->primitive_boundary, output_verts->vertex_size,
                total_verts_per_buffer);
#endif

   for (int i = 0; i < shader->num_vertex_streams; i++) {
      state->stream[i].emitted_vertices = 0;
      state->stream[i].emitted_primitives = 0;
      FREE(state->stream[i].primitive_lengths);
      state->stream[i].primitive_lengths =
         MALLOC(max_out_prims * sizeof(unsigned) * shader->num_invocations);
      state->stream[i].tmp_output = (float (*)[4])output_verts[i].verts->data;
   }
   state->vertex_size = vertex_size;
   state->fetched_prim_count = 0;
   state->input_vertex_stride = input_stride;
   state->input = input;
   state->input_info = input_info;
   state->next_patch_length = patch_lengths ? *patch_lengths : NULL;

#if DRAW_LLVM_AVAILABLE
   if (draw->llvm) {
      for (int i = 0; i < shader->num_vertex_streams; i++) {
         state->gs_output[i] = output_verts[i].verts;
      }
      if (shader->num_vertex_streams * max_out_prims > state->max_prim_lengths) {
         if (state->llvm_prim_lengths) {
            for (unsigned i = 0; i < state->max_prim_lengths; ++i) {
               align_free(state->llvm_prim_lengths[i]);
            }
            FREE(state->llvm_prim_lengths);
         }

         state->max_prim_lengths = shader->num_vertex_streams * max_out_prims;
         state->llvm_prim_lengths = MALLOC(state->max_prim_lengths * sizeof(unsigned*));
         for (unsigned i = 0; i < state->max_prim_lengths; ++i) {
            int vector_size = shader->vector_length * sizeof(unsigned);
            state->llvm_prim_lengths[i] =
               align_malloc(vector_size, vector_size);
         }
      }
      struct draw_gs_jit_context *jit_context = &draw->llvm->gs_jit_context;
      jit_context->prim_lengths = state->llvm_prim_lengths;
      jit_context->emitted_vertices = state->llvm_emitted_vertices;
      jit_context->emitted_prims = state->llvm_emitted_primitives;
   }
#endif

   shader->prepare(draw, shader, constants);

   if (input_prim->linear)
      gs_run(draw, shader, input_prim, input_verts,
             output_prims, output_verts);
   else
      gs_run_elts(draw, shader, input_prim, input_verts,
                  output_prims, output_verts);

   /* Flush the remaining primitives. Will happen if
    * num_input_primitives % 4 != 0
    */
   if (state->fetched_prim_count > 0) {
      gs_flush(draw, shader);
   }
   assert(state->fetched_prim_count == 0);

   /* Update prim_info:
    */
   for (int i = 0; i < shader->num_vertex_streams; i++) {
      output_prims[i].linear = true;
      output_prims[i].elts = NULL;
      output_prims[i].start = 0;
      output_prims[i].count = state->stream[i].emitted_vertices;
      output_prims[i].prim = shader->output_primitive;
      output_prims[i].flags = 0x0;
      output_prims[i].primitive_lengths = state->stream[i].primitive_lengths;
      output_prims[i].primitive_count = state->stream[i].emitted_primitives;
      output_verts[i].count = state->stream[i].emitted_vertices;

      if (draw->collect_statistics) {
         for (unsigned j = 0; j < state->stream[i].emitted_primitives; ++j) {
            draw->statistics.gs_primitives +=
               u_decomposed_prims_for_vertices(shader->output_primitive,
                                    state->stream[i].primitive_lengths[j]);
         }
      }
   }

#if 0
   debug_printf("GS finished\n");
   for (int i = 0; i < 4; i++)
      debug_printf("stream %d: prims = %d verts = %d\n", i,
                   output_prims[i].primitive_count, output_verts[i].count);
#endif
}


void
draw_geometry_shader_prepare(const struct draw_geometry_shader *shader,
                             struct draw_context *draw)
{
   bool use_llvm = draw->llvm != NULL;
   if (!use_llvm &&
       shader && draw->gs.tgsi.machine->Tokens != shader->state.tokens) {
      tgsi_exec_machine_bind_shader(draw->gs.tgsi.machine,
                                    shader->state.tokens,
                                    draw->gs.tgsi.sampler,
                                    draw->gs.tgsi.image,
                                    draw->gs.tgsi.buffer);
   }
}


bool
draw_gs_init(struct draw_context *draw)
{
   draw->gs.run_state = CALLOC_STRUCT(draw_gs_run_state);
   if (!draw->gs.run_state)
      return false;

   if (!draw->llvm) {
      draw->gs.tgsi.machine = tgsi_exec_machine_create(MESA_SHADER_GEOMETRY);

      for (unsigned i = 0; i < TGSI_MAX_VERTEX_STREAMS; i++) {
         draw->gs.tgsi.machine->Primitives[i] = align_malloc(
            MAX_PRIMITIVES * sizeof(struct tgsi_exec_vector), 16);
         draw->gs.tgsi.machine->PrimitiveOffsets[i] = align_malloc(
            MAX_PRIMITIVES * sizeof(struct tgsi_exec_vector), 16);
         if (!draw->gs.tgsi.machine->Primitives[i] ||
             !draw->gs.tgsi.machine->PrimitiveOffsets[i])
            return false;
         memset(draw->gs.tgsi.machine->Primitives[i], 0,
                MAX_PRIMITIVES * sizeof(struct tgsi_exec_vector));
         memset(draw->gs.tgsi.machine->PrimitiveOffsets[i], 0,
                MAX_PRIMITIVES * sizeof(struct tgsi_exec_vector));
      }
   }

#if DRAW_LLVM_AVAILABLE
   if (draw->llvm) {
      struct draw_gs_run_state *state = draw->gs.run_state;
      int vector_size = TGSI_NUM_CHANNELS * sizeof(float);

      state->gs_input = align_calloc(sizeof(struct draw_gs_inputs), 16);
      state->llvm_emitted_primitives =
         align_malloc(vector_size * TGSI_MAX_VERTEX_STREAMS, vector_size);
      state->llvm_emitted_vertices =
         align_malloc(vector_size * TGSI_MAX_VERTEX_STREAMS, vector_size);
      state->llvm_prim_ids = align_calloc(vector_size, vector_size);

      if (!state->gs_input || !state->llvm_emitted_primitives ||
          !state->llvm_emitted_vertices || !state->llvm_prim_ids)
         return false;
   }
#endif

   return true;
}


void
draw_gs_destroy(struct draw_context *draw)
{
   struct draw_gs_run_state *state = draw->gs.run_state;

   if (draw->gs.tgsi.machine) {
      for (int i = 0; i < TGSI_MAX_VERTEX_STREAMS; i++) {
         align_free(draw->gs.tgsi.machine->Primitives[i]);
         align_free(draw->gs.tgsi.machine->PrimitiveOffsets[i]);
      }
      tgsi_exec_machine_destroy(draw->gs.tgsi.machine);
   }

   if (state) {
      for (int i = 0; i < TGSI_MAX_VERTEX_STREAMS; i++)
         FREE(state->stream[i].primitive_lengths);

#if DRAW_LLVM_AVAILABLE
      if (state->llvm_prim_lengths) {
         for (unsigned i = 0; i < state->max_prim_lengths; ++i) {
            align_free(state->llvm_prim_lengths[i]);
         }
         FREE(state->llvm_prim_lengths);
      }
      align_free(state->llvm_emitted_primitives);
      align_free(state->llvm_emitted_vertices);
      align_free(state->llvm_prim_ids);

      align_free(state->gs_input);
#endif

      FREE(state);
   }
}


/*
 * num_vertices is vertices/prim (1 for points, 2 for lines, 3 for tris)
 */
struct draw_geometry_shader *
draw_create_geometry_shader(struct draw_context *draw,
                            const struct pipe_shader_state *state)
{
   struct draw_geometry_shader *gs = NULL;

#if DRAW_LLVM_AVAILABLE
   bool use_llvm = draw->llvm != NULL;
   if (use_llvm) {
      gs = draw_create_gs_llvm(draw, state);
   } else
#endif

   if (!gs) {
      gs = draw_create_gs_exec(draw, state);
   }

   if (!gs)
      return NULL;

   gs->input_primitive =
         gs->info.properties[TGSI_PROPERTY_GS_INPUT_PRIM];
   gs->output_primitive =
         gs->info.properties[TGSI_PROPERTY_GS_OUTPUT_PRIM];
   gs->max_output_vertices =
         gs->info.properties[TGSI_PROPERTY_GS_MAX_OUTPUT_VERTICES];
   gs->num_invocations =
      gs->info.properties[TGSI_PROPERTY_GS_INVOCATIONS];
   if (!gs->max_output_vertices)
      gs->max_output_vertices = 32;

   /* Primitive boundary is bigger than max_output_vertices by one, because
    * the specification says that the geometry shader should exit if the
    * number of emitted vertices is bigger or equal to max_output_vertices and
    * we can't do that because we're running in the SoA mode, which means that
    * our storing routines will keep getting called on channels that have
    * overflown.
    * So we need some scratch area where we can keep writing the overflown
    * vertices without overwriting anything important or crashing.
    */
   gs->primitive_boundary = gs->max_output_vertices + 1;

   gs->position_output = -1;
   bool found_clipvertex = false;
   for (unsigned i = 0; i < gs->info.num_outputs; i++) {
      if (gs->info.output_semantic_name[i] == TGSI_SEMANTIC_POSITION &&
          gs->info.output_semantic_index[i] == 0)
         gs->position_output = i;
      if (gs->info.output_semantic_name[i] == TGSI_SEMANTIC_VIEWPORT_INDEX)
         gs->viewport_index_output = i;
      if (gs->info.output_semantic_name[i] == TGSI_SEMANTIC_CLIPVERTEX &&
          gs->info.output_semantic_index[i] == 0) {
         found_clipvertex = true;
         gs->clipvertex_output = i;
      }
      if (gs->info.output_semantic_name[i] == TGSI_SEMANTIC_CLIPDIST) {
         assert(gs->info.output_semantic_index[i] <
                      PIPE_MAX_CLIP_OR_CULL_DISTANCE_ELEMENT_COUNT);
         gs->ccdistance_output[gs->info.output_semantic_index[i]] = i;
      }
   }

   if (!found_clipvertex)
      gs->clipvertex_output = gs->position_output;

   return gs;
}


void
draw_bind_geometry_shader(struct draw_context *draw,
                          struct draw_geometry_shader *dgs)
{
   draw_do_flush(draw, DRAW_FLUSH_STATE_CHANGE);

   if (dgs) {
      draw->gs.geometry_shader = dgs;
      draw->gs.num_gs_outputs = dgs->info.num_outputs;
      draw->gs.position_output = dgs->position_output;
      draw->gs.clipvertex_output = dgs->clipvertex_output;
      draw_geometry_shader_prepare(dgs, draw);
   } else {
      draw->gs.geometry_shader = NULL;
      draw->gs.num_gs_outputs = 0;
   }
}


void
draw_delete_geometry_shader(struct draw_context *draw,
                            struct draw_geometry_shader *dgs)
{
   if (!dgs) {
      return;
   }
#if DRAW_LLVM_AVAILABLE
   if (draw->llvm) {
      struct llvm_geometry_shader *shader = llvm_geometry_shader(dgs);

      util_shader_variant_list_destroy(&draw->llvm->gs_opts,
                                       &shader->variants);
   }
#endif

   if (draw->gs.tgsi.machine && draw->gs.tgsi.machine->Tokens == dgs->state.tokens)
      draw->gs.tgsi.machine->Tokens = NULL;

   if (dgs->state.type == PIPE_SHADER_IR_NIR && dgs->state.ir.nir)
      ralloc_free(dgs->state.ir.nir);
   FREE((void*) dgs->state.tokens);
   FREE(dgs);
}


/*
 * Called at the very begin of the draw call with a new instance
 * Used to reset state that should persist between primitive restart.
 */
void
draw_geometry_shader_new_instance(struct draw_context *draw)
{
   if (!draw->gs.geometry_shader)
      return;

   draw->gs.run_state->in_prim_idx = 0;
   draw->gs.run_state->tess_prim_idx = 0;
}
