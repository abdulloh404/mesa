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

#include "radv_wddm2_cs.h"
#include "util/macros.h"
#include "util/os_time.h"
#include "util/u_atomic.h"
#include "util/u_memory.h"
#include "ac_debug.h"
#include "radv_wddm2_bo.h"
#include "radv_winsys_cs.h"
#include "vk_async_event.h"
#include "vk_util.h"
#include "vk_wddm2_monitored_fence.h"

/* Windows headers need to be included last because they have lots of
 * #defines which may mess with other included headers.
 */
#include <windows.h>

#include <assert.h>
#include <d3dkmthk.h>

/* Private driver data (PDD) layouts of AMD's KMD, reverse-engineered from AMD's own driver. */

/* CreateContextVirtual: a 0x40-byte header followed by a 0x168-byte section. */
struct PACKED radv_wddm2_create_context_pdd {
   uint32_t header_size;
   uint32_t flags;
   uint32_t reserved[11];
   uint32_t version;
   uint32_t dw14;
   uint32_t reserved2;
   uint32_t section_size;
   uint32_t reserved3[89];
};
static_assert(sizeof(struct radv_wddm2_create_context_pdd) == 0x40 + 0x168, "This struct has no holes");

/* CreateHwQueue */
struct PACKED radv_wddm2_create_queue_pdd {
   uint32_t header_size;
   uint32_t reserved[3];
   uint32_t flags;
   uint32_t queue_id; /* returned by the KMD */
   uint32_t parent_queue_id;
   uint32_t reserved2[9];
};
static_assert(sizeof(struct radv_wddm2_create_queue_pdd) == 0x40, "This struct has no holes");

/* SubmitCommand and SubmitCommandToHwQueue: a header followed by entries. */
struct radv_wddm2_submit_pdd_header {
   uint32_t version;
   uint32_t num_entries;
};

struct radv_wddm2_submit_pdd_entry {
   uint32_t type;
   uint32_t size; /* in bytes, including this header */
};

enum radv_wddm2_submit_pdd_entry_type {
   RADV_WDDM2_SUBMIT_PDD_ENTRY_IB = 0,
   RADV_WDDM2_SUBMIT_PDD_ENTRY_GANG_QUEUE = 6,
};

struct radv_wddm2_submit_pdd_ib {
   struct radv_wddm2_submit_pdd_entry base;
   uint32_t len; /* in bytes */
   uint32_t flags;
   uint32_t reserved;
   uint32_t ip_type;
   uint32_t addr_lo;
   uint32_t addr_hi;
   uint32_t aux_bo_handle;
   uint32_t reserved2[7];
};
static_assert(sizeof(struct radv_wddm2_submit_pdd_ib) == 64, "This struct has no holes");

/* Gang submissions to hardware queues have one of these per queue instead of IB entries, each followed by the
 * queue's radv_wddm2_submit_pdd_gang_ib entries (included in the entry size).
 */
struct radv_wddm2_submit_pdd_gang_queue {
   struct radv_wddm2_submit_pdd_entry base;
   uint32_t always_1;
   uint32_t queue_id;
   uint32_t num_ibs;
   uint32_t reserved;
};

struct radv_wddm2_submit_pdd_gang_ib {
   uint32_t len; /* in bytes */
   uint32_t flags;
   uint32_t addr_lo;
   uint32_t addr_hi;
};

struct radv_wddm2_pdd_writer {
   uint32_t num_entries;
   uint8_t *buffer;
   unsigned buffer_size;
   unsigned offset;
   /* Growing the buffer failed: the PDD is incomplete and must not be submitted. */
   bool out_of_memory;
   alignas(8) uint8_t inline_data[256];
};

static void
radv_wddm2_pdd_writer_init(struct radv_wddm2_pdd_writer *writer)
{
   writer->num_entries = 0;
   writer->buffer = writer->inline_data;
   writer->buffer_size = sizeof(writer->inline_data);
   writer->offset = sizeof(struct radv_wddm2_submit_pdd_header);
   writer->out_of_memory = false;
}

static VkResult
radv_wddm2_pdd_writer_finalize(struct radv_wddm2_pdd_writer *writer)
{
   if (writer->out_of_memory)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   struct radv_wddm2_submit_pdd_header *header = (struct radv_wddm2_submit_pdd_header *)writer->buffer;
   header->version = 0x9;
   header->num_entries = writer->num_entries;
   return VK_SUCCESS;
}

/* Prints the private driver data of a submission as 32-bit words, for RADV_DEBUG=ib dumps. */
static void
radv_wddm2_dump_pdd(FILE *file, const struct radv_wddm2_pdd_writer *pdd)
{
   for (unsigned offset = 0; offset + sizeof(uint32_t) <= pdd->offset; offset += sizeof(uint32_t)) {
      uint32_t dw;
      memcpy(&dw, pdd->buffer + offset, sizeof(dw));
      fprintf(file, "%s  0x%08x", offset % 32 == 0 ? (offset ? "\n  " : "  ") : "", dw);
   }
   fprintf(file, "\n");
}

static void
radv_wddm2_pdd_writer_destroy(struct radv_wddm2_pdd_writer *writer)
{
   if (writer->buffer != writer->inline_data)
      free(writer->buffer);
}

/* Returns size zeroed bytes at the end of the PDD, or NULL if growing the buffer failed in this or an earlier call. */
static void *
radv_wddm2_pdd_writer_reserve(struct radv_wddm2_pdd_writer *writer, unsigned size)
{
   if (writer->out_of_memory)
      return NULL;

   if (writer->offset + size > writer->buffer_size) {
      const unsigned new_size = MAX2(writer->buffer_size * 2, writer->offset + size);
      uint8_t *new_buffer = malloc(new_size);
      if (!new_buffer) {
         /* Keep the old buffer for radv_wddm2_pdd_writer_destroy(). */
         writer->out_of_memory = true;
         return NULL;
      }
      memcpy(new_buffer, writer->buffer, writer->offset);
      if (writer->buffer != writer->inline_data)
         free(writer->buffer);
      writer->buffer = new_buffer;
      writer->buffer_size = new_size;
   }
   void *ptr = writer->buffer + writer->offset;
   memset(ptr, 0, size);
   writer->offset += size;
   return ptr;
}

static void *
radv_wddm2_pdd_writer_add_entry(struct radv_wddm2_pdd_writer *writer, enum radv_wddm2_submit_pdd_entry_type type,
                                unsigned size)
{
   struct radv_wddm2_submit_pdd_entry *entry = radv_wddm2_pdd_writer_reserve(writer, size);
   if (!entry)
      return NULL;

   entry->type = type;
   entry->size = size;
   writer->num_entries++;
   return entry;
}

/* Creates a monitored fence that the GPU signals and the CPU can read. */
static NTSTATUS
radv_wddm2_fence_create(struct radv_wddm2_winsys *ws, struct radv_wddm2_fence *fence)
{
   D3DKMT_CREATESYNCHRONIZATIONOBJECT2 create_sync = {
      .hDevice = ws->device_h,
      .Info =
         {
            .Type = D3DDDI_MONITORED_FENCE,
            .MonitoredFence =
               {
                  .EngineAffinity = 1,
               },
         },
   };
   NTSTATUS status = WDDM2_DISPATCH(CreateSynchronizationObject2(&create_sync));
   if (NT_SUCCESS(status)) {
      fence->handle = create_sync.hSyncObject;
      fence->value_map = create_sync.Info.MonitoredFence.FenceValueCPUVirtualAddress;
   }

   return status;
}

static void
radv_wddm2_fence_destroy(struct radv_wddm2_fence *fence)
{
   if (!fence->handle)
      return;

   D3DKMT_DESTROYSYNCHRONIZATIONOBJECT destroy_fence = {
      .hSyncObject = fence->handle,
   };
   WDDM2_DISPATCH(DestroySynchronizationObject(&destroy_fence));
   *fence = (struct radv_wddm2_fence){0};
}

static void
radv_wddm2_queue_destroy(struct radv_wddm2_winsys *ws, struct radv_wddm2_queue *queue)
{
   if (queue->aux_bo) {
      ws->base.buffer_destroy(&ws->base, queue->aux_bo);
      queue->aux_bo = NULL;
   }
   radv_wddm2_fence_destroy(&queue->vm_fence);
   radv_wddm2_fence_destroy(&queue->submit_fence);
   /* The hardware queue belongs to the context: destroy it first. */
   if (queue->handle) {
      D3DKMT_DESTROYHWQUEUE queue_destroy = {
         .hHwQueue = queue->handle,
      };
      WDDM2_DISPATCH(DestroyHwQueue(&queue_destroy));
      queue->handle = 0;
   }
   if (queue->context_h) {
      D3DKMT_DESTROYCONTEXT context_destroy = {
         .hContext = queue->context_h,
      };
      WDDM2_DISPATCH(DestroyContext(&context_destroy));
      queue->context_h = 0;
   }
}

static VkResult
radv_wddm2_queue_init(struct radv_wddm2_winsys *ws, enum amd_ip_type hw_ip, enum radeon_ctx_priority priority,
                      struct radv_wddm2_queue *parent, struct radv_wddm2_queue *queue)
{
   NTSTATUS status;
   uint32_t node;

   queue->hw_ip = hw_ip;

   /* Without hardware scheduling, high and realtime priority compute queues use the "High Priority Compute" node
    * when the adapter has one, like AMD's driver. The KMD identifies that node by engine id 0x1a instead of 5 in the
    * private data. All other queues ignore the priority.
    */
   const bool high_priority_compute = hw_ip == AMD_IP_COMPUTE && !ws->hw_sch_enabled &&
                                      priority >= RADEON_CTX_PRIORITY_HIGH &&
                                      ws->high_priority_compute_node != UINT32_MAX;
   const uint32_t compute_engine_id = high_priority_compute ? 0x1a : 5;

   switch (hw_ip) {
   case AMD_IP_GFX:
      node = ws->gfx_node;
      break;
   case AMD_IP_COMPUTE:
      node = high_priority_compute ? ws->high_priority_compute_node : ws->compute_node;
      break;
   default:
      /* Only GFX and compute queues are supported. */
      return VK_SUCCESS;
   }

   struct radv_wddm2_create_context_pdd create_context_pdd = {
      .header_size = 0x40,
      .flags = 0x100000,
      .section_size = 0x168,
   };

   if (ws->hw_sch_enabled) {
      /* Hardware scheduling (HAGS): the values AMD's driver uses on RDNA3. */
      create_context_pdd.dw14 = 0x200000;
      if (hw_ip == AMD_IP_GFX) {
         create_context_pdd.flags |= 0x40000;
         create_context_pdd.version = 9;
      }
   } else if (hw_ip == AMD_IP_COMPUTE) {
      /* Software scheduling, as AMD's driver does it on RDNA2 (RX 6600, driver 32.0.21045): no version, and the
       * compute engine id in dw14 for compute contexts only.
       */
      create_context_pdd.dw14 = compute_engine_id;
   }

   D3DKMT_CREATECONTEXTVIRTUAL create_context = {
      .hDevice = ws->device_h,
      .NodeOrdinal = node,
      .EngineAffinity = 1,
      .Flags =
         {
            /* Contexts only accept hardware queues when the adapter does hardware scheduling. */
            .HwQueueSupported = ws->hw_sch_enabled,
            /* Without HAGS, AMD's driver disables the GPU timeout for non-graphics contexts. */
            .DisableGpuTimeout = !ws->hw_sch_enabled && hw_ip != AMD_IP_GFX,
         },
      .pPrivateDriverData = &create_context_pdd,
      .PrivateDriverDataSize = sizeof(create_context_pdd),
      .ClientHint = D3DKMT_CLIENTHINT_VULKAN,
   };

   status = WDDM2_DISPATCH(CreateContextVirtual(&create_context));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: CreateContextVirtual failed for IP %u: 0x%X\n", hw_ip, (unsigned)status);
      return VK_ERROR_INITIALIZATION_FAILED;
   }
   queue->context_h = create_context.hContext;

   if (!ws->hw_sch_enabled && hw_ip == AMD_IP_COMPUTE) {
      if (radv_wddm2_bo_create_queue_aux(ws, compute_engine_id, &queue->aux_bo) != VK_SUCCESS) {
         fprintf(stderr, "radv/wddm2: creating the compute queue aux buffer failed\n");
         goto fail;
      }
   }

   /* Without hardware scheduling, work is submitted to the context itself (SubmitCommand). */
   if (ws->hw_sch_enabled) {
      struct radv_wddm2_create_queue_pdd create_queue_pdd = {
         .header_size = sizeof(struct radv_wddm2_create_queue_pdd),
         .flags = 0x21000,
      };

      /* Child queue of a gang (the ACE queue of a GFX queue). */
      if (parent) {
         create_queue_pdd.flags |= 0x80000;
         create_queue_pdd.parent_queue_id = parent->queue_id;
      }

      D3DKMT_CREATEHWQUEUE create_queue = {
         .hHwContext = queue->context_h,
         .pPrivateDriverData = &create_queue_pdd,
         .PrivateDriverDataSize = sizeof(create_queue_pdd),
      };
      status = WDDM2_DISPATCH(CreateHwQueue(&create_queue));
      if (!NT_SUCCESS(status)) {
         fprintf(stderr, "radv/wddm2: CreateHwQueue failed for IP %u: 0x%X\n", hw_ip, (unsigned)status);
         goto fail;
      }
      queue->handle = create_queue.hHwQueue;
      queue->queue_id = create_queue_pdd.queue_id;
   }

   /* Monitored fence that orders virtual address updates (sparse binds) with this queue. */
   status = radv_wddm2_fence_create(ws, &queue->vm_fence);
   if (unlikely(!NT_SUCCESS(status))) {
      fprintf(stderr, "radv/wddm2: creating the VM fence failed for IP %u: 0x%X\n", hw_ip, (unsigned)status);
      goto fail;
   }

   status = radv_wddm2_fence_create(ws, &queue->submit_fence);
   if (unlikely(!NT_SUCCESS(status))) {
      fprintf(stderr, "radv/wddm2: creating the submit fence failed for IP %u: 0x%X\n", hw_ip, (unsigned)status);
      goto fail;
   }

   return VK_SUCCESS;

fail:
   radv_wddm2_queue_destroy(ws, queue);
   return VK_ERROR_INITIALIZATION_FAILED;
}

static VkResult
radv_wddm2_ctx_create(struct radeon_winsys *_ws, enum radeon_ctx_priority priority, struct radeon_winsys_ctx **rctx)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(_ws);
   VkResult result;

   struct radv_wddm2_ctx *ctx = CALLOC_STRUCT(radv_wddm2_ctx);
   if (!ctx)
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   ctx->ws = ws;
   ctx->priority = priority;

   for (uint32_t ip = 0; ip < AMD_NUM_IP_TYPES; ip++) {
      result = radv_wddm2_queue_init(ws, ip, priority, NULL, &ctx->queues[ip][0]);
      if (result != VK_SUCCESS)
         goto fail;
   }

   *rctx = (struct radeon_winsys_ctx *)ctx;
   return VK_SUCCESS;

fail:
   for (uint32_t ip = 0; ip < AMD_NUM_IP_TYPES; ip++)
      radv_wddm2_queue_destroy(ws, &ctx->queues[ip][0]);

   FREE(ctx);
   return result;
}

static void
radv_wddm2_ctx_destroy(struct radeon_winsys_ctx *rwctx)
{
   struct radv_wddm2_ctx *ctx = radv_wddm2_ctx(rwctx);

   /* The ACE queue is a child of the GFX queue: destroy it first. */
   radv_wddm2_queue_destroy(ctx->ws, &ctx->ace_queue);
   for (uint32_t ip = 0; ip < AMD_NUM_IP_TYPES; ip++) {
      for (uint32_t ring = 0; ring < RADV_WDDM2_MAX_RINGS_PER_TYPE; ring++)
         radv_wddm2_queue_destroy(ctx->ws, &ctx->queues[ip][ring]);
   }

   FREE(ctx);
}

/* Returns the queue of a ring, creating its kernel context on first use. Only the thread submitting to the VkQueue
 * of that ring calls this, so creating it needs no lock.
 */
VkResult
radv_wddm2_ctx_get_queue(struct radv_wddm2_ctx *ctx, enum amd_ip_type ip_type, unsigned ring,
                         struct radv_wddm2_queue **queue)
{
   assert(ring < RADV_WDDM2_MAX_RINGS_PER_TYPE);
   struct radv_wddm2_queue *q = &ctx->queues[ip_type][ring];

   if (!q->context_h && radv_wddm2_queue_init(ctx->ws, ip_type, ctx->priority, NULL, q) != VK_SUCCESS)
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;

   *queue = q;
   return VK_SUCCESS;
}

static bool
radv_wddm2_fence_wait(uint32_t device_h, struct radv_wddm2_fence *fence)
{
   /* Skip the kernel if the fence already signaled. */
   if (p_atomic_read(fence->value_map) >= fence->wait_value)
      return true;

   HANDLE async_event = NULL;
   VkResult result = vk_async_event_create(&async_event);
   if (unlikely(result != VK_SUCCESS))
      return false;

   const D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU wait = {
      .hDevice = device_h,
      .ObjectCount = 1,
      .ObjectHandleArray = &fence->handle,
      .FenceValueArray = &fence->wait_value,
      .hAsyncEvent = async_event,
   };
   NTSTATUS status = WDDM2_DISPATCH(WaitForSynchronizationObjectFromCpu(&wait));
   if (unlikely(!NT_SUCCESS(status))) {
      vk_async_event_close(async_event);
      fprintf(stderr, "radv/wddm2: WaitForSynchronizationObjectFromCpu failed: 0x%X\n", (unsigned)status);
      return false;
   }

   result = vk_async_event_wait(async_event, os_time_get_absolute_timeout(10000000000ull /* 10 s */));
   vk_async_event_close(async_event);
   if (result != VK_SUCCESS)
      fprintf(stderr, "radv/wddm2: waiting for the last submission failed (VkResult %d)\n", result);

   D3DKMT_GETDEVICESTATE get_state = {
      .hDevice = device_h,
      .StateType = D3DKMT_DEVICESTATE_EXECUTION,
   };
   status = WDDM2_DISPATCH(GetDeviceState(&get_state));

   if (NT_SUCCESS(status) && get_state.ExecutionState == D3DKMT_DEVICEEXECUTION_ERROR_DMAPAGEFAULT) {
      get_state.StateType = D3DKMT_DEVICESTATE_PAGE_FAULT;
      status = WDDM2_DISPATCH(GetDeviceState(&get_state));
      if (NT_SUCCESS(status)) {
         const D3DKMT_DEVICEPAGEFAULT_STATE fault = get_state.PageFaultState;
         fprintf(stderr,
                 "radv/wddm2: GPU page fault at VA 0x%" PRIx64 ", error 0x%x (device specific: 0x%x), flags 0x%x, "
                 "stage %u\n",
                 fault.FaultedVirtualAddress, fault.FaultErrorCode.GeneralErrorCode,
                 fault.FaultErrorCode.DeviceSpecificCode, fault.PageFaultFlags, fault.FaultedPipelineStage);
      } else {
         fprintf(stderr, "radv/wddm2: GPU page fault\n");
      }
      return false;
   }

   return result == VK_SUCCESS;
}

static bool
radv_wddm2_ctx_wait_idle(struct radeon_winsys_ctx *rwctx, enum amd_ip_type ip_type, int ring_index)
{
   struct radv_wddm2_ctx *ctx = radv_wddm2_ctx(rwctx);
   assert(ring_index >= 0 && ring_index < RADV_WDDM2_MAX_RINGS_PER_TYPE);
   struct radv_wddm2_fence *submit_fence = &ctx->queues[ip_type][ring_index].submit_fence;

   /* Nothing was submitted on this ring. */
   if (!submit_fence->handle || !submit_fence->wait_value)
      return true;

   return radv_wddm2_fence_wait(ctx->ws->device_h, submit_fence);
}

static enum radeon_bo_domain
radv_wddm2_cs_domain(const struct radeon_winsys *_ws)
{
   return RADEON_DOMAIN_GTT;
}

static void
radv_wddm2_cs_get_cpu_addr(void *_cs, uint64_t addr, struct ac_addr_info *info)
{
   struct radv_winsys_cs *cs = radv_winsys_cs(_cs);
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(cs->ws);

   radv_winsys_cs_get_addr_info(cs, &ws->bo_log, &ws->global_bo_list, ws->debug_all_bos, addr, info);
}

static struct ac_cmdbuf *
radv_wddm2_cs_create(struct radeon_winsys *rws, enum amd_ip_type ip_type, bool is_secondary)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(rws);

   struct radv_winsys_cs *cs = calloc(1, sizeof(*cs));
   if (!cs)
      return NULL;

   if (radv_winsys_cs_init(cs, rws, &ws->gpu_info, radv_wddm2_cs_get_cpu_addr, ip_type, is_secondary) != VK_SUCCESS) {
      free(cs);
      return NULL;
   }

   return &cs->base;
}

static void
radv_wddm2_cs_destroy(struct ac_cmdbuf *_cs)
{
   struct radv_winsys_cs *cs = radv_winsys_cs(_cs);

   radv_winsys_cs_destroy(cs);
   free(cs);
}

static void
radv_wddm2_cs_reset(struct ac_cmdbuf *_cs)
{
   radv_winsys_cs_reset(radv_winsys_cs(_cs));
}

static void
radv_wddm2_cs_add_buffer(struct ac_cmdbuf *_cs, struct radeon_winsys_bo *_bo)
{
   /* Submissions don't take an allocation list: residency is managed per allocation. */
}

static void
radv_wddm2_cs_execute_secondary(struct ac_cmdbuf *_parent, struct ac_cmdbuf *_child, bool allow_ib2)
{
   radv_winsys_cs_execute_secondary(radv_winsys_cs(_parent), radv_winsys_cs(_child), allow_ib2);
}

static unsigned
radv_wddm2_cs_num_ibs(const struct radv_winsys_cs *cs)
{
   return cs->chain_ib ? 1 : cs->num_ib_buffers;
}

/* IB entry IP type: 0 for SDMA, 1 for GFX and compute. */
static uint32_t
radv_wddm2_pdd_ip_type(enum amd_ip_type ip_type)
{
   return ip_type == AMD_IP_SDMA ? 0 : 1;
}

/* Adds the IBs of a CS to the PDD of a submission to queue, and sets *first_ib to the CS's first IB if it is still
 * unset: the first IB of the submission is also passed to the kernel as the command buffer.
 */
static void
radv_wddm2_submit_add_cs(struct radv_wddm2_ctx *ctx, const struct radv_wddm2_queue *queue,
                         struct radv_wddm2_pdd_writer *pdd, struct radv_winsys_cs *cs, enum radv_cs_dump_type type,
                         bool is_gang, struct radv_winsys_ib *first_ib)
{
   const unsigned num_ibs = radv_wddm2_cs_num_ibs(cs);
   const struct radeon_winsys_bo *aux_bo = queue->aux_bo;
   /* With hardware scheduling, gang IBs are listed per hardware queue (GANG_QUEUE entries). Without it, the ACE
    * IBs of a gang are plain entries of the GFX submission, flagged 0x400: the KMD runs them on the ACE ring that
    * goes with the GFX context.
    */
   const bool hw_gang = is_gang && ctx->ws->hw_sch_enabled;
   const bool ace_follower = is_gang && !ctx->ws->hw_sch_enabled && cs->hw_ip == AMD_IP_COMPUTE;

   /* IB flags as AMD's driver sets them. */
   uint32_t flags = 0;
   if (ace_follower) {
      flags = type == RADV_CS_DUMP_TYPE_PREAMBLE_IBS ? 0x40c : 0x404;
      aux_bo = NULL;
   } else if (type == RADV_CS_DUMP_TYPE_PREAMBLE_IBS) {
      flags = 0xc;
   } else if (type == RADV_CS_DUMP_TYPE_POSTAMBLE_IBS) {
      flags = 0x104;
   } else if (cs->hw_ip == AMD_IP_COMPUTE && !ctx->ws->hw_sch_enabled) {
      flags = 0x4; /* Software-scheduled compute, as AMD's driver sets it on RDNA2. */
   }

   if (ctx->ws->dump_ibs)
      ctx->ws->base.cs_dump(&cs->base, stderr, NULL, 0, type);

   for (unsigned i = 0; i < num_ibs; i++) {
      const struct radv_winsys_ib ib = cs->ib_buffers[i];

      if (first_ib->va == 0)
         *first_ib = ib;

      if (hw_gang) {
         struct radv_wddm2_submit_pdd_gang_ib *gang_ib = radv_wddm2_pdd_writer_reserve(pdd, sizeof(*gang_ib));
         if (gang_ib) {
            gang_ib->len = ib.cdw * 4;
            gang_ib->flags = flags;
            gang_ib->addr_lo = ib.va;
            gang_ib->addr_hi = ib.va >> 32;
         }
      } else {
         struct radv_wddm2_submit_pdd_ib *entry =
            radv_wddm2_pdd_writer_add_entry(pdd, RADV_WDDM2_SUBMIT_PDD_ENTRY_IB, sizeof(*entry));
         if (entry) {
            entry->len = ib.cdw * 4;
            entry->flags = flags;
            entry->ip_type = radv_wddm2_pdd_ip_type(cs->hw_ip);
            entry->addr_lo = ib.va;
            entry->addr_hi = ib.va >> 32;
            /* Software-scheduled compute: every IB entry references the queue's aux buffer. */
            if (aux_bo)
               entry->aux_bo_handle = aux_bo->handle;
         }
      }
   }
}

static unsigned
radv_wddm2_count_submitted_ibs(const struct radv_winsys_submit_info *submit, enum amd_ip_type hw_ip)
{
   unsigned num_ibs = 0;

   for (unsigned i = 0; i < submit->initial_preamble_count; i++) {
      const struct radv_winsys_cs *cs = radv_winsys_cs(submit->initial_preamble_cs[i]);
      if (cs->hw_ip == hw_ip)
         num_ibs += radv_wddm2_cs_num_ibs(cs);
   }

   for (unsigned i = 0; i < submit->cs_count; i++) {
      const struct radv_winsys_cs *cs = radv_winsys_cs(submit->cs_array[i]);
      if (cs->hw_ip == hw_ip)
         num_ibs += radv_wddm2_cs_num_ibs(cs);
   }

   for (unsigned i = 0; i < submit->postamble_count; i++) {
      const struct radv_winsys_cs *cs = radv_winsys_cs(submit->postamble_cs[i]);
      if (cs->hw_ip == hw_ip)
         num_ibs += radv_wddm2_cs_num_ibs(cs);
   }

   return num_ibs;
}

/* Adds the IBs of the command streams of one kind (preambles, main or postambles) that run on hw_ip. */
static void
radv_wddm2_submit_add_phase(struct radv_wddm2_ctx *ctx, const struct radv_wddm2_queue *queue,
                            struct radv_wddm2_pdd_writer *pdd, const struct radv_winsys_submit_info *submit,
                            struct ac_cmdbuf **cs_list, unsigned cs_count, enum radv_cs_dump_type type,
                            enum amd_ip_type hw_ip, struct radv_winsys_ib *first_ib)
{
   for (unsigned i = 0; i < cs_count; i++) {
      struct radv_winsys_cs *cs = radv_winsys_cs(cs_list[i]);
      if (cs->hw_ip == hw_ip)
         radv_wddm2_submit_add_cs(ctx, queue, pdd, cs, type, submit->is_gang, first_ib);
   }
}

/* Without hardware scheduling, a gang is a single submission to the GFX context, in the order
 * AMD's driver uses: GFX preambles, ACE preambles, ACE main and postambles, GFX main and
 * postambles. The first IB is a GFX one, as SubmitCommand expects.
 */
static void
radv_wddm2_submit_add_sw_gang(struct radv_wddm2_ctx *ctx, const struct radv_wddm2_queue *queue,
                              struct radv_wddm2_pdd_writer *pdd, const struct radv_winsys_submit_info *submit,
                              struct radv_winsys_ib *first_ib)
{
   radv_wddm2_submit_add_phase(ctx, queue, pdd, submit, submit->initial_preamble_cs, submit->initial_preamble_count,
                               RADV_CS_DUMP_TYPE_PREAMBLE_IBS, AMD_IP_GFX, first_ib);
   radv_wddm2_submit_add_phase(ctx, queue, pdd, submit, submit->initial_preamble_cs, submit->initial_preamble_count,
                               RADV_CS_DUMP_TYPE_PREAMBLE_IBS, AMD_IP_COMPUTE, first_ib);
   radv_wddm2_submit_add_phase(ctx, queue, pdd, submit, submit->cs_array, submit->cs_count, RADV_CS_DUMP_TYPE_MAIN_IBS,
                               AMD_IP_COMPUTE, first_ib);
   radv_wddm2_submit_add_phase(ctx, queue, pdd, submit, submit->postamble_cs, submit->postamble_count,
                               RADV_CS_DUMP_TYPE_POSTAMBLE_IBS, AMD_IP_COMPUTE, first_ib);
   radv_wddm2_submit_add_phase(ctx, queue, pdd, submit, submit->cs_array, submit->cs_count, RADV_CS_DUMP_TYPE_MAIN_IBS,
                               AMD_IP_GFX, first_ib);
   radv_wddm2_submit_add_phase(ctx, queue, pdd, submit, submit->postamble_cs, submit->postamble_count,
                               RADV_CS_DUMP_TYPE_POSTAMBLE_IBS, AMD_IP_GFX, first_ib);
}

/* Adds the IBs of a submission that run on hw_ip, in order: preambles, main CS, postambles. */
static void
radv_wddm2_submit_add_ibs(struct radv_wddm2_ctx *ctx, const struct radv_wddm2_queue *queue,
                          struct radv_wddm2_pdd_writer *pdd, const struct radv_winsys_submit_info *submit,
                          enum amd_ip_type hw_ip, struct radv_winsys_ib *first_ib)
{
   for (unsigned i = 0; i < submit->initial_preamble_count; i++) {
      struct radv_winsys_cs *cs = radv_winsys_cs(submit->initial_preamble_cs[i]);
      assert(cs->num_ib_buffers == 1);

      if (cs->hw_ip != hw_ip)
         continue;

      radv_wddm2_submit_add_cs(ctx, queue, pdd, cs, RADV_CS_DUMP_TYPE_PREAMBLE_IBS, submit->is_gang, first_ib);
   }

   for (unsigned i = 0; i < submit->cs_count; i++) {
      struct radv_winsys_cs *cs = radv_winsys_cs(submit->cs_array[i]);

      if (cs->hw_ip != hw_ip)
         continue;

      radv_wddm2_submit_add_cs(ctx, queue, pdd, cs, RADV_CS_DUMP_TYPE_MAIN_IBS, submit->is_gang, first_ib);
   }

   for (unsigned i = 0; i < submit->postamble_count; i++) {
      struct radv_winsys_cs *cs = radv_winsys_cs(submit->postamble_cs[i]);
      assert(cs->num_ib_buffers == 1);

      if (cs->hw_ip != hw_ip)
         continue;

      radv_wddm2_submit_add_cs(ctx, queue, pdd, cs, RADV_CS_DUMP_TYPE_POSTAMBLE_IBS, submit->is_gang, first_ib);
   }
}

static void
radv_wddm2_submit_add_gang_queue(struct radv_wddm2_ctx *ctx, struct radv_wddm2_pdd_writer *pdd,
                                 const struct radv_winsys_submit_info *submit, struct radv_wddm2_queue *queue,
                                 struct radv_winsys_ib *first_ib)
{
   struct radv_wddm2_submit_pdd_gang_queue *entry =
      radv_wddm2_pdd_writer_add_entry(pdd, RADV_WDDM2_SUBMIT_PDD_ENTRY_GANG_QUEUE, sizeof(*entry));
   if (entry) {
      entry->num_ibs = radv_wddm2_count_submitted_ibs(submit, queue->hw_ip);
      entry->base.size += entry->num_ibs * sizeof(struct radv_wddm2_submit_pdd_gang_ib);
      entry->always_1 = 1;
      entry->queue_id = queue->queue_id;
   }

   radv_wddm2_submit_add_ibs(ctx, queue, pdd, submit, queue->hw_ip, first_ib);
}

/* The thunks take at most D3DDDI_MAX_OBJECT_SIGNALED (or D3DDDI_MAX_OBJECT_WAITED_ON) objects per call, so larger
 * signals and waits are split into several calls, which the queue processes in order.
 */
static NTSTATUS
radv_wddm2_queue_signal(struct radv_wddm2_queue *queue, uint32_t count, const D3DKMT_HANDLE *handles,
                        const uint64_t *values)
{
   for (uint32_t first = 0; first < count; first += D3DDDI_MAX_OBJECT_SIGNALED) {
      const uint32_t n = MIN2(count - first, D3DDDI_MAX_OBJECT_SIGNALED);
      NTSTATUS status;

      if (queue->handle) {
         D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE signal = {
            .Flags =
               {
                  .AllowFenceRewind = 1,
               },
            .BroadcastHwQueueCount = 1,
            .BroadcastHwQueueArray = &queue->handle,
            .ObjectCount = n,
            .ObjectHandleArray = handles + first,
            .FenceValueArray = values + first,
         };
         status = WDDM2_DISPATCH(SubmitSignalSyncObjectsToHwQueue(&signal));
      } else {
         D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 signal = {
            .ObjectCount = n,
            .ObjectHandleArray = handles + first,
            .BroadcastContextCount = 1,
            .BroadcastContextArray = &queue->context_h,
            .MonitoredFenceValueArray = values + first,
         };
         status = WDDM2_DISPATCH(SignalSynchronizationObjectFromGpu2(&signal));
      }

      if (!NT_SUCCESS(status))
         return status;
   }

   return STATUS_SUCCESS;
}

static NTSTATUS
radv_wddm2_queue_wait(struct radv_wddm2_queue *queue, uint32_t count, const D3DKMT_HANDLE *handles,
                      const uint64_t *values)
{
   for (uint32_t first = 0; first < count; first += D3DDDI_MAX_OBJECT_WAITED_ON) {
      const uint32_t n = MIN2(count - first, D3DDDI_MAX_OBJECT_WAITED_ON);
      NTSTATUS status;

      if (queue->handle) {
         D3DKMT_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE wait = {
            .hHwQueue = queue->handle,
            .ObjectCount = n,
            .ObjectHandleArray = handles + first,
            .FenceValueArray = values + first,
         };
         status = WDDM2_DISPATCH(SubmitWaitForSyncObjectsToHwQueue(&wait));
      } else {
         D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU wait = {
            .hContext = queue->context_h,
            .ObjectCount = n,
            .ObjectHandleArray = handles + first,
            .MonitoredFenceValueArray = values + first,
         };
         status = WDDM2_DISPATCH(WaitForSynchronizationObjectFromGpu(&wait));
      }

      if (!NT_SUCCESS(status))
         return status;
   }

   return STATUS_SUCCESS;
}

/* Returns the vm_fence value that a virtual address update on this queue's context must wait for: the value the
 * queue signals after the work queued so far, so that the update doesn't run before earlier work such as the waits
 * of a sparse bind. If work was queued since the queue last signaled vm_fence, queues a new signal first.
 */
VkResult
radv_wddm2_queue_begin_vm_update(struct radv_wddm2_queue *queue, uint64_t *wait_value)
{
   /* Only GFX and compute queues have a VM fence. */
   if (!queue->vm_fence.handle) {
      fprintf(stderr, "radv/wddm2: sparse binding isn't supported on IP %u\n", queue->hw_ip);
      return VK_ERROR_FEATURE_NOT_PRESENT;
   }

   if (queue->vm_fence_stale) {
      const uint64_t value = queue->vm_fence.wait_value + 1;
      NTSTATUS status = radv_wddm2_queue_signal(queue, 1, &queue->vm_fence.handle, &value);
      if (!NT_SUCCESS(status)) {
         fprintf(stderr, "radv/wddm2: signaling the VM fence failed: 0x%X\n", (unsigned)status);
         return VK_ERROR_DEVICE_LOST;
      }

      queue->vm_fence.wait_value = value;
      queue->vm_fence_stale = false;
   }

   *wait_value = queue->vm_fence.wait_value;
   return VK_SUCCESS;
}

/* Called once the update is queued: the kernel signals the next vm_fence value when the update is done, and the
 * next submission on the queue waits for it.
 */
void
radv_wddm2_queue_end_vm_update(struct radv_wddm2_queue *queue)
{
   queue->vm_fence.wait_value++;
   queue->vm_updates_pending = true;
}

/* Adds a fence and value to arrays of distinct fences, keeping the highest value: the thunks reject
 * an object listed twice, as when a submission waits for or signals several points of a timeline.
 */
static uint32_t
radv_wddm2_add_unique_fence(D3DKMT_HANDLE *handles, uint64_t *values, uint32_t count, D3DKMT_HANDLE handle,
                            uint64_t value)
{
   for (uint32_t i = 0; i < count; i++) {
      if (handles[i] == handle) {
         values[i] = MAX2(values[i], value);
         return count;
      }
   }

   handles[count] = handle;
   values[count] = value;
   return count + 1;
}

static VkResult
radv_wddm2_cs_submit(struct radeon_winsys_ctx *_ctx, const struct radv_winsys_submit_info *submit, uint32_t wait_count,
                     const struct vk_sync_wait *waits, uint32_t signal_count, const struct vk_sync_signal *signals)
{
   struct radv_wddm2_ctx *ctx = radv_wddm2_ctx(_ctx);
   struct radv_wddm2_queue *ace_queue = &ctx->ace_queue;
   struct radv_wddm2_queue *queue;
   NTSTATUS status;

   VkResult result = radv_wddm2_ctx_get_queue(ctx, submit->ip_type, submit->queue_index, &queue);
   if (result != VK_SUCCESS)
      return result;
   assert(queue->context_h != 0 && "Unsupported IP type");

   /* Wait for the virtual address updates queued since the last submission. */
   if (queue->vm_updates_pending) {
      status = radv_wddm2_queue_wait(queue, 1, &queue->vm_fence.handle, &queue->vm_fence.wait_value);
      if (!NT_SUCCESS(status)) {
         fprintf(stderr, "radv/wddm2: waiting for VM updates failed: 0x%X\n", (unsigned)status);
         return VK_ERROR_DEVICE_LOST;
      }
      queue->vm_updates_pending = false;
   }

   /* With hardware scheduling, the ACE queue of a gang is created on first use, as a child of
    * the GFX queue.
    */
   if (submit->is_gang && ctx->ws->hw_sch_enabled && ace_queue->handle == 0) {
      assert(submit->ip_type == AMD_IP_GFX && submit->queue_index == 0);
      if (radv_wddm2_queue_init(ctx->ws, AMD_IP_COMPUTE, ctx->priority, queue, ace_queue) != VK_SUCCESS)
         return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   }

   /* The next virtual address update must wait for this submission. */
   if (wait_count || submit->cs_count || signal_count)
      queue->vm_fence_stale = true;

   if (wait_count > 0) {
      STACK_ARRAY(D3DKMT_HANDLE, handles, wait_count);
      STACK_ARRAY(uint64_t, values, wait_count);
      if (!handles || !values) {
         STACK_ARRAY_FINISH(handles);
         STACK_ARRAY_FINISH(values);
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }

      uint32_t count = 0;
      for (uint32_t i = 0; i < wait_count; i++) {
         count =
            radv_wddm2_add_unique_fence(handles, values, count, vk_sync_as_wddm2_monitored_fence(waits[i].sync)->handle,
                                        vk_wddm2_monitored_fence_value(waits[i].sync, waits[i].wait_value));
      }

      status = radv_wddm2_queue_wait(queue, count, handles, values);

      STACK_ARRAY_FINISH(handles);
      STACK_ARRAY_FINISH(values);

      if (!NT_SUCCESS(status)) {
         fprintf(stderr, "radv/wddm2: queuing a GPU wait failed: 0x%X\n", (unsigned)status);
         return VK_ERROR_DEVICE_LOST;
      }
   }

   if (submit->cs_count > 0) {
      struct radv_winsys_ib first_ib = {0};
      struct radv_wddm2_pdd_writer pdd;

      radv_wddm2_pdd_writer_init(&pdd);
      if (submit->is_gang && ctx->ws->hw_sch_enabled) {
         radv_wddm2_submit_add_gang_queue(ctx, &pdd, submit, queue, &first_ib);
         radv_wddm2_submit_add_gang_queue(ctx, &pdd, submit, ace_queue, &first_ib);
      } else if (submit->is_gang) {
         assert(submit->ip_type == AMD_IP_GFX);
         radv_wddm2_submit_add_sw_gang(ctx, queue, &pdd, submit, &first_ib);
      } else {
         radv_wddm2_submit_add_ibs(ctx, queue, &pdd, submit, submit->ip_type, &first_ib);
      }

      result = radv_wddm2_pdd_writer_finalize(&pdd);
      if (result != VK_SUCCESS) {
         radv_wddm2_pdd_writer_destroy(&pdd);
         return result;
      }

      if (unlikely(ctx->ws->dump_ibs))
         radv_wddm2_dump_pdd(stderr, &pdd);

      if (queue->handle) {
         /* The hardware queue's progress fence gets this value when the submission completes. RADV doesn't wait
          * for it, but the value must increase with every submission to the queue.
          */
         D3DKMT_SUBMITCOMMANDTOHWQUEUE wddm2_submit = {
            .hHwQueue = queue->handle,
            .HwQueueProgressFenceId = ++queue->progress_fence_id,
            .CommandBuffer = first_ib.va,
            .CommandLength = first_ib.cdw * 4,
            .pPrivateDriverData = pdd.buffer,
            .PrivateDriverDataSize = pdd.offset,
         };
         status = WDDM2_DISPATCH(SubmitCommandToHwQueue(&wddm2_submit));
      } else {
         D3DKMT_SUBMITCOMMAND wddm2_submit = {
            .Commands = first_ib.va,
            .CommandLength = first_ib.cdw * 4,
            .pPrivateDriverData = pdd.buffer,
            .PrivateDriverDataSize = pdd.offset,
            .BroadcastContextCount = 1,
            .BroadcastContext[0] = queue->context_h,
         };
         status = WDDM2_DISPATCH(SubmitCommand(&wddm2_submit));
      }

      radv_wddm2_pdd_writer_destroy(&pdd);

      if (!NT_SUCCESS(status)) {
         fprintf(stderr, "radv/wddm2: %s failed: 0x%X\n", queue->handle ? "SubmitCommandToHwQueue" : "SubmitCommand",
                 (unsigned)status);
         return VK_ERROR_DEVICE_LOST;
      }
   }

   /* Signal the submit fence along with the semaphores, for ctx_wait_idle(). */
   if (submit->cs_count > 0 || signal_count > 0) {
      STACK_ARRAY(D3DKMT_HANDLE, handles, signal_count + 1);
      STACK_ARRAY(uint64_t, values, signal_count + 1);
      if (!handles || !values) {
         STACK_ARRAY_FINISH(handles);
         STACK_ARRAY_FINISH(values);
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }

      uint32_t count = 0;
      for (uint32_t i = 0; i < signal_count; i++) {
         count = radv_wddm2_add_unique_fence(handles, values, count,
                                             vk_sync_as_wddm2_monitored_fence(signals[i].sync)->handle,
                                             vk_wddm2_monitored_fence_value(signals[i].sync, signals[i].signal_value));
      }
      handles[count] = queue->submit_fence.handle;
      values[count] = queue->submit_fence.wait_value + 1;
      count++;

      status = radv_wddm2_queue_signal(queue, count, handles, values);
      STACK_ARRAY_FINISH(handles);
      STACK_ARRAY_FINISH(values);

      if (!NT_SUCCESS(status)) {
         fprintf(stderr, "radv/wddm2: queuing a GPU signal failed: 0x%X\n", (unsigned)status);
         return VK_ERROR_DEVICE_LOST;
      }

      queue->submit_fence.wait_value++;
   }

   return VK_SUCCESS;
}

static int
radv_wddm2_ctx_set_pstate(struct radeon_winsys_ctx *ctx, uint32_t pstate, uint64_t timeout)
{
   /* Not implemented: profiling runs at the default clocks. D3DKMTSetStablePowerState only switches an
    * adapter-wide stable power state on or off.
    */
   return 0;
}

void
radv_wddm2_cs_init_functions(struct radv_wddm2_winsys *ws)
{
   ws->base.ctx_create = radv_wddm2_ctx_create;
   ws->base.ctx_destroy = radv_wddm2_ctx_destroy;
   ws->base.ctx_wait_idle = radv_wddm2_ctx_wait_idle;
   ws->base.ctx_set_pstate = radv_wddm2_ctx_set_pstate;
   ws->base.cs_domain = radv_wddm2_cs_domain;
   ws->base.cs_create = radv_wddm2_cs_create;
   ws->base.cs_finalize = radv_winsys_cs_finalize;
   ws->base.cs_reset = radv_wddm2_cs_reset;
   ws->base.cs_chain = radv_winsys_cs_chain;
   ws->base.cs_unchain = radv_winsys_cs_unchain;
   ws->base.cs_destroy = radv_wddm2_cs_destroy;
   ws->base.cs_grow = radv_winsys_cs_grow;
   ws->base.cs_add_buffer = radv_wddm2_cs_add_buffer;
   ws->base.cs_submit = radv_wddm2_cs_submit;
   ws->base.cs_execute_secondary = radv_wddm2_cs_execute_secondary;
   ws->base.cs_execute_ib = radv_winsys_cs_execute_ib;
   ws->base.cs_chain_dgc_ib = radv_winsys_cs_chain_dgc_ib;
   ws->base.cs_dump = radv_winsys_cs_dump;
   ws->base.cs_set_last_cp_dma_header = radv_winsys_cs_set_last_cp_dma_header;
   ws->base.cs_get_last_cp_dma_header = radv_winsys_cs_get_last_cp_dma_header;
   ws->base.cs_annotate = radv_winsys_cs_annotate;
   ws->base.cs_pad = radv_winsys_cs_pad;
}
