/*
 * Copyright 2012 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_CMDBUF_CP_DMA_H
#define AC_CMDBUF_CP_DMA_H

#include <inttypes.h>
#include <stdbool.h>

#include "util/macros.h"

#ifdef __cplusplus
extern "C" {
#endif

struct radeon_info;
struct ac_cmdbuf;

enum ac_cp_dma_flags {
   /* Tell the engine to wait until CP DMA is done. GFX queue only. */
   AC_CP_DMA_SYNC = BITFIELD_BIT(0),

   /* Source data was used as a destination in a previous CP DMA packet. */
   AC_CP_DMA_RAW_WAIT = BITFIELD_BIT(1),

   /* Enable L2 cache with CP DMA on GPUs that support it. */
   AC_CP_DMA_USE_L2 = BITFIELD_BIT(2),

   /* Source is 32-bit data instead of an address. Used for clear/fill operations. */
   AC_CP_DMA_SRC_IS_DATA = BITFIELD_BIT(3),

   /* Execute the CP DMA packets predicated */
   AC_CP_DMA_PREDICATING = BITFIELD_BIT(4),

   /* Tell the PFP to wait until ME is finished with the CP DMA copy. GFX queue only. */
   AC_CP_DMA_PFP_SYNC_ME = BITFIELD_BIT(5),
};

unsigned
ac_cp_dma_packets_dwords(const struct radeon_info *const info, const uint64_t src_va_start,
                         const uint64_t bytes, const uint32_t flags);

void
ac_emit_cp_dma_prefetch(const struct radeon_info *const info, struct ac_cmdbuf *const cs, const uint64_t va,
                        const uint32_t prefetch_size, const uint32_t flags);

void
ac_emit_cp_dma_wait_for_idle(const struct radeon_info *const info, struct ac_cmdbuf *const cs);

void
ac_emit_cp_dma_fill_memory(const struct radeon_info *const info, struct ac_cmdbuf *const cs,
                           const uint64_t va, const uint64_t size, const uint32_t value,
                           const uint32_t flags);

void
ac_emit_cp_dma_copy_memory(const struct radeon_info *const info, struct ac_cmdbuf *const cs,
                           const uint64_t src_va, const uint64_t dst_va, const uint64_t size,
                           const uint64_t realign_va, const uint32_t flags);

#ifdef __cplusplus
}
#endif

#endif