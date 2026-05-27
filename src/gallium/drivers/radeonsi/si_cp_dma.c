/*
 * Copyright 2013 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "si_pipe.h"
#include "gfx/si_gfx.h"
#include "sid.h"
#include "si_build_pm4.h"
#include "ac_cmdbuf_cp.h"

#include "ac_cmdbuf_cp_dma.h"

void si_cp_dma_wait_for_idle(struct si_context *sctx, struct radeon_cmdbuf *cs)
{
   /* Only PFP/ME allows the sync flag. MEC always syncs. */
   if (!sctx->is_gfx_queue && sctx->gfx_level >= GFX7)
      return;

   ac_emit_cp_dma_wait_for_idle(&sctx->screen->info, &cs->current);
}

static uint32_t si_cp_dma_prepare(struct si_context *sctx, struct pipe_resource *dst,
                                  struct pipe_resource *src)

{
   si_need_gfx_cs_space(sctx, 0, 0);

   /* This must be done after need_cs_space. */
   radeon_add_to_buffer_list(sctx, &sctx->gfx_cs, si_resource(dst),
                             RADEON_USAGE_WRITE | RADEON_PRIO_CP_DMA);
   if (src)
      radeon_add_to_buffer_list(sctx, &sctx->gfx_cs, si_resource(src),
                                RADEON_USAGE_READ | RADEON_PRIO_CP_DMA);

   /* Flush the caches for the first copy only.
    * Also wait for the previous CP DMA operations.
    */
   si_emit_barrier_direct(sctx, 0);

   uint32_t flags = 0;

   /* Wait for previous CP DMA destinations if it isn't a clear */
   if (!src)
      flags |= AC_CP_DMA_RAW_WAIT;

   /* Do the synchronization after the last dma, so that all data
    * is written to memory.
    * Only PFP/ME allows the sync flag. MEC always syncs.
    */
   if (sctx->is_gfx_queue || sctx->gfx_level == GFX6)
      flags |= AC_CP_DMA_SYNC;

   return flags;
}

void si_cp_dma_clear_buffer(struct si_context *sctx, struct radeon_cmdbuf *cs,
                            struct pipe_resource *dst, uint64_t offset, uint64_t size,
                            unsigned value)
{
   struct si_resource *sdst = si_resource(dst);
   uint64_t va = sdst->gpu_address + offset;

   assert(!sctx->screen->info.cp_sdma_ge_use_system_memory_scope);
   assert(size && size % 4 == 0);

   if (!sctx->screen->info.cp_dma_use_L2)
      si_set_barrier_flags(sctx, SI_BARRIER_INV_L2);

   /* Mark the buffer range of destination as valid (initialized),
    * so that transfer_map knows it should wait for the GPU when mapping
    * that range. */
   util_range_add(dst, &sdst->valid_buffer_range, offset, offset + size);

   const uint32_t flags = si_cp_dma_prepare(sctx, dst, NULL);

   ac_emit_cp_dma_fill_memory(&sctx->screen->info, &cs->current, va, size,
                              value, flags);


   sctx->num_cp_dma_calls++;
}

static uint64_t si_cp_dma_get_realign_va(struct si_context *sctx)
{
   if (!sctx->screen->info.cp_dma_needs_realign)
      return 0;

   unsigned scratch_size = SI_CPDMA_ALIGNMENT * 2;

   /* Use the scratch buffer as the dummy buffer. The 3D engine should be
    * idle at this point.
    */
   if (!sctx->scratch_buffer || sctx->scratch_buffer->b.b.width0 < scratch_size) {
      si_resource_reference(&sctx->scratch_buffer, NULL);
      sctx->scratch_buffer = si_aligned_buffer_create(&sctx->screen->b,
                                                      PIPE_RESOURCE_FLAG_UNMAPPABLE | SI_RESOURCE_FLAG_DRIVER_INTERNAL |
                                                      SI_RESOURCE_FLAG_DISCARDABLE,
                                                      PIPE_USAGE_DEFAULT, scratch_size, 256);
      if (!sctx->scratch_buffer)
         return 0;

      si_mark_atom_dirty(sctx, &sctx->atoms.s.scratch_state);
   }

   return sctx->scratch_buffer->gpu_address;
}

/**
 * Do memcpy between buffers using CP DMA.
 */
void si_cp_dma_copy_buffer(struct si_context *sctx, struct pipe_resource *dst,
                           struct pipe_resource *src, uint64_t dst_offset, uint64_t src_offset,
                           unsigned size)
{
   assert(size);
   assert(dst && src);

   if (!sctx->screen->info.cp_dma_use_L2)
      si_set_barrier_flags(sctx, SI_BARRIER_INV_L2);

   /* Mark the buffer range of destination as valid (initialized),
    * so that transfer_map knows it should wait for the GPU when mapping
    * that range.
    */
   util_range_add(dst, &si_resource(dst)->valid_buffer_range, dst_offset, dst_offset + size);

   dst_offset += si_resource(dst)->gpu_address;
   src_offset += si_resource(src)->gpu_address;

   /* TMZ handling */
   if (unlikely(radeon_uses_secure_bos(sctx->ws))) {
      bool secure = si_resource(src)->flags & RADEON_FLAG_ENCRYPTED;
      assert(!secure || si_resource(dst)->flags & RADEON_FLAG_ENCRYPTED);
      if (secure != sctx->ws->cs_is_secure(&sctx->gfx_cs)) {
         si_flush_gfx_cs(sctx, RADEON_FLUSH_ASYNC_START_NEXT_GFX_IB_NOW |
                               RADEON_FLUSH_TOGGLE_SECURE_SUBMISSION, NULL);
      }
   }

   const uint64_t realign_va = si_cp_dma_get_realign_va(sctx);
   const uint32_t flags = si_cp_dma_prepare(sctx, dst, src);

   ac_emit_cp_dma_copy_memory(&sctx->screen->info, &sctx->gfx_cs.current,
                              src_offset, dst_offset, size, realign_va, flags);


   sctx->num_cp_dma_calls++;
}

void si_cp_write_data(struct si_context *sctx, struct si_resource *buf, unsigned offset,
                      unsigned size, unsigned dst_sel, unsigned engine, const void *data)
{
   struct radeon_cmdbuf *cs = &sctx->gfx_cs;

   assert(offset % 4 == 0);
   assert(size % 4 == 0);

   if (sctx->gfx_level == GFX6 && dst_sel == V_371_MEMORY)
      dst_sel = V_371_MEM_GRBM;

   radeon_add_to_buffer_list(sctx, cs, buf, RADEON_USAGE_WRITE | RADEON_PRIO_CP_DMA);
   uint64_t va = buf->gpu_address + offset;

   ac_emit_cp_write_data(&cs->current, engine, dst_sel, va, size / 4,
                         (const uint32_t *)data, false);
}

void si_cp_copy_data(struct si_context *sctx, struct radeon_cmdbuf *cs, unsigned dst_sel,
                     struct si_resource *dst, unsigned dst_offset, unsigned src_sel,
                     struct si_resource *src, unsigned src_offset)
{
   /* cs can point to the compute IB, which has the buffer list in gfx_cs. */
   if (dst) {
      radeon_add_to_buffer_list(sctx, &sctx->gfx_cs, dst, RADEON_USAGE_WRITE | RADEON_PRIO_CP_DMA);
   }
   if (src) {
      radeon_add_to_buffer_list(sctx, &sctx->gfx_cs, src, RADEON_USAGE_READ | RADEON_PRIO_CP_DMA);
   }

   uint64_t dst_va = (dst ? dst->gpu_address : 0ull) + dst_offset;
   uint64_t src_va = (src ? src->gpu_address : 0ull) + src_offset;

   ac_emit_cp_copy_data(&cs->current, src_sel, dst_sel, src_va, dst_va,
                        AC_CP_COPY_DATA_WR_CONFIRM, false);
}
