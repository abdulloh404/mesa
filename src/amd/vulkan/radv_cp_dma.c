/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * based on si_state.c
 * Copyright © 2015 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "radv_cp_dma.h"
#include "ac_cmdbuf_cp_dma.h"
#include "radv_buffer.h"
#include "radv_cs.h"
#include "radv_debug.h"

void
radv_cs_cp_dma_prefetch(const struct radv_device *device, struct radv_cmd_stream *cs, uint64_t va, unsigned size,
                        bool predicating)
{
   const struct radv_physical_device *const pdev = radv_device_physical(device);
   const uint32_t flags = predicating ? AC_CP_DMA_PREDICATING : 0;

   radeon_check_space(device->ws, cs->b, 7);
   ac_emit_cp_dma_prefetch(&pdev->info, cs->b, va, size, flags);
}

void
radv_cp_dma_prefetch(struct radv_cmd_buffer *cmd_buffer, uint64_t va, unsigned size)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_cond_render_state *cond_render = &cmd_buffer->state.cond_render;

   radv_cs_cp_dma_prefetch(device, cmd_buffer->cs, va, size, cond_render->enabled);

   if (radv_device_fault_detection_enabled(device))
      radv_cmd_buffer_trace_emit(cmd_buffer);
}

static uint32_t
radv_cp_dma_prepare(struct radv_cmd_buffer *cmd_buffer, uint32_t flags)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);

   if (pdev->info.cp_dma_use_L2 && pdev->info.gfx_level >= GFX9) {
      /* Use L2 on GFX9+ only (and MALL on GFX10.3+).
       * GFX7-8 could use L2 in theory, but that needs testing and fixing.
       */
      flags |= AC_CP_DMA_USE_L2;
   } else {
      /* Invalidate L2 in case "src_va" or "dest_va" were previously written through L2. */
      cmd_buffer->state.flush_bits |= RADV_CMD_FLAG_INV_L2;
   }

   /* Only PFP/ME allows the sync flag. MEC always syncs. */
   if (cmd_buffer->cs->hw_ip != AMD_IP_GFX && pdev->info.gfx_level >= GFX7)
      flags &= ~AC_CP_DMA_SYNC;

   if (cmd_buffer->state.flush_bits) {
      /* Flush before the first CP DMA packet, wait for previous CP DMA operations to complete. */
      radv_emit_cache_flush(cmd_buffer);
      flags |= AC_CP_DMA_RAW_WAIT;
   }

   if (!(flags & AC_CP_DMA_SYNC)) {
      /* We are not going to sync after the last DMA operation. */
      cmd_buffer->state.dma_is_busy = true;
   }

   return flags;
}

void
radv_cp_dma_copy_memory(struct radv_cmd_buffer *cmd_buffer, uint64_t src_va, uint64_t dest_va, uint64_t size)
{
   if (!size)
      return;

   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);
   const uint64_t realign_va = device->cp_dma_scratch_bo ? radv_buffer_get_va(device->cp_dma_scratch_bo) : 0;
   const uint32_t flags = radv_cp_dma_prepare(cmd_buffer, 0);
   const unsigned num_dw = ac_cp_dma_packets_dwords(&pdev->info, src_va, size, 0);

   ASSERTED const uint32_t old_cdw = cmd_buffer->cs->b->cdw;
   ASSERTED unsigned cdw_max = radeon_check_space(device->ws, cmd_buffer->cs->b, num_dw);

   ac_emit_cp_dma_copy_memory(&pdev->info, cmd_buffer->cs->b, src_va, dest_va, size, realign_va, flags);

   assert(cmd_buffer->cs->b->cdw == old_cdw + num_dw);
   assert(cmd_buffer->cs->b->cdw <= cdw_max);
}

void
radv_cp_dma_fill_memory(struct radv_cmd_buffer *cmd_buffer, uint64_t va, uint64_t size, unsigned value)
{
   if (!size)
      return;

   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);
   const uint32_t flags = radv_cp_dma_prepare(cmd_buffer, AC_CP_DMA_SYNC | AC_CP_DMA_SRC_IS_DATA |
                                                          AC_CP_DMA_PFP_SYNC_ME);
   const unsigned num_dw = ac_cp_dma_packets_dwords(&pdev->info, 0, size, flags);

   ASSERTED const uint32_t old_cdw = cmd_buffer->cs->b->cdw;
   ASSERTED unsigned cdw_max = radeon_check_space(device->ws, cmd_buffer->cs->b, num_dw);

   ac_emit_cp_dma_fill_memory(&pdev->info, cmd_buffer->cs->b, va, size, value, flags);

   assert(cmd_buffer->cs->b->cdw == old_cdw + num_dw);
   assert(cmd_buffer->cs->b->cdw <= cdw_max);
}

void
radv_cp_dma_wait_for_idle(struct radv_cmd_buffer *cmd_buffer)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);

   if (pdev->info.gfx_level < GFX7)
      return;

   if (!cmd_buffer->state.dma_is_busy)
      return;

   /* Only PFP/ME allows the sync flag. MEC always syncs. */
   if (cmd_buffer->cs->hw_ip != AMD_IP_GFX && pdev->info.gfx_level >= GFX7)
      return;

   const unsigned num_dw = ac_cp_dma_packets_dwords(&pdev->info, 0, 0, 0);

   ASSERTED const uint32_t old_cdw = cmd_buffer->cs->b->cdw;
   ASSERTED unsigned cdw_max = radeon_check_space(device->ws, cmd_buffer->cs->b, num_dw);

   ac_emit_cp_dma_wait_for_idle(&pdev->info, cmd_buffer->cs->b);

   assert(cmd_buffer->cs->b->cdw == old_cdw + num_dw);
   assert(cmd_buffer->cs->b->cdw <= cdw_max);

   cmd_buffer->state.dma_is_busy = false;
}
