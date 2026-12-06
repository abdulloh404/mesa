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

#ifndef RADV_WDDM2_CS_H
#define RADV_WDDM2_CS_H

#include "radv_radeon_winsys.h"
#include "radv_wddm2_winsys.h"

#include <stdint.h>

/* A monitored fence and the value to wait for. */
struct radv_wddm2_fence {
   uint32_t handle;
   uint64_t wait_value;
   /* CPU mapping of the current fence value, for CPU waits. */
   uint64_t *value_map;
};

struct radv_wddm2_queue {
   enum amd_ip_type hw_ip;
   uint32_t context_h;
   /* Hardware queue, only with hardware scheduling (HAGS). Otherwise work goes to the context. */
   uint32_t handle;
   /* Hardware queue ID returned by the KMD, referenced by gang submissions and child queues. */
   uint32_t queue_id;
   /* Last value submitted for the hardware queue's progress fence. */
   uint64_t progress_fence_id;
   /* Orders virtual address updates with the work on this queue. Updates queued on the context don't block it:
    * each one waits for vm_fence to reach the value the queue signals after its earlier work, and the kernel
    * signals the next value once the update is done, which later work on the queue waits for. wait_value is the
    * last value queued.
    */
   struct radv_wddm2_fence vm_fence;
   /* Work was queued since the queue last signaled vm_fence. */
   bool vm_fence_stale;
   /* Virtual address updates were queued that later work hasn't waited for yet. */
   bool vm_updates_pending;
   /* Signaled after each submission, for ctx_wait_idle(). wait_value is the last value queued. */
   struct radv_wddm2_fence submit_fence;
   /* Software-scheduled compute only: the buffer that AMD's driver references from every IB entry. Without it,
    * the context hangs even on IBs that contain only NOPs.
    */
   struct radeon_winsys_bo *aux_bo;
};

/* The most rings (VkQueues of one family) the winsys reports for an IP. */
#define RADV_WDDM2_MAX_RINGS_PER_TYPE 4

struct radv_wddm2_ctx {
   struct radv_wddm2_winsys *ws;
   enum radeon_ctx_priority priority;

   /* With hardware scheduling, the compute queue of gang submissions, created on first use as a child of the GFX
    * queue. Unused without hardware scheduling, where the ACE IBs go into the GFX context's submissions.
    */
   struct radv_wddm2_queue ace_queue;

   /* One kernel context per ring, as amdgpu has a kernel queue per ring: a GPU wait queued on one VkQueue doesn't
    * block the other VkQueues of its family, and each queue's state is only used by the thread submitting to that
    * VkQueue, which the application synchronizes. Ring 0 is created with the context, the others on first use.
    */
   struct radv_wddm2_queue queues[AMD_NUM_IP_TYPES][RADV_WDDM2_MAX_RINGS_PER_TYPE];
};

static inline struct radv_wddm2_ctx *
radv_wddm2_ctx(struct radeon_winsys_ctx *base)
{
   return (struct radv_wddm2_ctx *)base;
}

void radv_wddm2_cs_init_functions(struct radv_wddm2_winsys *ws);

VkResult radv_wddm2_ctx_get_queue(struct radv_wddm2_ctx *ctx, enum amd_ip_type ip_type, unsigned ring,
                                  struct radv_wddm2_queue **queue);

VkResult radv_wddm2_queue_begin_vm_update(struct radv_wddm2_queue *queue, uint64_t *wait_value);
void radv_wddm2_queue_end_vm_update(struct radv_wddm2_queue *queue);

#endif /* RADV_WDDM2_CS_H */
