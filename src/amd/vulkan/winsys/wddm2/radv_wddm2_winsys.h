/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 * based on amdgpu winsys.
 * Copyright © 2011 Marek Olšák <maraeo@gmail.com>
 * Copyright © 2015 Advanced Micro Devices, Inc.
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

#ifndef RADV_WDDM2_WINSYS_H
#define RADV_WDDM2_WINSYS_H

#include "util/list.h"
#include "util/simple_mtx.h"
#include "util/u_queue.h"
#include "ac_gpu_info.h"
#include "radv_radeon_winsys.h"
#include "radv_winsys_bo.h"
#include "vk_wddm2_dispatch_table.h"

/* The memory RADV allocated on an adapter in this process, for VK_EXT_memory_budget. Like amdgpu's
 * alloc tracker, it is shared by the winsyses of all devices on the adapter.
 */
struct radv_wddm2_alloc_tracker {
   struct list_head link;
   LUID adapter_luid;
   uint32_t refcount;

   uint64_t allocated_vram;
   uint64_t allocated_vram_vis;
   uint64_t allocated_gtt;
};

struct radv_wddm2_winsys {
   struct radeon_winsys base;

   struct radeon_info gpu_info;

   struct radv_wddm2_alloc_tracker *alloc_tracker;

   bool debug_all_bos;
   bool debug_log_bos;
   bool dump_ibs;

   /* Hardware GPU scheduling (HAGS) is enabled for this adapter (KMTQAITYPE_WDDM_2_7_CAPS):
    * contexts get hardware queues. Otherwise (e.g. on RDNA2), submissions go through
    * D3DKMTSubmitCommand on the context.
    */
   bool hw_sch_enabled;

   /* Node ordinals of the GFX and compute engines, for context creation. */
   uint32_t gfx_node;
   uint32_t compute_node;
   /* "High Priority Compute" node, for high priority compute queues (UINT32_MAX if none). */
   uint32_t high_priority_compute_node;

   uint32_t adapter_h;
   LUID adapter_luid;
   uint32_t device_h;
   uint32_t paging_queue_h;
   /* Monitored fence the paging queue signals. */
   uint32_t paging_fence_h;

   /* Destroys allocations off the calling thread: D3DKMTDestroyAllocation2 blocks until the work
    * queued before it is done, which may wait for a semaphore the application signals later.
    */
   struct util_queue destroy_queue;
   /* Replayable BOs queued for destruction (see radv_wddm2_wait_replayable_destroys()). */
   uint32_t pending_replayable_destroys;

   /* Zeroed BO mapped at the LOW alias of the unbound pages of sparse residency buffers (SMEM with
    * NULL PRT workaround), created on first use.
    */
   struct {
      simple_mtx_t lock;
      struct radeon_winsys_bo *bo;
   } null_prt_bug;

   struct radv_winsys_bo_list global_bo_list;
   struct radv_winsys_bo_log bo_log;

   /* Created on first use by the Win32 WSI. */
   struct {
      simple_mtx_t lock;  /* Protects the lazy creation below. */
      void *d3d12_device; /* ID3D12Device */
      void *d3d12_queue;  /* ID3D12CommandQueue */
   } wsi;
};

static inline struct radv_wddm2_winsys *
radv_wddm2_winsys(struct radeon_winsys *base)
{
   return (struct radv_wddm2_winsys *)base;
}

#endif /* RADV_WDDM2_WINSYS_H */
