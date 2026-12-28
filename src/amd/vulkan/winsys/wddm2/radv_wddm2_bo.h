/*
 * Copyright © 2020 Valve Corporation
 *
 * based on amdgpu winsys.
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#ifndef RADV_WDDM2_BO_H
#define RADV_WDDM2_BO_H

#include "radv_wddm2_winsys.h"

/* GPU VA layout: the 32-bit heap (RADEON_FLAG_32BIT) is [4 GiB, 8 GiB), the general heap is
 * [8 GiB, 48 TiB) and the replay heap (RADEON_FLAG_REPLAYABLE) is the 16 GiB right above it.
 */
#define RADV_WDDM2_HEAP_START        0x0000000200000000ull
#define RADV_WDDM2_32BIT_HEAP_START  0x0000000100000000ull
#define RADV_WDDM2_REPLAY_HEAP_START 0x0000300000000000ull
#define RADV_WDDM2_REPLAY_HEAP_SIZE  (4ull << 32)

/* All the heaps above are below this VA bit, so it is clear in every address they hand out. The
 * SMEM with NULL PRT workaround (see ac_nir_fixup_smem_loads_null_prt.c) sets it to give sparse
 * residency buffers a "HIGH" alias, like the half of the VA space the amdgpu kernel driver reserves
 * for it.
 */
#define RADV_WDDM2_PRT_WA_CONTROL_BIT 46

struct radv_wddm2_bo {
   struct radeon_winsys_bo base;
   struct radv_wddm2_winsys *ws;

   enum radeon_bo_flag flags;

   /* Sparse residency buffer that might be read with SMEM: base.va is the HIGH alias, and the
    * LOW one (without RADV_WDDM2_PRT_WA_CONTROL_BIT) maps the zeroed BO where nothing is bound.
    */
   bool emulate_sparse_residency;

   /* The VA range was reserved separately (ReserveGpuVirtualAddress) and must be freed after the
    * allocation is destroyed. Ranges MapGpuVirtualAddress picks are released with the allocation.
    */
   bool owns_va_range;

   /* Resource of a shareable or imported BO, 0 for plain allocations. Such an allocation can only
    * be destroyed by destroying its resource.
    */
   D3DKMT_HANDLE resource_h;

   /* CPU mapping (D3DKMTLock2), if any. */
   void *map;

   /* Surface description of imported allocations, from their private driver data. */
   struct radeon_bo_metadata md;
};

static inline struct radv_wddm2_bo *
radv_wddm2_bo(struct radeon_winsys_bo *bo)
{
   return (struct radv_wddm2_bo *)bo;
}

void radv_wddm2_bo_init_functions(struct radv_wddm2_winsys *ws);

/* Creates the per-queue buffer the KMD requires for compute contexts without hardware scheduling. */
VkResult radv_wddm2_bo_create_queue_aux(struct radv_wddm2_winsys *ws, uint32_t engine_id,
                                        struct radeon_winsys_bo **out_bo);

#endif /* RADV_WDDM2_BO_H */
