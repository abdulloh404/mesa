/*
 * Copyright 2016 Red Hat.
 *
 * SPDX-License-Identifier: MIT
 */

#include "sp_context.h"
#include "sp_nir_buffer.h"
#include "sp_texture.h"

#include "util/format/u_format.h"
#include "util/u_math.h"
#include "nir.h"
#include "nir_exec.h"

/* True if the shader-buffer view's [offset, offset+size) range lies within its
 * backing buffer. */
static inline bool
bview_in_bounds(const struct pipe_shader_buffer *bview)
{
   return bview->buffer &&
          bview->buffer_offset <= bview->buffer->width0 &&
          bview->buffer_size   <= bview->buffer->width0 - bview->buffer_offset;
}

void *
sp_buffer_lookup(const struct sp_buffer *buf,
                 uint32_t unit,
                 uint32_t *size)
{
   *size = 0;
   if (unit >= PIPE_MAX_SHADER_BUFFERS)
      return NULL;

   const struct pipe_shader_buffer *bview = &buf->sp_bview[unit];
   if (!bview_in_bounds(bview))
      return NULL;

   struct softpipe_resource *spr = softpipe_resource(bview->buffer);
   *size = bview->buffer_size;
   return (char *)spr->data + bview->buffer_offset;
}

/* Stage-agnostic (FS/CS) nir_exec buffer/memory callbacks; softpipe is reached
 * via the exec's private_data and the binding stage via the shader info. */
static void
exec_load_ubo(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct softpipe_context *softpipe = state->exec->private_data;
   mesa_shader_stage stage = state->exec->s->info.stage;
   /* The block index is dynamically uniform (read lane 0), but the byte offset
    * may be divergent -- e.g. ubo.values[gl_LocalInvocationIndex] indexes the
    * UBO per lane -- so it must be read per lane. */
   uint32_t block = *(uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   uint32_t *offset = (uint32_t *)nir_exec_def_storage(state, instr->src[1].ssa, 0);

   assert(block < PIPE_MAX_CONSTANT_BUFFERS);
   const struct sp_consts_info *cb = &softpipe->mapped_constants[stage][block];

   for (int c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(state, &instr->def, c);
      nir_exec_foreach_wave(w) {
         /* successive components are one 32-bit word apart in the buffer */
         uint32_t comp_off = offset[w] + c * sizeof(uint32_t);
         uint32_t val = 0;
         /* in-bounds words only; out-of-range reads return 0 (robustness) */
         if (cb->ptr && comp_off + sizeof(uint32_t) <= cb->size)
            val = *(const uint32_t *)((const char *)cb->ptr + comp_off);
         dst[w] = val;
      }
   }
}


/* Validated host pointer for a `bytes`-sized access at byte `offset` into a
 * buffer of `size` bytes, or NULL if it would fall out of range.  Shared by
 * the SSBO load/store callbacks (mirrors the bounds test in tgsi_exec). */
static inline void *
ssbo_ptr(void *base, uint32_t size, uint32_t offset, uint32_t bytes)
{
   if (!base || bytes > size || offset > size - bytes)
      return NULL;
   return (char *)base + offset;
}

static void
exec_load_ssbo(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct softpipe_context *softpipe = state->exec->private_data;
   mesa_shader_stage stage = state->exec->s->info.stage;
   /* The binding is uniform; the byte offset may be divergent, so it is read
    * per lane below.  Matches tgsi_exec.c:exec_load_membuf. */
   uint32_t binding = *(uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   uint32_t size;
   void *base = sp_buffer_lookup(&softpipe->buffers[stage], binding, &size);

   uint32_t *off = (uint32_t *)nir_exec_def_storage(state, instr->src[1].ssa, 0);
   /* The whole vector must fit or the lane reads zero (all-or-nothing). */
   uint32_t bytes = instr->def.num_components * sizeof(uint32_t);

   nir_exec_foreach_wave(w) {
      const uint32_t *src = ssbo_ptr(base, size, off[w], bytes);
      for (int c = 0; c < instr->def.num_components; c++)
         nir_exec_def_storage(state, &instr->def, c)[w] = src ? src[c] : 0;
   }
}

static void
exec_store_ssbo(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct softpipe_context *softpipe = state->exec->private_data;
   mesa_shader_stage stage = state->exec->s->info.stage;
   nir_def *value = instr->src[0].ssa;
   uint32_t binding = *(uint32_t *)nir_exec_def_storage(state, instr->src[1].ssa, 0);
   uint32_t size;
   void *base = sp_buffer_lookup(&softpipe->buffers[stage], binding, &size);

   uint32_t *off = (uint32_t *)nir_exec_def_storage(state, instr->src[2].ssa, 0);
   uint32_t write_mask = nir_intrinsic_write_mask(instr);

   /* Stores are side effects: only active, non-helper, non-killed lanes write. */
   nir_exec_mask_t lanes =
      state->cursor.exec_mask & state->cursor.current_non_helper_mask;

   nir_exec_foreach_active(w, lanes) {
      for (int c = 0; c < value->num_components; c++) {
         if (!(write_mask & (1u << c)))
            continue;
         /* per-component fit, matching tgsi_exec.c:exec_store_membuf */
         uint32_t *dst = ssbo_ptr(base, size, off[w] + c * sizeof(uint32_t),
                                  sizeof(uint32_t));
         if (dst)
            *dst = ((uint32_t *)nir_exec_def_storage(state, value, c))[w];
      }
   }
}


/* Handles both ssbo_atomic and ssbo_atomic_swap.  Source layout is
 * { buffer_idx, offset, data } for a plain atomic and
 * { buffer_idx, offset, compare, data } for CompSwap (src[2] is the first
 * data parameter == compare, src[3] is the second == the value to write;
 * see nir_intrinsics.py).  sp_atomic_rmw(cmpxchg) does
 * "if (old == cmp) *mem = data", so data comes from src[3] and the compare
 * from src[2]. */
static void
exec_ssbo_atomic(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct softpipe_context *softpipe = state->exec->private_data;
   mesa_shader_stage stage = state->exec->s->info.stage;
   nir_atomic_op op = nir_intrinsic_atomic_op(instr);
   uint32_t binding = *(uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   uint32_t size;
   void *base = sp_buffer_lookup(&softpipe->buffers[stage], binding, &size);

   bool swap = instr->intrinsic == nir_intrinsic_ssbo_atomic_swap;
   uint32_t *off = (uint32_t *)nir_exec_def_storage(state, instr->src[1].ssa, 0);
   /* CompSwap writes src[3] (the new value); a plain atomic uses src[2]. */
   uint32_t *data = (uint32_t *)nir_exec_def_storage(
      state, swap ? instr->src[3].ssa : instr->src[2].ssa, 0);
   uint32_t *cmp = swap
      ? (uint32_t *)nir_exec_def_storage(state, instr->src[2].ssa, 0) : NULL;
   uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);

   /* Atomics are side effects: only active, non-helper, non-killed lanes run. */
   nir_exec_mask_t lanes =
      state->cursor.exec_mask & state->cursor.current_non_helper_mask;

   nir_exec_foreach_active(w, lanes) {
      uint32_t *mem = ssbo_ptr(base, size, off[w], sizeof(uint32_t));
      if (!mem)
         continue;
      dst[w] = nir_exec_atomic_rmw(op, mem, data[w], cmp ? cmp[w] : 0);
   }
}


/* get_ssbo_size: byte size of the bound buffer, used to lower an unsized
 * array's .length().  The binding is uniform, so broadcast to all lanes. */
static void
exec_get_ssbo_size(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct softpipe_context *softpipe = state->exec->private_data;
   mesa_shader_stage stage = state->exec->s->info.stage;
   uint32_t binding = *(uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   uint32_t size;
   sp_buffer_lookup(&softpipe->buffers[stage], binding, &size);

   uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);
   nir_exec_foreach_wave(w)
      dst[w] = size;
}


void
sp_nir_init_buffer_funcs(struct softpipe_context *softpipe)
{
   softpipe->nir_cb.load_ubo = exec_load_ubo;
   softpipe->nir_cb.load_ssbo = exec_load_ssbo;
   softpipe->nir_cb.store_ssbo = exec_store_ssbo;
   softpipe->nir_cb.ssbo_atomic = exec_ssbo_atomic;
   softpipe->nir_cb.ssbo_atomic_swap = exec_ssbo_atomic;
   softpipe->nir_cb.get_ssbo_size = exec_get_ssbo_size;
}
