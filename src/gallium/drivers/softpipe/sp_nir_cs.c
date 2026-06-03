/*
 * Copyright 2016 Red Hat
 * SPDX-License-Identifier: MIT
 */

#include "util/u_inlines.h"
#include "util/u_math.h"
#include "util/u_memory.h"
#include "pipe/p_shader_tokens.h"
#include "draw/draw_context.h"
#include "draw/draw_vertex.h"
#include "nir.h"
#include "nir_exec.h"
#include "sp_context.h"
#include "sp_screen.h"
#include "sp_state.h"
#include "sp_nir_cs.h"
#include "sp_nir_buffer.h"
#include "sp_texture.h"
#include "sp_nir_tex_sample.h"
#include "sp_tex_tile_cache.h"


/* A 3D index/dimension triple (local & global ids, block & grid dims). */
struct uvec3 {
   int x;
   int y;
   int z;
};

/* Workgroup-wide constants: identical for every invocation in the dispatch. */
struct block {
   struct uvec3 size;   /* workgroup dimensions */
   struct uvec3 grid;   /* number of workgroups */
   uint8_t *shared;     /* shared memory (may be NULL) */
   uint32_t shared_size;
};

/* One quad (WAVESIZE lanes) of x-contiguous invocations; lane w holds local id
 * local.x + w.  Reached by the interpreter via nir_exec_state::invocation_slot. */
struct cs_thread {
   struct uvec3 local;          /* lane-0 local id within the workgroup */
   struct uvec3 wg;             /* current workgroup id */
   nir_exec_mask_t lane_mask;   /* valid lanes (block edge < WAVESIZE) */
   bool done;                   /* finished (HALT) this workgroup */
   const struct block *block;   /* workgroup-wide constants */
};

/* Write `val` to def component `c` on every lane. */
static void
broadcast_comp(nir_exec_state *state, nir_intrinsic_instr *instr,
               int c, uint32_t val)
{
   uint32_t *dst = nir_exec_def_storage(state, &instr->def, c);
   nir_exec_foreach_wave(w)
      dst[w] = val;
}

/* Broadcast a uniform triple across all lanes (sizes / ids). */
static void
store_uvec(nir_exec_state *state, nir_intrinsic_instr *instr, struct uvec3 v)
{
   const int n = MIN2((int)instr->def.num_components, 3);
   if (n >= 1) broadcast_comp(state, instr, 0, v.x);
   if (n >= 2) broadcast_comp(state, instr, 1, v.y);
   if (n >= 3) broadcast_comp(state, instr, 2, v.z);
}

/* Resolve a bounds-checked pointer into shared memory, or NULL if out of range. */
static inline void *
shared_ptr(const struct cs_thread *t, uint32_t offset, uint32_t bytes)
{
   const struct block *b = t->block;
   if (!b->shared || bytes > b->shared_size || offset > b->shared_size - bytes)
      return NULL;
   return b->shared + offset;
}

/* Resolve the grid dimensions, reading from the indirect buffer if present. */
static void
fill_grid_size(struct pipe_context *context,
               const struct pipe_grid_info *info,
               uint32_t grid_size[3])
{
   struct pipe_transfer *transfer;
   uint32_t *params;
   if (!info->indirect) {
      grid_size[0] = info->grid[0];
      grid_size[1] = info->grid[1];
      grid_size[2] = info->grid[2];
      return;
   }
   params = pipe_buffer_map_range(context, info->indirect,
                                  info->indirect_offset,
                                  3 * sizeof(uint32_t),
                                  PIPE_MAP_READ,
                                  &transfer);

   if (!transfer)
      return;

   grid_size[0] = params[0];
   grid_size[1] = params[1];
   grid_size[2] = params[2];
   pipe_buffer_unmap(context, transfer);
}

/* Load gl_LocalInvocationID; component x varies per lane (x-contiguous quad). */
static void
exec_load_local_invocation_id(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   const struct cs_thread *t = state->invocation_slot;
   const int n = MIN2((int)instr->def.num_components, 3);
   if (n >= 1) {
      uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);
      nir_exec_foreach_wave(w)
         dst[w] = (uint32_t)(t->local.x + w);
   }
   if (n >= 2) broadcast_comp(state, instr, 1, t->local.y);
   if (n >= 3) broadcast_comp(state, instr, 2, t->local.z);
}

/* Load gl_LocalInvocationIndex = (z*H + y)*W + x. */
static void
exec_load_local_invocation_index(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   const struct cs_thread *t = state->invocation_slot;
   const struct block *blk = t->block;
   uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);
   const uint32_t row = (t->local.z * blk->size.y + t->local.y) * blk->size.x;
   nir_exec_foreach_wave(w)
      dst[w] = row + t->local.x + w;
}

/* Load gl_GlobalInvocationID = wg*size + local; component x varies per lane. */
static void
exec_load_global_invocation_id(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   const struct cs_thread *t = state->invocation_slot;
   const struct block *blk = t->block;
   const int gx = t->wg.x * blk->size.x + t->local.x;
   const int gy = t->wg.y * blk->size.y + t->local.y;
   const int gz = t->wg.z * blk->size.z + t->local.z;
   const int n = MIN2((int)instr->def.num_components, 3);
   if (n >= 1) {
      uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);
      nir_exec_foreach_wave(w)
         dst[w] = (uint32_t)(gx + w);
   }
   if (n >= 2) broadcast_comp(state, instr, 1, gy);
   if (n >= 3) broadcast_comp(state, instr, 2, gz);
}

/* Load gl_WorkGroupID. */
static void
exec_load_workgroup_id(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   const struct cs_thread *t = state->invocation_slot;
   store_uvec(state, instr, t->wg);
}

/* Load gl_NumWorkGroups. */
static void
exec_load_num_workgroups(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   const struct cs_thread *t = state->invocation_slot;
   store_uvec(state, instr, t->block->grid);
}

/* Load gl_WorkGroupSize. */
static void
exec_load_workgroup_size(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   const struct cs_thread *t = state->invocation_slot;
   store_uvec(state, instr, t->block->size);
}

/* Load the base workgroup id -- always 0 (softpipe has no multi-dispatch base). */
static void
exec_load_base_workgroup_id(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   store_uvec(state, instr, (struct uvec3){0, 0, 0});
}

static void
exec_load_shared(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   const struct cs_thread *t = state->invocation_slot;
   uint32_t base = nir_intrinsic_has_base(instr) ? nir_intrinsic_base(instr) : 0;
   uint32_t *off = (uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   uint32_t bytes = instr->def.num_components * sizeof(uint32_t);

   nir_exec_foreach_wave(w) {
      const uint32_t *src = shared_ptr(t, base + off[w], bytes);
      for (int c = 0; c < instr->def.num_components; c++)
         nir_exec_def_storage(state, &instr->def, c)[w] = src ? src[c] : 0;
   }
}

static void
exec_store_shared(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   const struct cs_thread *t = state->invocation_slot;
   nir_def *value = instr->src[0].ssa;
   uint32_t base = nir_intrinsic_has_base(instr) ? nir_intrinsic_base(instr) : 0;
   uint32_t *off = (uint32_t *)nir_exec_def_storage(state, instr->src[1].ssa, 0);
   uint32_t write_mask = nir_intrinsic_write_mask(instr);

   /* Stores are side effects: only active, non-helper, non-killed lanes write. */
   nir_exec_mask_t lanes =
      state->cursor.exec_mask & state->cursor.current_non_helper_mask;

   nir_exec_foreach_active(w, lanes) {
      for (int c = 0; c < value->num_components; c++) {
         if (!(write_mask & (1u << c)))
            continue;
         uint32_t *dst = shared_ptr(t, base + off[w] + c * sizeof(uint32_t),
                                    sizeof(uint32_t));
         if (dst)
            *dst = ((uint32_t *)nir_exec_def_storage(state, value, c))[w];
      }
   }
}

/* Execute a shared atomic / atomic_swap.  Operands (no binding, unlike SSBO):
 * src[0]=offset, src[1]=data (compare for swap), src[2]=swap value;
 * nir_exec_atomic_rmw(op, mem, data, cmp) maps swap to data=src[2], cmp=src[1]. */
static void
exec_shared_atomic(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   const struct cs_thread *t = state->invocation_slot;
   nir_atomic_op op = nir_intrinsic_atomic_op(instr);

   uint32_t base = nir_intrinsic_has_base(instr) ? nir_intrinsic_base(instr) : 0;
   uint32_t *off = (uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   uint32_t *operand = (uint32_t *)nir_exec_def_storage(state, instr->src[1].ssa, 0);
   uint32_t *swapval = instr->intrinsic == nir_intrinsic_shared_atomic_swap ?
                       (uint32_t *)nir_exec_def_storage(state, instr->src[2].ssa, 0) : NULL;

   uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);

   nir_exec_mask_t lanes = state->cursor.exec_mask & state->cursor.current_non_helper_mask;

   nir_exec_foreach_active(w, lanes) {
      uint32_t *mem = shared_ptr(t, base + off[w], sizeof(uint32_t));
      if (!mem)
         continue;
      dst[w] = swapval ? nir_exec_atomic_rmw(op, mem, swapval[w], operand[w])
                       : nir_exec_atomic_rmw(op, mem, operand[w], 0);
   }
}

/* Run one workgroup under the cooperative barrier model: each round runs every
 * unfinished thread, and a thread that hits a barrier resumes next round, so all
 * arrive before any proceeds. */
static void
run_workgroup(struct sp_compute_shader *cs, nir_exec_state **states,
              struct cs_thread *threads, int num_threads,
              int wg_x, int wg_y, int wg_z)
{
   for (int i = 0; i < num_threads; i++) {
      threads[i].wg = (struct uvec3){wg_x, wg_y, wg_z};
      threads[i].done = false;
      states[i]->invocation_slot = &threads[i];
   }

   /* First round starts each thread fresh; later rounds resume past the barrier. */
   bool first = true, again;
   do {
      again = false;
      for (int i = 0; i < num_threads; i++) {
         if (threads[i].done)
            continue;
         nir_exec_status st = first
            ? nir_exec_run(cs->exec, states[i], threads[i].lane_mask,
                           threads[i].lane_mask)
            : nir_exec_resume(cs->exec, states[i]);
         if (st == NIR_EXEC_STATUS_BARRIER)
            again = true;            /* hit barrier; needs another round */
         else
            threads[i].done = true;  /* finished */
      }
      first = false;
   } while (again);
}

/* Dispatch the bound compute shader over the whole grid. */
static void
launch_grid(struct softpipe_context *softpipe, const struct pipe_grid_info *info)
{
   struct sp_compute_shader *cs = softpipe->cs;

   /* Workgroup (block) dims come straight from the NIR's declared local size. */
   const int bw = cs->nir->info.workgroup_size[0];
   const int bh = cs->nir->info.workgroup_size[1];
   const int bd = cs->nir->info.workgroup_size[2];
   const int num_threads = DIV_ROUND_UP(bw, NIR_EXEC_WAVESIZE) * bh * bd;

   uint32_t grid_size[3] = {0};
   fill_grid_size(&softpipe->pipe, info, grid_size);

   uint32_t shared_size = cs->shader.static_shared_mem + info->variable_shared_mem;
   uint8_t *shared = shared_size ? CALLOC(1, shared_size) : NULL;

   struct block blk = {
      .size = {bw, bh, bd},
      .grid = {grid_size[0], grid_size[1], grid_size[2]},
      .shared = shared,
      .shared_size = shared_size,
   };

   nir_exec_state **states = CALLOC(num_threads, sizeof(*states));
   struct cs_thread *threads = CALLOC(num_threads, sizeof(*threads));
   if (!states || !threads) {
      FREE(states);
      FREE(threads);
      FREE(shared);
      return;
   }

   int idx = 0;
   for (int lz = 0; lz < bd; lz++) {
      for (int ly = 0; ly < bh; ly++) {
         for (int lx = 0; lx < bw; lx += NIR_EXEC_WAVESIZE) {
            states[idx] = nir_exec_create_state(cs->exec);
            threads[idx] = (struct cs_thread){
               .local = {lx, ly, lz},
               .lane_mask = (1u << MIN2(NIR_EXEC_WAVESIZE, bw - lx)) - 1,
               .block = &blk,
            };
            idx++;
         }
      }
   }

   for (uint32_t gz = 0; gz < grid_size[2]; gz++)
      for (uint32_t gy = 0; gy < grid_size[1]; gy++)
         for (uint32_t gx = 0; gx < grid_size[0]; gx++)
            run_workgroup(cs, states, threads, num_threads, gx, gy, gz);

   if (softpipe->active_statistics_queries) {
      softpipe->pipeline_statistics.cs_invocations +=
         grid_size[0] * grid_size[1] * grid_size[2];
   }

   for (int i = 0; i < num_threads; i++)
      nir_exec_destroy_state(states[i]);

   FREE(states);
   FREE(threads);
   FREE(shared);
}

/* Register the CS-only system-value and shared-memory callbacks on the shared
 * nir_cb.  Bound once at context create: these intrinsics are CS-only, so they
 * coexist with the other stages' callbacks and never need per-dispatch rebind. */
void
sp_nir_init_compute_funcs(struct softpipe_context *softpipe)
{
   softpipe->nir_cb.load_local_invocation_id = exec_load_local_invocation_id;
   softpipe->nir_cb.load_local_invocation_index = exec_load_local_invocation_index;
   softpipe->nir_cb.load_global_invocation_id = exec_load_global_invocation_id;
   softpipe->nir_cb.load_workgroup_id = exec_load_workgroup_id;
   softpipe->nir_cb.load_num_workgroups = exec_load_num_workgroups;
   softpipe->nir_cb.load_workgroup_size = exec_load_workgroup_size;
   softpipe->nir_cb.load_base_workgroup_id = exec_load_base_workgroup_id;
   softpipe->nir_cb.load_shared = exec_load_shared;
   softpipe->nir_cb.store_shared = exec_store_shared;
   softpipe->nir_cb.shared_atomic = exec_shared_atomic;
   softpipe->nir_cb.shared_atomic_swap = exec_shared_atomic;
}

void
softpipe_launch_grid(struct pipe_context *context,
                     const struct pipe_grid_info *info)
{
   struct softpipe_context *softpipe = softpipe_context(context);
   struct sp_compute_shader *cs = softpipe->cs;

   /* Compute runs through the nir_exec interpreter. */
   if (cs->exec)
      launch_grid(softpipe, info);
}
