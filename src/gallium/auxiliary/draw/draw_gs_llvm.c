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
#include "draw_llvm.h"

#include "tgsi/tgsi_parse.h"
#include "tgsi/tgsi_exec.h"
#include "nir/nir_to_tgsi_info.h"
#include "compiler/nir/nir.h"
#include "pipe/p_shader_tokens.h"

#include "util/u_math.h"
#include "util/u_memory.h"
#include "util/u_prim.h"

static void
gs_llvm_fetch_outputs(struct draw_context *draw,
                      const struct draw_geometry_shader *shader,
                      unsigned stream,
                      unsigned num_primitives,
                      float (**p_output)[4])
{
   struct draw_gs_run_state *state = draw->gs.run_state;
   int total_verts = 0;
   int vertex_count = 0;
   int total_prims = 0;
   int max_prims_per_invocation = 0;
   char *output_ptr = (char*)state->gs_output[stream];
   int prim_idx;
   unsigned next_prim_boundary = shader->primitive_boundary;

   for (int i = 0; i < shader->vector_length; ++i) {
      int prims = state->llvm_emitted_primitives[i + (stream * shader->vector_length)];
      total_prims += prims;
      max_prims_per_invocation = MAX2(max_prims_per_invocation, prims);
   }
   for (int i = 0; i < shader->vector_length; ++i) {
      total_verts += state->llvm_emitted_vertices[i + (stream * shader->vector_length)];
   }

   output_ptr += state->stream[stream].emitted_vertices * state->vertex_size;
   for (int i = 0; i < shader->vector_length - 1; ++i) {
      int current_verts = state->llvm_emitted_vertices[i + (stream * shader->vector_length)];
      int next_verts = state->llvm_emitted_vertices[i + 1 + (stream * shader->vector_length)];
#if 0
      int j;
      for (j = 0; j < current_verts; ++j) {
         struct vertex_header *vh = (struct vertex_header *)
            (output_ptr + state->vertex_size * (i * next_prim_boundary + j));
         debug_printf("--- %d) [%f, %f, %f, %f]\n", j + vertex_count,
                      vh->data[0][0], vh->data[0][1], vh->data[0][2], vh->data[0][3]);

      }
#endif
      assert(current_verts <= shader->max_output_vertices);
      assert(next_verts <= shader->max_output_vertices);
      if (next_verts) {
         memmove(output_ptr + (vertex_count + current_verts) * state->vertex_size,
                 output_ptr + ((i + 1) * next_prim_boundary) * state->vertex_size,
                 state->vertex_size * next_verts);
      }
      vertex_count += current_verts;
   }

#if 0
   {
      for (int i = 0; i < total_verts; ++i) {
         struct vertex_header *vh = (struct vertex_header *)(output_ptr + state->vertex_size * i);
         debug_printf("%d) Vertex:\n", i);
         for (j = 0; j < shader->info.num_outputs; ++j) {
            unsigned *udata = (unsigned*)vh->data[j];
            debug_printf("    %d) [%f, %f, %f, %f] [%d, %d, %d, %d]\n", j,
                         vh->data[j][0], vh->data[j][1], vh->data[j][2], vh->data[j][3],
                         udata[0], udata[1], udata[2], udata[3]);
         }

      }
   }
#endif

   prim_idx = 0;
   for (int i = 0; i < shader->vector_length; ++i) {
      int num_prims = state->llvm_emitted_primitives[i + (stream * shader->vector_length)];
      for (int j = 0; j < num_prims; ++j) {
         int prim_length =
            state->llvm_prim_lengths[j * shader->num_vertex_streams + stream][i];
         state->stream[stream].primitive_lengths[state->stream[stream].emitted_primitives + prim_idx] =
            prim_length;
         ++prim_idx;
      }
   }

   state->stream[stream].emitted_primitives += total_prims;
   state->stream[stream].emitted_vertices += total_verts;
}


/*
 * Fetch the vertex attribute values for one primitive.
 * num_vertices is vertices/prim (1 for points, 2 for lines, 3 for tris)
 */
#define DEBUG_INPUTS 0
static void
gs_llvm_fetch_input(struct draw_context *draw,
                    const struct draw_geometry_shader *shader,
                    unsigned *indices,
                    unsigned num_vertices,
                    unsigned prim_idx)
{
   struct draw_gs_run_state *state = draw->gs.run_state;
   const unsigned input_vertex_stride = state->input_vertex_stride;
   float (*input_data)[6][PIPE_MAX_SHADER_INPUTS][TGSI_NUM_CHANNELS][TGSI_NUM_CHANNELS] = &state->gs_input->data;

   state->llvm_prim_ids[state->fetched_prim_count] = state->in_prim_idx;

   const float (*input_ptr)[4] = state->input;

   for (unsigned i = 0; i < num_vertices; ++i) {
#if DEBUG_INPUTS
      debug_printf("%d) vertex index = %d (prim idx = %d)\n",
                   i, indices[i], prim_idx);
#endif
      const float (*input)[4] = (const float (*)[4])
         ((const char *)input_ptr + (indices[i] * input_vertex_stride));
      for (unsigned slot = 0; slot < shader->info.num_inputs; ++slot) {
         if (shader->info.input_semantic_name[slot] == TGSI_SEMANTIC_PRIMID) {
            /* skip. we handle system values through gallivm */
            /* NOTE: If we hit this case here it's an ordinary input not a sv,
             * even though it probably should be a sv.
             * Not sure how to set it up as regular input however if that even,
             * would make sense so hack around this later in gallivm.
             */
         } else {
            int vs_slot = draw_gs_get_input_index(
               shader->info.input_semantic_name[slot],
               shader->info.input_semantic_index[slot],
               state->input_info);
            if (vs_slot < 0) {
               debug_printf("VS/GS signature mismatch!\n");
               (*input_data)[i][slot][0][prim_idx] = 0;
               (*input_data)[i][slot][1][prim_idx] = 0;
               (*input_data)[i][slot][2][prim_idx] = 0;
               (*input_data)[i][slot][3][prim_idx] = 0;
            } else {
#if DEBUG_INPUTS
               debug_printf("\tSlot = %d, vs_slot = %d, i = %d:\n",
                            slot, vs_slot, i);
               assert(!util_is_inf_or_nan(input[vs_slot][0]));
               assert(!util_is_inf_or_nan(input[vs_slot][1]));
               assert(!util_is_inf_or_nan(input[vs_slot][2]));
               assert(!util_is_inf_or_nan(input[vs_slot][3]));
#endif
               (*input_data)[i][slot][0][prim_idx] = input[vs_slot][0];
               (*input_data)[i][slot][1][prim_idx] = input[vs_slot][1];
               (*input_data)[i][slot][2][prim_idx] = input[vs_slot][2];
               (*input_data)[i][slot][3][prim_idx] = input[vs_slot][3];
#if DEBUG_INPUTS
               debug_printf("\t\t%f %f %f %f\n",
                            (*input_data)[i][slot][0][prim_idx],
                            (*input_data)[i][slot][1][prim_idx],
                            (*input_data)[i][slot][2][prim_idx],
                            (*input_data)[i][slot][3][prim_idx]);
#endif
            }
         }
      }
   }
}


static void
gs_llvm_prepare(struct draw_context *draw,
                const struct draw_geometry_shader *shader,
                const struct draw_buffer_info *constants)
{
}


static void
gs_llvm_run(struct draw_context *draw,
            const struct draw_geometry_shader *shader,
            unsigned input_primitives, unsigned *out_prims)
{
   struct draw_gs_run_state *state = draw->gs.run_state;
   struct vertex_header *input[PIPE_MAX_VERTEX_STREAMS];
   for (unsigned i = 0; i < shader->num_vertex_streams; i++) {
      char *tmp = (char *)state->gs_output[i];
      tmp += state->stream[i].emitted_vertices * state->vertex_size;
      input[i] = (struct vertex_header *)tmp;
   }

   struct draw_gs_jit_context *jit_context = &draw->llvm->gs_jit_context;
   draw->gs.current_variant->jit_func(jit_context,
                     &draw->llvm->jit_resources[MESA_SHADER_GEOMETRY],
                     state->gs_input->data,
                     input,
                     input_primitives,
                     draw->instance_id,
                     state->llvm_prim_ids,
                     state->invocation_id,
                     draw->pt.user.viewid);

   for (unsigned i = 0; i < shader->num_vertex_streams; i++) {
      out_prims[i] = jit_context->emitted_prims[i];
   }
}

struct draw_geometry_shader *
draw_create_gs_llvm(struct draw_context *draw,
                    const struct pipe_shader_state *state)
{
   struct llvm_geometry_shader *gs = CALLOC_STRUCT(llvm_geometry_shader);

   if (!gs)
      return NULL;

   if (state->type == PIPE_SHADER_IR_TGSI) {
      gs->base.state.tokens = tgsi_dup_tokens(state->tokens);
      if (!gs->base.state.tokens) {
         FREE(gs);
         return NULL;
      }

      tgsi_scan_shader(state->tokens, &gs->base.info);
      gs->base.num_vertex_streams = 1;
      for (unsigned i = 0; i < state->stream_output.num_outputs; i++) {
         if (state->stream_output.output[i].stream >= gs->base.num_vertex_streams)
            gs->base.num_vertex_streams = state->stream_output.output[i].stream + 1;
      }
   } else {
      gs->base.state.ir.nir = state->ir.nir;
      nir_tgsi_scan_shader(state->ir.nir, &gs->base.info, true);
      nir_shader *nir = state->ir.nir;
      gs->base.num_vertex_streams = util_last_bit(nir->info.gs.active_stream_mask);
   }

   gs->variant_key_size =
      draw_gs_llvm_variant_key_size(
         gs->base.info.file_max[TGSI_FILE_SAMPLER]+1,
         gs->base.info.file_max[TGSI_FILE_SAMPLER_VIEW]+1,
         gs->base.info.file_max[TGSI_FILE_IMAGE]+1);

   gs->base.state.type = state->type;
   gs->base.state.stream_output = state->stream_output;
   gs->base.fetch_outputs = gs_llvm_fetch_outputs;
   gs->base.fetch_inputs = gs_llvm_fetch_input;
   gs->base.prepare = gs_llvm_prepare;
   gs->base.run = gs_llvm_run;

   util_shader_variant_list_init(&gs->variants);

   /* TODO: change the input array to handle the following
      vector length, instead of the currently hardcoded
      TGSI_NUM_CHANNELS
   gs->base.vector_length = lp_native_vector_width / 32;*/
   gs->base.vector_length = TGSI_NUM_CHANNELS;

   return &gs->base;
}
