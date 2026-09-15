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

#include "util/u_math.h"
#include "util/u_memory.h"
#include "pipe/p_shader_tokens.h"
#include "pipe/p_context.h"
#include "nir/nir_to_tgsi.h"

#include "draw_private.h"
#include "draw_context.h"
#include "draw_gs.h"

#include "tgsi/tgsi_parse.h"
#include "tgsi/tgsi_scan.h"
#include "tgsi/tgsi_exec.h"

/*#define DEBUG_OUTPUTS 1*/
static void
gs_exec_fetch_outputs(struct draw_context *draw,
                      const struct draw_geometry_shader *shader,
                      unsigned stream,
                      unsigned num_primitives,
                      float (**p_output)[4])
{
   struct tgsi_exec_machine *machine = draw->gs.tgsi.machine;
   struct draw_gs_run_state *state = draw->gs.run_state;
   float (*output)[4];

   output = *p_output;

   /* Unswizzle all output results.
    */

   for (unsigned prim_idx = 0; prim_idx < num_primitives; ++prim_idx) {
      unsigned num_verts_per_prim = machine->Primitives[stream][prim_idx];
      unsigned prim_offset = machine->PrimitiveOffsets[stream][prim_idx];
      state->stream[stream].primitive_lengths[prim_idx + state->stream[stream].emitted_primitives] =
         machine->Primitives[stream][prim_idx];
      state->stream[stream].emitted_vertices += num_verts_per_prim;

      for (unsigned j = 0; j < num_verts_per_prim; j++) {
         int idx = prim_offset + j * shader->info.num_outputs;
#ifdef DEBUG_OUTPUTS
         debug_printf("%d/%d) Output vert:\n", stream, idx / shader->info.num_outputs);
#endif
         for (unsigned slot = 0; slot < shader->info.num_outputs; slot++) {
            output[slot][0] = machine->Outputs[idx + slot].xyzw[0].f[0];
            output[slot][1] = machine->Outputs[idx + slot].xyzw[1].f[0];
            output[slot][2] = machine->Outputs[idx + slot].xyzw[2].f[0];
            output[slot][3] = machine->Outputs[idx + slot].xyzw[3].f[0];
#ifdef DEBUG_OUTPUTS
            debug_printf("\t%d: %f %f %f %f\n", slot,
                         output[slot][0],
                         output[slot][1],
                         output[slot][2],
                         output[slot][3]);
#endif
         }
         output = (float (*)[4])((char *)output + state->vertex_size);
      }
   }
   *p_output = output;
   state->stream[stream].emitted_primitives += num_primitives;
}


#define DEBUG_INPUTS 0
static void
gs_exec_fetch_input(struct draw_context *draw,
                    const struct draw_geometry_shader *shader,
                    unsigned *indices,
                    unsigned num_vertices,
                    unsigned prim_idx)
{
   struct tgsi_exec_machine *machine = draw->gs.tgsi.machine;
   struct draw_gs_run_state *state = draw->gs.run_state;
   const unsigned input_vertex_stride = state->input_vertex_stride;

   int primid_sv = machine->SysSemanticToIndex[TGSI_SEMANTIC_PRIMID];
   if (primid_sv != -1) {
      for (unsigned j = 0; j < TGSI_QUAD_SIZE; j++)
         machine->SystemValue[primid_sv].xyzw[0].i[j] = state->in_prim_idx;
   }

   const float (*input_ptr)[4] = state->input;

   for (unsigned i = 0; i < num_vertices; ++i) {
#if DEBUG_INPUTS
      debug_printf("%d) vertex index = %d (prim idx = %d)\n",
                   i, indices[i], prim_idx);
#endif
      const float (*input)[4] = (const float (*)[4])
         ((const char *)input_ptr + (indices[i] * input_vertex_stride));
      for (unsigned slot = 0; slot < shader->info.num_inputs; ++slot) {
         unsigned idx = i * TGSI_EXEC_MAX_INPUT_ATTRIBS + slot;
         if (shader->info.input_semantic_name[slot] == TGSI_SEMANTIC_PRIMID) {
            machine->Inputs[idx].xyzw[0].u[prim_idx] = state->in_prim_idx;
            machine->Inputs[idx].xyzw[1].u[prim_idx] = state->in_prim_idx;
            machine->Inputs[idx].xyzw[2].u[prim_idx] = state->in_prim_idx;
            machine->Inputs[idx].xyzw[3].u[prim_idx] = state->in_prim_idx;
         } else {
            /* TODO: Move this call out of the for(i) loop */
            int vs_slot = draw_gs_get_input_index(
               shader->info.input_semantic_name[slot],
               shader->info.input_semantic_index[slot],
               state->input_info);
            if (vs_slot < 0) {
               debug_printf("VS/GS signature mismatch!\n");
               machine->Inputs[idx].xyzw[0].f[prim_idx] = 0;
               machine->Inputs[idx].xyzw[1].f[prim_idx] = 0;
               machine->Inputs[idx].xyzw[2].f[prim_idx] = 0;
               machine->Inputs[idx].xyzw[3].f[prim_idx] = 0;
            } else {
#if DEBUG_INPUTS
               debug_printf("\tSlot = %d, vs_slot = %d, idx = %d:\n",
                            slot, vs_slot, idx);
               assert(!util_is_inf_or_nan(input[vs_slot][0]));
               assert(!util_is_inf_or_nan(input[vs_slot][1]));
               assert(!util_is_inf_or_nan(input[vs_slot][2]));
               assert(!util_is_inf_or_nan(input[vs_slot][3]));
#endif
               machine->Inputs[idx].xyzw[0].f[prim_idx] = input[vs_slot][0];
               machine->Inputs[idx].xyzw[1].f[prim_idx] = input[vs_slot][1];
               machine->Inputs[idx].xyzw[2].f[prim_idx] = input[vs_slot][2];
               machine->Inputs[idx].xyzw[3].f[prim_idx] = input[vs_slot][3];
#if DEBUG_INPUTS
               debug_printf("\t\t%f %f %f %f\n",
                            machine->Inputs[idx].xyzw[0].f[prim_idx],
                            machine->Inputs[idx].xyzw[1].f[prim_idx],
                            machine->Inputs[idx].xyzw[2].f[prim_idx],
                            machine->Inputs[idx].xyzw[3].f[prim_idx]);
#endif
            }
         }
      }
   }
}


static void
gs_exec_prepare(struct draw_context *draw,
                const struct draw_geometry_shader *shader,
                const struct draw_buffer_info *constants)
{
   struct tgsi_exec_machine *machine = draw->gs.tgsi.machine;
   tgsi_exec_set_constant_buffers(machine, PIPE_MAX_CONSTANT_BUFFERS,
                                  (const struct tgsi_exec_consts_info *)constants);
}


static void
gs_exec_run(struct draw_context *draw,
            const struct draw_geometry_shader *shader,
            unsigned input_primitives,
            unsigned *out_prims)
{
   struct tgsi_exec_machine *machine = draw->gs.tgsi.machine;

   if (shader->info.uses_invocationid) {
      unsigned i = machine->SysSemanticToIndex[TGSI_SEMANTIC_INVOCATIONID];
      for (int j = 0; j < TGSI_QUAD_SIZE; j++)
         machine->SystemValue[i].xyzw[0].i[j] = draw->gs.run_state->invocation_id;
   }

   /* run interpreter */
   tgsi_exec_machine_run(machine, 0);

   for (int i = 0; i < 4; i++)
      out_prims[i] = machine->OutputPrimCount[i];
}


struct draw_geometry_shader *
draw_create_gs_exec(struct draw_context *draw,
                    const struct pipe_shader_state *state)
{
   struct draw_geometry_shader *gs = CALLOC_STRUCT(draw_geometry_shader);

   if (!gs)
      return NULL;

   if (state->type == PIPE_SHADER_IR_NIR) {
      gs->state.type = PIPE_SHADER_IR_TGSI;
      gs->num_vertex_streams =
         util_last_bit(state->ir.nir->info.gs.active_stream_mask);
      gs->state.tokens = nir_to_tgsi(state->ir.nir, draw->pipe->screen);
   } else {
      assert(state->type == PIPE_SHADER_IR_TGSI);
      gs->state.type = state->type;

      /* we need to keep a local copy of the tokens */
      gs->state.tokens = tgsi_dup_tokens(state->tokens);
      if (!gs->state.tokens) {
         FREE(gs);
         return NULL;
      }

      gs->num_vertex_streams = 1;
      for (unsigned i = 0; i < state->stream_output.num_outputs; i++) {
         if (state->stream_output.output[i].stream >= gs->num_vertex_streams)
            gs->num_vertex_streams = state->stream_output.output[i].stream + 1;
      }
   }

   tgsi_scan_shader(gs->state.tokens, &gs->info);

   gs->state.stream_output = state->stream_output;
   gs->fetch_outputs = gs_exec_fetch_outputs;
   gs->fetch_inputs = gs_exec_fetch_input;
   gs->prepare = gs_exec_prepare;
   gs->run = gs_exec_run;

   gs->vector_length = 1;

   return gs;
}
