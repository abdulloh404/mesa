/*
 * Copyright © 2020 Valve Corporation
 *
 * based on amdgpu winsys.
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 * Copyright © 2022 Collabora, Ltd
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

#include "radv_wddm2_bo.h"
#include "util/u_atomic.h"
#include "util/u_memory.h"
#include "radv_wddm2_cs.h"

#include <assert.h>
#include <string.h>

/* Windows headers need to be included last because they have lots of
 * #defines which may mess with other included headers.
 */
#include <windows.h>
#include "d3dkmthk.h"

static_assert(RADV_WDDM2_REPLAY_HEAP_START + RADV_WDDM2_REPLAY_HEAP_SIZE <= 1ull << RADV_WDDM2_PRT_WA_CONTROL_BIT,
              "the VA heaps must not use the PRT workaround control bit");

/* Private driver data (PDD) of D3DKMTCreateAllocation for AMD's KMD, reverse-engineered from
 * what AMD's own driver passes. D3DKMT_CREATEALLOCATION::pPrivateDriverData is a
 * create_alloc_pdata. The private data of the D3DDDI_ALLOCATIONINFO2 is an alloc_header
 * followed by its entries (only one is used here). Each entry is an alloc_entry followed by the
 * optional sections listed in its enabled_sections: alloc_surf, then alloc_metadata.
 * Fields named _dw* or _unknown* aren't understood and are left at 0.
 */
#pragma pack(push, 4)
struct create_alloc_pdata {
   uint32_t adapter_id;
   uint32_t _dw1;
   uint32_t flags;
   uint32_t checksum;
   uint32_t reserved[11];
   uint32_t pdata_size; /* size of the private data of the allocation */
};

struct alloc_header {
   uint32_t entry_size[4];
   uint32_t adapter_id;
   uint32_t checksum; /* of the header only, not of the entries */
   uint32_t reserved[9];
   uint32_t num_entries;
};

struct alloc_bo_info {
   uint32_t section_size;
   uint32_t _dw1;
   uint32_t flags; /* enum alloc_flags, plus (1 << heap) for each allowed heap */
   uint32_t size;
   uint32_t alignment;
   uint32_t priority;
   uint8_t heaps[4]; /* allowed heaps in order of preference, as enum alloc_heap + 1 */
   uint32_t _unknown[16];
   uint32_t flags2;
   uint64_t phys_size;
   uint64_t va_addr;
   uint64_t va_size;
   uint32_t reserved[2];
};

/* Layout of the surface, as D3D12 describes the resources it creates (and shares). */
struct alloc_surf {
   uint32_t section_size;
   uint32_t flags;
   uint32_t swizzle_mode;  /* addrlib AddrSwizzleMode, see radv_wddm2_sw_mode() */
   uint32_t resource_type; /* 1 = buffer, 2 = 2D */
   uint32_t format;        /* D3DDDIFORMAT or AMD-private codes */
   uint32_t width;         /* texels, or bytes for buffers */
   uint32_t height;
   uint32_t pitch_bytes; /* aligned row pitch; buffers: the padded size */
   uint32_t aligned_height;
   uint32_t depth;
   uint32_t slice_size; /* bytes per array layer, all mips included */
   uint32_t mip0_offset;
   uint32_t _unknown0[3];
   uint32_t pipe_bank_xor; /* tile swizzle, in radeon_surf::tile_swizzle units on GFX10.3 */
   uint32_t _unknown1[11];
   uint32_t pitch_texels;
   uint32_t aligned_height2;
   uint32_t depth2;
   uint32_t size;
   uint32_t _unknown2[41];
};

struct alloc_metadata {
   uint32_t section_size;
   uint32_t _pad;
   uint64_t va_addr;
   uint64_t va_size;
   uint32_t _unknown0[45];
   uint32_t mtype;
   uint32_t flags;
   uint32_t mall_policy;
   uint32_t mall_range[2];
   uint32_t _unknown2[13];
};

struct alloc_entry {
   uint32_t entry_size;       /* including the sections that follow */
   uint32_t enabled_sections; /* enum alloc_entry_section */
   struct alloc_bo_info bo_info;
   uint32_t num_planes;
   uint32_t _unknown0[2];
   uint16_t samples;
   uint16_t mask;
   uint32_t mip_levels;
   uint32_t layers;
   uint32_t _unknown1[4];
   uint32_t metadata_offset; /* from the start of the entry */
   uint32_t usage;           /* see radv_wddm2_bo_info_override */
   uint32_t _unknown2;
   uint32_t version;
   uint32_t _unknown3;
};
#pragma pack(pop)

static_assert(sizeof(struct create_alloc_pdata) == 64, "PDD layout");
static_assert(sizeof(struct alloc_header) == 64, "PDD layout");
static_assert(sizeof(struct alloc_bo_info) == 128, "PDD layout");
static_assert(sizeof(struct alloc_surf) == 288, "PDD layout");
static_assert(sizeof(struct alloc_metadata) == 276, "PDD layout");
static_assert(sizeof(struct alloc_entry) == 196, "PDD layout");

#define ALLOC_PDATA_MAX_SIZE                                                                                           \
   (sizeof(struct alloc_header) + sizeof(struct alloc_entry) + sizeof(struct alloc_surf) +                             \
    sizeof(struct alloc_metadata))

enum alloc_entry_section {
   ALLOC_SECTION_METADATA = 0x1,
   ALLOC_SECTION_SURF = 0xc,
};

enum alloc_flags {
   ALLOC_FLAG_NOT_VIRTUAL = 0x2000,
   ALLOC_FLAG_UDMA_BUFFER = 0x40000,
   ALLOC_FLAG_HOST_ALLOCATED = 0x4000000,
   ALLOC_FLAG_CPU_VISIBLE = 0x20000000,
   ALLOC_FLAG_SHARED = 0x80000000,
};

enum alloc_heap {
   ALLOC_HEAP_LOCAL = 0,          /* CPU-visible VRAM */
   ALLOC_HEAP_INVISIBLE = 1,      /* CPU-invisible VRAM */
   ALLOC_HEAP_GART_USWC = 2,      /* write-combined system memory */
   ALLOC_HEAP_GART_CACHEABLE = 3, /* cached system memory */
};

/* Checksum of a PDD header, computed while its checksum field is 0. */
static uint32_t
radv_wddm2_pdata_checksum(const void *data, size_t size)
{
   const uint32_t *dwords = data;
   uint32_t sum = 0;

   for (uint32_t i = 0; i < size / 4; i++)
      sum += i ^ dwords[i];
   return sum;
}

static void
radv_wddm2_add_alloc_heap(struct alloc_bo_info *bo_info, uint32_t *heap_count, enum alloc_heap heap)
{
   bo_info->flags |= 1u << heap;
   bo_info->heaps[(*heap_count)++] = heap + 1;
}

static void
radv_wddm2_fill_alloc_heaps(enum radeon_bo_domain initial_domain, enum radeon_bo_flag flags, bool host_allocated,
                            struct alloc_bo_info *bo_info)
{
   uint32_t heap_count = 0;

   if (initial_domain & RADEON_DOMAIN_VRAM) {
      assert(!host_allocated);
      if (!(flags & RADEON_FLAG_CPU_ACCESS))
         radv_wddm2_add_alloc_heap(bo_info, &heap_count, ALLOC_HEAP_INVISIBLE);
      if (!(flags & RADEON_FLAG_NO_CPU_ACCESS))
         radv_wddm2_add_alloc_heap(bo_info, &heap_count, ALLOC_HEAP_LOCAL);
   }

   if ((initial_domain & RADEON_DOMAIN_GTT) || initial_domain == 0) {
      if (!(flags & RADEON_FLAG_GTT_WC))
         radv_wddm2_add_alloc_heap(bo_info, &heap_count, ALLOC_HEAP_GART_CACHEABLE);
      if (!host_allocated)
         radv_wddm2_add_alloc_heap(bo_info, &heap_count, ALLOC_HEAP_GART_USWC);
   }
}

/* Fills the private data of an allocation in pdata (zeroed, at least ALLOC_PDATA_MAX_SIZE bytes)
 * and returns its size.
 */
static uint32_t
radv_wddm2_fill_alloc_pdata(uint64_t size, unsigned alignment, enum radeon_bo_domain initial_domain,
                            enum radeon_bo_flag flags, uint64_t address, const void *cpu_ptr, uint8_t *pdata)
{
   struct alloc_header *header = (struct alloc_header *)pdata;
   struct alloc_entry *entry = (struct alloc_entry *)(header + 1);
   uint8_t *end = (uint8_t *)(entry + 1);

   entry->bo_info.section_size = sizeof(struct alloc_bo_info);
   entry->bo_info.flags = ALLOC_FLAG_NOT_VIRTUAL;
   if (!(flags & RADEON_FLAG_NO_INTERPROCESS_SHARING))
      entry->bo_info.flags |= ALLOC_FLAG_SHARED;
   if (!(flags & RADEON_FLAG_NO_CPU_ACCESS))
      entry->bo_info.flags |= ALLOC_FLAG_CPU_VISIBLE;
   if (cpu_ptr)
      entry->bo_info.flags |= ALLOC_FLAG_HOST_ALLOCATED;
   entry->bo_info.size = size;
   entry->bo_info.alignment = alignment;
   entry->bo_info.priority = 0x5;
   if (cpu_ptr)
      entry->bo_info.priority |= 0x800;
   entry->bo_info.phys_size = size;
   entry->bo_info.va_size = size;
   entry->bo_info.va_addr = address;
   entry->bo_info.flags2 = 0x1000000;
   radv_wddm2_fill_alloc_heaps(initial_domain, flags, cpu_ptr != NULL, &entry->bo_info);

   /* Shareable buffers are described as a linear 1D surface. */
   if (!(flags & RADEON_FLAG_NO_INTERPROCESS_SHARING)) {
      entry->num_planes = 1;
      entry->mip_levels = 1;
      entry->layers = 1;
      entry->samples = 1;

      struct alloc_surf *surf = (struct alloc_surf *)end;
      end += sizeof(*surf);
      entry->enabled_sections |= ALLOC_SECTION_SURF;
      surf->section_size = sizeof(*surf);
      surf->flags = 0x20000;     /* maybe "typed" */
      surf->swizzle_mode = 0x20; /* ADDR_SW_LINEAR_GENERAL */
      surf->resource_type = 1;   /* 1D */
      surf->width = size;
      surf->height = 1;
      surf->pitch_bytes = size;
      surf->aligned_height = 1;
      surf->depth = 1;
      surf->slice_size = size;
      surf->pitch_texels = size;
      surf->aligned_height2 = 1;
      surf->depth2 = 1;
      surf->size = size;
   }

   struct alloc_metadata *metadata = (struct alloc_metadata *)end;
   entry->metadata_offset = end - (uint8_t *)entry;
   end += sizeof(*metadata);
   entry->enabled_sections |= ALLOC_SECTION_METADATA;
   metadata->section_size = sizeof(*metadata);
   metadata->va_addr = address;
   metadata->va_size = size;
   if (flags & RADEON_FLAG_NO_CPU_ACCESS)
      metadata->flags |= 0x2000; /* no CPU access */
   if (flags & RADEON_FLAG_GL2_BYPASS) {
      metadata->mtype = 0x4;       /* uncached in L2 */
      metadata->mall_policy = 0x1; /* never */
   }

   entry->version = 0x9;
   entry->entry_size = end - (uint8_t *)entry;

   header->entry_size[0] = entry->entry_size;
   header->adapter_id = 0;
   header->num_entries = 1;
   header->checksum = radv_wddm2_pdata_checksum(header, sizeof(*header));

   return end - pdata;
}

static void
radv_wddm2_free_va_range(struct radv_wddm2_winsys *ws, uint64_t va, uint64_t size)
{
   const D3DKMT_FREEGPUVIRTUALADDRESS free_va = {
      .hAdapter = ws->adapter_h,
      .BaseAddress = va,
      .Size = size,
   };
   WDDM2_DISPATCH(FreeGpuVirtualAddress(&free_va));
}

static NTSTATUS
radv_wddm2_destroy_allocation(struct radv_wddm2_winsys *ws, D3DKMT_HANDLE handle)
{
   const D3DKMT_DESTROYALLOCATION2 destroy = {
      .hDevice = ws->device_h,
      .phAllocationList = &handle,
      .AllocationCount = 1,
   };
   return WDDM2_DISPATCH(DestroyAllocation2(&destroy));
}

/* Destroys an opened resource and its allocations. */
static NTSTATUS
radv_wddm2_destroy_resource(struct radv_wddm2_winsys *ws, D3DKMT_HANDLE resource_h)
{
   const D3DKMT_DESTROYALLOCATION2 destroy = {
      .hDevice = ws->device_h,
      .hResource = resource_h,
   };
   return WDDM2_DISPATCH(DestroyAllocation2(&destroy));
}

/* Raises *paging_fence_value to the paging fence value to wait for. */
static NTSTATUS
radv_wddm2_make_allocation_resident(struct radv_wddm2_winsys *ws, D3DKMT_HANDLE handle, uint64_t *paging_fence_value)
{
   D3DDDI_MAKERESIDENT make_resident = {
      .hPagingQueue = ws->paging_queue_h,
      .NumAllocations = 1,
      .AllocationList = &handle,
      .Flags =
         {
            .MustSucceed = 1,
         },
   };
   NTSTATUS status = WDDM2_DISPATCH(MakeResident(&make_resident));
   *paging_fence_value = MAX2(*paging_fence_value, make_resident.PagingFenceValue);
   return status;
}

/* Waits on the CPU for the paging queue to reach the given fence value. */
static NTSTATUS
radv_wddm2_wait_paging_fence(struct radv_wddm2_winsys *ws, uint64_t value)
{
   const D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU wait = {
      .hDevice = ws->device_h,
      .ObjectCount = 1,
      .ObjectHandleArray = &ws->paging_fence_h,
      .FenceValueArray = &value,
   };
   return WDDM2_DISPATCH(WaitForSynchronizationObjectFromCpu(&wait));
}

/* Reserves a VA range, at base_va unless it's 0, and maps it with zero (NULL PRT) pages if
 * zero_map is set. Returns 0 on failure.
 *
 * D3DDDI_RESERVEGPUVIRTUALADDRESS has no alignment: ranges the kernel picks are expected to be
 * 64 KiB aligned (its VA granularity), which covers sparse buffers (RADV_SPARSE_BUFFER_ALIGNMENT)
 * and the 64 KiB swizzle modes of sparse images. Larger alignments aren't guaranteed.
 */
static uint64_t
radv_wddm2_reserve_va_range(struct radv_wddm2_winsys *ws, uint64_t size, enum radeon_bo_flag flags, uint64_t base_va,
                            bool zero_map, uint64_t *paging_fence_value)
{
   D3DGPU_VIRTUAL_ADDRESS min, max;
   NTSTATUS status;

   if (flags & RADEON_FLAG_32BIT) {
      min = RADV_WDDM2_32BIT_HEAP_START;
      max = RADV_WDDM2_HEAP_START;
   } else if (flags & RADEON_FLAG_REPLAYABLE) {
      min = RADV_WDDM2_REPLAY_HEAP_START;
      max = RADV_WDDM2_REPLAY_HEAP_START + RADV_WDDM2_REPLAY_HEAP_SIZE;
   } else {
      min = RADV_WDDM2_HEAP_START;
      max = RADV_WDDM2_REPLAY_HEAP_START;
   }

   D3DDDI_RESERVEGPUVIRTUALADDRESS reserve = {
      .hPagingQueue = ws->paging_queue_h,
      .BaseAddress = base_va,
      .MinimumAddress = base_va ? 0 : min,
      .MaximumAddress = base_va ? 0 : max,
      .Size = size,
   };
   status = WDDM2_DISPATCH(ReserveGpuVirtualAddress(&reserve));
   if (!NT_SUCCESS(status))
      return 0;

   if (zero_map) {
      D3DDDI_MAPGPUVIRTUALADDRESS map = {
         .hPagingQueue = ws->paging_queue_h,
         .BaseAddress = reserve.VirtualAddress,
         .SizeInPages = size / 4096,
         .Protection =
            {
               .Zero = 1,
            },
      };
      status = WDDM2_DISPATCH(MapGpuVirtualAddress(&map));
      if (!NT_SUCCESS(status)) {
         radv_wddm2_free_va_range(ws, reserve.VirtualAddress, size);
         return 0;
      }
      *paging_fence_value = MAX2(*paging_fence_value, map.PagingFenceValue);
   }

   return reserve.VirtualAddress;
}

/* Creates the zeroed buffer mapped at the LOW alias of unbound sparse residency buffer pages. */
static VkResult
radv_wddm2_init_null_prt_bo(struct radv_wddm2_winsys *ws)
{
   VkResult result = VK_SUCCESS;

   if (p_atomic_read(&ws->null_prt_bug.bo))
      return VK_SUCCESS;

   simple_mtx_lock(&ws->null_prt_bug.lock);
   if (!ws->null_prt_bug.bo) {
      struct radeon_winsys_bo *bo;

      /* Zeroed: radv_wddm2_bo_create_internal() clears CPU-accessible GTT allocations. */
      result = ws->base.buffer_create(&ws->base, 8 * 1024 * 1024, 64 * 1024, RADEON_DOMAIN_GTT,
                                      RADEON_FLAG_CPU_ACCESS | RADEON_FLAG_NO_INTERPROCESS_SHARING,
                                      RADV_BO_PRIORITY_VIRTUAL, 0, &bo);
      if (result == VK_SUCCESS)
         p_atomic_set(&ws->null_prt_bug.bo, bo);
   }
   simple_mtx_unlock(&ws->null_prt_bug.lock);

   return result;
}

static uint64_t
radv_wddm2_virtual_bo_get_low_addr(const struct radv_wddm2_bo *bo)
{
   return bo->base.va & ~(1ull << RADV_WDDM2_PRT_WA_CONTROL_BIT);
}

/* Capture/replay tools (and the CTS) expect a replayable allocation without an address to get the
 * range of the replayable one just freed, as with amdgpu's VA allocator. Allocations are destroyed
 * asynchronously here, so wait for the pending destructions: the kernel then picks the lowest free
 * range.
 */
static void
radv_wddm2_wait_replayable_destroys(struct radv_wddm2_winsys *ws, enum radeon_bo_flag flags, uint64_t address)
{
   if ((flags & RADEON_FLAG_REPLAYABLE) && !address && p_atomic_read(&ws->pending_replayable_destroys))
      util_queue_finish(&ws->destroy_queue);
}

static VkResult
radv_wddm2_virtual_bo_create(struct radeon_winsys *_ws, uint64_t size, unsigned alignment,
                             enum radeon_bo_domain initial_domain, enum radeon_bo_flag flags, unsigned priority,
                             uint64_t address, struct radeon_winsys_bo **out_bo)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(_ws);
   struct radv_wddm2_bo *bo;
   uint64_t paging_fence_value = 0;
   VkResult result;

   /* For callers that check *out_bo for NULL to know whether there is a BO to destroy. */
   *out_bo = NULL;

   bo = CALLOC_STRUCT(radv_wddm2_bo);
   if (!bo)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   bo->base.initial_domain = initial_domain;
   bo->base.size = size;
   bo->ws = ws;
   bo->flags = flags;
   bo->base.is_virtual = true;
   bo->emulate_sparse_residency = !!(flags & RADEON_FLAG_EMULATE_SPARSE_RESIDENCY);

   radv_wddm2_wait_replayable_destroys(ws, flags, address);

   /* A replay address can't be honored if its range is taken. */
   const VkResult reserve_error = address ? VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;

   if (bo->emulate_sparse_residency) {
      result = radv_wddm2_init_null_prt_bo(ws);
      if (result != VK_SUCCESS) {
         fprintf(stderr, "radv/wddm2: Failed to allocate the BO for the NULL PRT workaround.\n");
         goto fail;
      }

      /* The LOW range maps the zeroed BO where nothing is bound. The HIGH one, which is the BO's
       * address (used by everything but SMEM loads, and the replay address), has the usual NULL
       * PRT (zero) pages.
       */
      const uint64_t low_va = radv_wddm2_reserve_va_range(
         ws, size, flags, address & ~(1ull << RADV_WDDM2_PRT_WA_CONTROL_BIT), false, &paging_fence_value);
      if (!low_va) {
         fprintf(stderr, "radv/wddm2: Failed to reserve the LOW VA range of a sparse buffer.\n");
         result = reserve_error;
         goto fail;
      }

      const struct radv_wddm2_bo *zero_bo = radv_wddm2_bo(ws->null_prt_bug.bo);
      for (uint64_t offset = 0; offset < size; offset += zero_bo->base.size) {
         D3DDDI_MAPGPUVIRTUALADDRESS map = {
            .hPagingQueue = ws->paging_queue_h,
            .BaseAddress = low_va + offset,
            .hAllocation = zero_bo->base.handle,
            .SizeInPages = MIN2(size - offset, zero_bo->base.size) / 4096,
         };
         NTSTATUS status = WDDM2_DISPATCH(MapGpuVirtualAddress(&map));
         if (!NT_SUCCESS(status)) {
            fprintf(stderr, "radv/wddm2: MapGpuVirtualAddress failed: 0x%X\n", (unsigned)status);
            radv_wddm2_free_va_range(ws, low_va, size);
            result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
            goto fail;
         }
         paging_fence_value = MAX2(paging_fence_value, map.PagingFenceValue);
      }

      bo->base.va = radv_wddm2_reserve_va_range(ws, size, flags, low_va | (1ull << RADV_WDDM2_PRT_WA_CONTROL_BIT), true,
                                                &paging_fence_value);
      if (bo->base.va == 0) {
         fprintf(stderr, "radv/wddm2: Failed to reserve the HIGH VA range of a sparse buffer.\n");
         radv_wddm2_free_va_range(ws, low_va, size);
         result = reserve_error;
         goto fail;
      }
   } else {
      bo->base.va = radv_wddm2_reserve_va_range(ws, size, flags, address, true, &paging_fence_value);
      if (bo->base.va == 0) {
         result = reserve_error;
         goto fail;
      }
   }

   /* Binds are queued on the rendering contexts, not on the paging queue: make sure the initial
    * mappings are done.
    */
   if (paging_fence_value)
      radv_wddm2_wait_paging_fence(ws, paging_fence_value);

   *out_bo = &bo->base;
   return VK_SUCCESS;

fail:
   FREE(bo);
   return result;
}

/* Exact allocation description for driver-internal buffers whose KMD usage is only known from
 * captures of AMD's own driver.
 */
struct radv_wddm2_bo_info_override {
   uint32_t flags;
   uint32_t priority;
   uint32_t flags2;
   uint8_t heaps[4];
   /* alloc_entry::usage: the KMD refuses the compute queue buffer without it. */
   uint32_t usage;
};

/* Adds the BO to (or removes it from) the memory RADV allocated on the adapter, as amdgpu does:
 * VRAM that can't be mapped counts as VRAM, other VRAM (imported BOs included) as visible VRAM.
 */
static void
radv_wddm2_bo_track(struct radv_wddm2_bo *bo, bool add)
{
   struct radv_wddm2_alloc_tracker *tracker = bo->ws->alloc_tracker;
   const uint64_t size = align64(bo->base.size, bo->ws->gpu_info.gart_page_size);
   const int64_t delta = add ? (int64_t)size : -(int64_t)size;

   if (bo->base.initial_domain & RADEON_DOMAIN_VRAM)
      p_atomic_add(bo->base.vram_no_cpu_access ? &tracker->allocated_vram : &tracker->allocated_vram_vis, delta);
   if (bo->base.initial_domain & RADEON_DOMAIN_GTT)
      p_atomic_add(&tracker->allocated_gtt, delta);
}

static VkResult
radv_wddm2_bo_create_internal(struct radeon_winsys *_ws, uint64_t size, unsigned alignment,
                              enum radeon_bo_domain initial_domain, enum radeon_bo_flag flags, unsigned priority,
                              uint64_t address, void *cpu_ptr, const struct radv_wddm2_bo_info_override *override,
                              struct radeon_winsys_bo **out_bo)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(_ws);
   struct radv_wddm2_bo *bo;
   NTSTATUS status;
   VkResult result;

   /* For callers that check *out_bo for NULL to know whether there is a BO to destroy. */
   *out_bo = NULL;

   bo = CALLOC_STRUCT(radv_wddm2_bo);
   if (!bo)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   /* BOs that may be exported are created as resources shared through NT handles. Driver-internal
    * buffers (with an override) are never exported.
    */
   const bool shareable = !override && !(flags & RADEON_FLAG_NO_INTERPROCESS_SHARING);

   /* The KMD refuses to share CPU-visible VRAM: use write-combined GTT instead, which the kernel
    * could also move such a buffer to.
    */
   if (shareable && initial_domain == RADEON_DOMAIN_VRAM && !(flags & RADEON_FLAG_NO_CPU_ACCESS)) {
      initial_domain = RADEON_DOMAIN_GTT;
      flags |= RADEON_FLAG_GTT_WC;
   }

   bo->base.initial_domain = initial_domain;
   bo->base.vram_no_cpu_access = (initial_domain & RADEON_DOMAIN_VRAM) && (flags & RADEON_FLAG_NO_CPU_ACCESS);
   bo->ws = ws;
   bo->flags = flags;

   radv_wddm2_wait_replayable_destroys(ws, flags, address);

   uint32_t phys_alignment = MAX2(alignment, 0x1000);
   if (initial_domain & RADEON_DOMAIN_VRAM) {
      if (size >= 0x10000)
         phys_alignment = MAX2(phys_alignment, 0x10000);
      if (size >= 0x40000)
         phys_alignment = MAX2(phys_alignment, 0x40000);
   }
   const uint64_t phys_size = align64(size, phys_alignment);

   uint8_t alloc_pdata[ALLOC_PDATA_MAX_SIZE] = {0};
   /* Importers map shared resources at an address of their own, so their description has none. */
   const uint32_t pdata_size = radv_wddm2_fill_alloc_pdata(phys_size, phys_alignment, initial_domain, flags,
                                                           shareable ? 0 : address, cpu_ptr, alloc_pdata);
   if (override) {
      /* The header checksum only covers the header, so the entry can be patched. */
      struct alloc_entry *entry = (struct alloc_entry *)(alloc_pdata + sizeof(struct alloc_header));
      entry->bo_info.flags = override->flags;
      entry->bo_info.priority = override->priority;
      entry->bo_info.flags2 = override->flags2;
      memcpy(entry->bo_info.heaps, override->heaps, sizeof(entry->bo_info.heaps));
      entry->usage = override->usage;
   }

   D3DDDI_ALLOCATIONINFO2 alloc_info = {
      .pSystemMem = cpu_ptr,
      .pPrivateDriverData = alloc_pdata,
      .PrivateDriverDataSize = pdata_size,
      .VidPnSourceId = 0xffffffff,
      .Priority = D3DDDI_ALLOCATIONPRIORITY_NORMAL,
   };

   struct create_alloc_pdata create_pdata = {
      .adapter_id = 0,
      .flags = 0x80,
      .pdata_size = pdata_size,
   };
   create_pdata.checksum = radv_wddm2_pdata_checksum(&create_pdata, sizeof(create_pdata));

   D3DKMT_CREATEALLOCATION create = {
      .hDevice = ws->device_h,
      .pPrivateDriverData = &create_pdata,
      .PrivateDriverDataSize = sizeof(create_pdata),
      .NumAllocations = 1,
      .pAllocationInfo2 = &alloc_info,
   };
   /* Like AMD's driver, create driver-internal buffers as plain allocations, not resources.
    * Without NtSecuritySharing, shared resources get a global (KMT) handle instead, and
    * D3DKMTShareObjects fails on them.
    */
   if (!override) {
      create.Flags.CreateResource = 1;
      create.Flags.NonSecure = 1;
      create.Flags.CreateShared = shareable;
      create.Flags.NtSecuritySharing = shareable;
   }

   status = WDDM2_DISPATCH(CreateAllocation2(&create));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: CreateAllocation2 failed: 0x%X\n", (unsigned)status);
      result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
      goto fail_free_bo;
   }

   bo->base.obj_id = alloc_info.hAllocation;
   bo->base.size = phys_size;
   bo->base.handle = alloc_info.hAllocation;
   /* Shared resources can only be destroyed through their resource handle. */
   if (shareable)
      bo->resource_h = create.hResource;

   /* 32-bit addressing wins over the replay heap: replayable shaders must stay reachable through
    * 32-bit pointers, and their replay address comes in as BaseAddress anyway.
    */
   D3DGPU_VIRTUAL_ADDRESS min, max;
   if (flags & RADEON_FLAG_32BIT) {
      min = RADV_WDDM2_32BIT_HEAP_START;
      max = RADV_WDDM2_HEAP_START;
   } else if (flags & RADEON_FLAG_REPLAYABLE) {
      min = RADV_WDDM2_REPLAY_HEAP_START;
      max = RADV_WDDM2_REPLAY_HEAP_START + RADV_WDDM2_REPLAY_HEAP_SIZE;
   } else {
      min = RADV_WDDM2_HEAP_START;
      max = RADV_WDDM2_REPLAY_HEAP_START;
   }

   /* With a 0 BaseAddress, the kernel picks the address between min and max. */
   D3DDDI_MAPGPUVIRTUALADDRESS map = {
      .hPagingQueue = ws->paging_queue_h,
      .BaseAddress = address,
      .MinimumAddress = min,
      .MaximumAddress = max,
      .hAllocation = bo->base.handle,
      .SizeInPages = phys_size / 4096,
      .Protection =
         {
            .Write = !(flags & RADEON_FLAG_READ_ONLY),
         },
   };
   status = WDDM2_DISPATCH(MapGpuVirtualAddress(&map));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: MapGpuVirtualAddress failed: 0x%X\n", (unsigned)status);
      result = address ? VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;
      goto fail_destroy_alloc;
   }
   bo->base.va = map.VirtualAddress;

   /* Allocations stay resident until they are destroyed. */
   uint64_t paging_fence_value = map.PagingFenceValue;
   status = radv_wddm2_make_allocation_resident(ws, bo->base.handle, &paging_fence_value);
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: MakeResident failed: 0x%X\n", (unsigned)status);
      result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
      goto fail_destroy_alloc;
   }

   status = radv_wddm2_wait_paging_fence(ws, paging_fence_value);
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: WaitForSynchronizationObjectFromCpu failed: 0x%X\n", (unsigned)status);
      result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
      goto fail_destroy_alloc;
   }

   /* New allocations must be zeroed, like amdgpu's (VK_EXT_zero_initialize_device_memory relies on
    * it). The OS only reports that (Flags.Zeroed) for system memory it backed with zero pages:
    * otherwise, the pages can hold what an earlier allocation of the process left there.
    */
   if ((initial_domain & RADEON_DOMAIN_GTT) && !cpu_ptr && !create.Flags.Zeroed &&
       !(flags & RADEON_FLAG_NO_CPU_ACCESS)) {
      D3DKMT_LOCK2 lock = {
         .hDevice = ws->device_h,
         .hAllocation = bo->base.handle,
      };
      status = WDDM2_DISPATCH(Lock2(&lock));
      if (!NT_SUCCESS(status)) {
         fprintf(stderr, "radv/wddm2: Lock2 failed: 0x%X\n", (unsigned)status);
         result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
         goto fail_destroy_alloc;
      }

      memset(lock.pData, 0, phys_size);

      const D3DKMT_UNLOCK2 unlock = {
         .hDevice = ws->device_h,
         .hAllocation = bo->base.handle,
      };
      status = WDDM2_DISPATCH(Unlock2(&unlock));
      assert(NT_SUCCESS(status));
   }

   radv_wddm2_bo_track(bo, true);
   if (ws->debug_all_bos)
      radv_winsys_bo_list_add(&ws->global_bo_list, &bo->base);
   if (ws->debug_log_bos)
      radv_winsys_log_bo(&ws->bo_log, &bo->base, false);

   *out_bo = &bo->base;
   return VK_SUCCESS;

fail_destroy_alloc:
   status = bo->resource_h ? radv_wddm2_destroy_resource(ws, bo->resource_h)
                           : radv_wddm2_destroy_allocation(ws, bo->base.handle);
   assert(NT_SUCCESS(status));
fail_free_bo:
   FREE(bo);
   return result;
}

static VkResult
radv_wddm2_bo_create(struct radeon_winsys *_ws, uint64_t size, unsigned alignment, enum radeon_bo_domain initial_domain,
                     enum radeon_bo_flag flags, unsigned priority, uint64_t address, struct radeon_winsys_bo **out_bo)
{
   if (flags & RADEON_FLAG_VIRTUAL)
      return radv_wddm2_virtual_bo_create(_ws, size, alignment, initial_domain, flags, priority, address, out_bo);

   return radv_wddm2_bo_create_internal(_ws, size, alignment, initial_domain, flags, priority, address, NULL, NULL,
                                        out_bo);
}

static VkResult
radv_wddm2_bo_from_ptr(struct radeon_winsys *_ws, void *pointer, uint64_t size, unsigned priority,
                       struct radeon_winsys_bo **out_bo)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(_ws);
   enum radeon_bo_domain initial_domain = RADEON_DOMAIN_GTT;
   enum radeon_bo_flag flags = RADEON_FLAG_NO_INTERPROCESS_SHARING | RADEON_FLAG_CPU_ACCESS;
   unsigned alignment = ws->gpu_info.gart_page_size;

   return radv_wddm2_bo_create_internal(_ws, size, alignment, initial_domain, flags, priority, 0, pointer, NULL,
                                        out_bo);
}

/* Each call makes a new NT object for the resource, which the caller owns. Imported BOs are
 * resources too, so they can be exported again.
 */
static bool
radv_wddm2_bo_get_handle(struct radeon_winsys *_ws, struct radeon_winsys_bo *_bo, const void *security_attributes,
                         uint32_t access, void **handle)
{
   struct radv_wddm2_bo *bo = radv_wddm2_bo(_bo);
   const SECURITY_ATTRIBUTES *sa = security_attributes;

   if (!bo->resource_h)
      return false;

   /* The object attributes are mandatory, even without security attributes. */
   OBJECT_ATTRIBUTES oa = {
      .Length = sizeof(OBJECT_ATTRIBUTES),
      .Attributes = sa && sa->bInheritHandle ? OBJ_INHERIT : 0,
      .SecurityDescriptor = sa ? sa->lpSecurityDescriptor : NULL,
   };
   HANDLE nt_handle;
   NTSTATUS status = WDDM2_DISPATCH(ShareObjects(1, &bo->resource_h, &oa, access, &nt_handle));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: ShareObjects failed: 0x%X\n", (unsigned)status);
      return false;
   }

   *handle = nt_handle;
   return true;
}

/* Maps the addrlib AddrSwizzleMode of AMD's surface private data to a GFX9-GFX11 SW_MODE, or -1.
 * 0..27 are the hardware values; ADDR_SW_LINEAR_GENERAL (32) is what buffers use.
 */
static int
radv_wddm2_sw_mode(uint32_t swizzle_mode)
{
   if (swizzle_mode == 32)
      return 0;
   if (swizzle_mode > 27 || (swizzle_mode >= 12 && swizzle_mode <= 15))
      return -1;
   return swizzle_mode;
}

static VkResult
radv_wddm2_bo_from_handle(struct radeon_winsys *_ws, void *handle, unsigned priority, struct radeon_winsys_bo **out_bo,
                          uint64_t *alloc_size)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(_ws);
   struct radv_wddm2_bo *bo;
   NTSTATUS status;
   VkResult result;

   /* For callers that check *out_bo for NULL to know whether there is a BO to destroy. */
   *out_bo = NULL;

   bo = CALLOC_STRUCT(radv_wddm2_bo);
   if (!bo)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   bo->base.initial_domain = RADEON_DOMAIN_VRAM;
   bo->ws = ws;
   bo->flags = 0;

   /* Query the sizes of the private data to allocate. */
   D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE query_info = {
      .hDevice = ws->device_h,
      .hNtHandle = (HANDLE)handle,
   };
   status = WDDM2_DISPATCH(QueryResourceInfoFromNtHandle(&query_info));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: QueryResourceInfoFromNtHandle failed: 0x%X\n", (unsigned)status);
      result = VK_ERROR_INVALID_EXTERNAL_HANDLE;
      goto fail_free_bo;
   }
   if (query_info.NumAllocations == 0) {
      result = VK_ERROR_INVALID_EXTERNAL_HANDLE;
      goto fail_free_bo;
   }

   /* One buffer for the total, resource and runtime private data and the allocation infos. */
   void *pdata =
      calloc(1, query_info.TotalPrivateDriverDataSize + query_info.ResourcePrivateDriverDataSize +
                   query_info.PrivateRuntimeDataSize + query_info.NumAllocations * sizeof(D3DDDI_OPENALLOCATIONINFO2));
   if (!pdata) {
      result = VK_ERROR_OUT_OF_HOST_MEMORY;
      goto fail_free_bo;
   }
   void *res_pdata = (uint8_t *)pdata + query_info.TotalPrivateDriverDataSize;
   void *runtime_data = (uint8_t *)res_pdata + query_info.ResourcePrivateDriverDataSize;
   D3DDDI_OPENALLOCATIONINFO2 *alloc_info =
      (D3DDDI_OPENALLOCATIONINFO2 *)((uint8_t *)runtime_data + query_info.PrivateRuntimeDataSize);

   D3DKMT_OPENRESOURCEFROMNTHANDLE open_resource = {
      .hDevice = ws->device_h,
      .hNtHandle = (HANDLE)handle,
      .NumAllocations = query_info.NumAllocations,
      .pOpenAllocationInfo2 = alloc_info,
      .TotalPrivateDriverDataBufferSize = query_info.TotalPrivateDriverDataSize,
      .pTotalPrivateDriverDataBuffer = pdata,
      .ResourcePrivateDriverDataSize = query_info.ResourcePrivateDriverDataSize,
      .pResourcePrivateDriverData = res_pdata,
      .PrivateRuntimeDataSize = query_info.PrivateRuntimeDataSize,
      .pPrivateRuntimeData = runtime_data,
   };
   status = WDDM2_DISPATCH(OpenResourceFromNtHandle(&open_resource));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: OpenResourceFromNtHandle failed: 0x%X\n", (unsigned)status);
      result = VK_ERROR_INVALID_EXTERNAL_HANDLE;
      goto fail_free_pdata;
   }
   bo->resource_h = open_resource.hResource;

   /* The private data of the first allocation, laid out as in radv_wddm2_fill_alloc_pdata. Don't read past the
    * private data the KMD returned.
    */
   const size_t entry_end = sizeof(struct alloc_header) + sizeof(struct alloc_entry);
   if (query_info.TotalPrivateDriverDataSize < entry_end) {
      fprintf(stderr, "radv/wddm2: The imported resource has too little private driver data (%u bytes).\n",
              query_info.TotalPrivateDriverDataSize);
      result = VK_ERROR_INVALID_EXTERNAL_HANDLE;
      goto fail_destroy_alloc;
   }
   const struct alloc_entry *entry = (const struct alloc_entry *)((uint8_t *)pdata + sizeof(struct alloc_header));
   const struct alloc_surf *surf = (const struct alloc_surf *)(entry + 1);
   const bool has_surf = (entry->enabled_sections & ALLOC_SECTION_SURF) &&
                         query_info.TotalPrivateDriverDataSize >= entry_end + sizeof(struct alloc_surf);

   bo->base.obj_id = bo->base.handle = alloc_info[0].hAllocation;
   bo->base.size = entry->bo_info.phys_size;

   /* The surface layout D3D12 chose, without any compression: D3D12 keeps shared resources
    * decompressed and AMD's driver doesn't compress imports either. Without a surface section or
    * with an unknown swizzle mode, which includes all of them on GFX12, the metadata stays empty:
    * the BO can still back buffers, but D3D12 resources can't be imported as images.
    */
   const int sw_mode = has_surf && ws->gpu_info.gfx_level < GFX12 ? radv_wddm2_sw_mode(surf->swizzle_mode) : -1;
   if (sw_mode >= 0) {
      bo->md.metadata_type = RADEON_METADATA_TYPE_KMW;
      bo->md.u.gfx9.swizzle_mode = sw_mode;
      bo->md.kmw.pitch_bytes = surf->pitch_bytes;
      bo->md.kmw.tile_swizzle = surf->pipe_bank_xor;
   }

   D3DDDI_MAPGPUVIRTUALADDRESS map = {
      .hPagingQueue = ws->paging_queue_h,
      .MinimumAddress = RADV_WDDM2_HEAP_START,
      .MaximumAddress = RADV_WDDM2_REPLAY_HEAP_START,
      .hAllocation = bo->base.handle,
      .Protection =
         {
            .Write = 1,
         },
   };
   status = WDDM2_DISPATCH(MapGpuVirtualAddress(&map));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: MapGpuVirtualAddress failed: 0x%X\n", (unsigned)status);
      result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
      goto fail_destroy_alloc;
   }
   bo->base.va = map.VirtualAddress;

   if (alloc_size)
      *alloc_size = bo->base.size;

   uint64_t paging_fence_value = map.PagingFenceValue;
   status = radv_wddm2_make_allocation_resident(ws, bo->base.handle, &paging_fence_value);
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: MakeResident failed: 0x%X\n", (unsigned)status);
      result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
      goto fail_destroy_alloc;
   }

   status = radv_wddm2_wait_paging_fence(ws, paging_fence_value);
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: WaitForSynchronizationObjectFromCpu failed: 0x%X\n", (unsigned)status);
      result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
      goto fail_destroy_alloc;
   }

   free(pdata);
   radv_wddm2_bo_track(bo, true);
   *out_bo = &bo->base;
   return VK_SUCCESS;

fail_destroy_alloc:
   /* This also releases the VA range MapGpuVirtualAddress picked. */
   radv_wddm2_destroy_resource(ws, bo->resource_h);
fail_free_pdata:
   free(pdata);
fail_free_bo:
   FREE(bo);
   return result;
}

/* Imported allocations are treated as CPU-accessible VRAM. */
static bool
radv_wddm2_bo_get_flags_from_handle(struct radeon_winsys *_ws, void *handle, enum radeon_bo_domain *domains,
                                    enum radeon_bo_flag *flags)
{
   *domains = RADEON_DOMAIN_VRAM;
   *flags = RADEON_FLAG_CPU_ACCESS;

   return true;
}

static bool
radv_wddm2_bo_set_metadata(struct radeon_winsys *ws, struct radeon_winsys_bo *bo, struct radeon_bo_metadata *md)
{
   /* No-op: the KMD only gets the surface description in the private driver data at allocation
    * time. There is no separate opaque metadata to attach afterwards.
    */
   return true;
}

static bool
radv_wddm2_bo_get_metadata(struct radeon_winsys *_ws, struct radeon_winsys_bo *_bo, struct radeon_bo_metadata *md)
{
   struct radv_wddm2_bo *bo = radv_wddm2_bo(_bo);

   memcpy(md, &bo->md, sizeof(*md));
   return true;
}

static void *
radv_wddm2_bo_map(struct radeon_winsys *_ws, struct radeon_winsys_bo *_bo, bool use_fixed_addr, void *fixed_addr)
{
   struct radv_wddm2_bo *bo = radv_wddm2_bo(_bo);
   NTSTATUS status;

   /* Lock2 picks the CPU address: it can't place mappings (VK_EXT_map_memory_placed). */
   if (use_fixed_addr)
      return NULL;

   if (bo->map)
      return bo->map;

   if (bo->flags & RADEON_FLAG_NO_CPU_ACCESS) {
      fprintf(stderr, "radv/wddm2: Attempt to map a BO without CPU access.\n");
      return NULL;
   }

   D3DKMT_LOCK2 lock = {
      .hDevice = bo->ws->device_h,
      .hAllocation = bo->base.handle,
   };
   status = WDDM2_DISPATCH(Lock2(&lock));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: Lock2 failed: 0x%X\n", (unsigned)status);
      return NULL;
   }

   bo->map = lock.pData;

   return lock.pData;
}

static bool
radv_wddm2_bo_unmap(struct radeon_winsys *_ws, struct radeon_winsys_bo *_bo, bool replace)
{
   struct radv_wddm2_bo *bo = radv_wddm2_bo(_bo);

   if (bo->map == NULL)
      return true;

   const D3DKMT_UNLOCK2 unlock = {
      .hDevice = bo->ws->device_h,
      .hAllocation = bo->base.handle,
   };
   if (!NT_SUCCESS(WDDM2_DISPATCH(Unlock2(&unlock))))
      return false;

   bo->map = NULL;
   return true;
}

/* Allocations are made resident when they are created and stay resident until they are destroyed. */
static VkResult
radv_wddm2_bo_make_resident(struct radeon_winsys *_ws, struct radeon_winsys_bo *_bo, bool resident)
{
   return VK_SUCCESS;
}

/* Runs on ws->destroy_queue: D3DKMTDestroyAllocation2 blocks until the work queued before it is
 * done, which may itself wait for a semaphore the application signals later.
 */
static void
radv_wddm2_bo_destroy_job(void *job, void *gdata, int thread_index)
{
   struct radv_wddm2_bo *bo = job;
   struct radv_wddm2_winsys *ws = bo->ws;

   /* Destroying the allocation releases its residency and its GPU mapping once the work queued
    * before it is done (evicting it first wouldn't wait). A VA range that MapGpuVirtualAddress
    * picked is released with it: freeing it here as well could free a range that another
    * allocation got in the meantime.
    */
   NTSTATUS status = bo->resource_h ? radv_wddm2_destroy_resource(ws, bo->resource_h)
                                    : radv_wddm2_destroy_allocation(ws, bo->base.handle);
   if (!NT_SUCCESS(status))
      fprintf(stderr, "radv/wddm2: DestroyAllocation2 failed: 0x%X\n", (unsigned)status);

   if (bo->owns_va_range)
      radv_wddm2_free_va_range(ws, bo->base.va, bo->base.size);

   if (bo->flags & RADEON_FLAG_REPLAYABLE)
      p_atomic_dec(&ws->pending_replayable_destroys);

   FREE(bo);
}

static void
radv_wddm2_bo_destroy(struct radeon_winsys *_ws, struct radeon_winsys_bo *_bo)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(_ws);
   struct radv_wddm2_bo *bo = radv_wddm2_bo(_bo);

   /* Virtual BOs have no allocation, only reserved VA ranges. */
   if (bo->base.is_virtual) {
      radv_wddm2_free_va_range(ws, bo->base.va, bo->base.size);
      if (bo->emulate_sparse_residency)
         radv_wddm2_free_va_range(ws, radv_wddm2_virtual_bo_get_low_addr(bo), bo->base.size);
      FREE(bo);
      return;
   }

   radv_wddm2_bo_unmap(_ws, _bo, false);
   radv_wddm2_bo_track(bo, false);

   if (ws->debug_all_bos)
      radv_winsys_bo_list_del(&ws->global_bo_list, &bo->base);
   if (ws->debug_log_bos)
      radv_winsys_log_bo(&ws->bo_log, &bo->base, true);

   if (bo->flags & RADEON_FLAG_REPLAYABLE)
      p_atomic_inc(&ws->pending_replayable_destroys);
   util_queue_add_job(&ws->destroy_queue, bo, NULL, radv_wddm2_bo_destroy_job, NULL, 0);
}

/* Maps [offset, offset + size) of a virtual BO to bo at bo_offset, or unmaps it if bo is NULL.
 * The page table updates are queued on the context of the given ring, ordered with its
 * submissions through the queue's VM fence.
 */
static VkResult
radv_wddm2_bo_virtual_bind(struct radeon_winsys *_ws, struct radeon_winsys_ctx *_ctx, enum amd_ip_type ip_type,
                           unsigned ring_index, struct radeon_winsys_bo *_parent, uint64_t offset, uint64_t size,
                           struct radeon_winsys_bo *_bo, uint64_t bo_offset)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(_ws);
   struct radv_wddm2_ctx *ctx = radv_wddm2_ctx(_ctx);
   struct radv_wddm2_bo *parent = radv_wddm2_bo(_parent);
   struct radv_wddm2_bo *bo = radv_wddm2_bo(_bo);
   const struct radv_wddm2_bo *zero_bo = radv_wddm2_bo(ws->null_prt_bug.bo);
   const uint64_t low_va = radv_wddm2_virtual_bo_get_low_addr(parent);
   uint32_t op_count = 1;

   assert(parent->base.is_virtual);
   assert(!bo || !bo->base.is_virtual);

   /* The LOW alias maps the same memory, or the zeroed BO when unbound. */
   if (parent->emulate_sparse_residency)
      op_count += bo ? 1 : DIV_ROUND_UP(size, zero_bo->base.size);

   D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION *ops = CALLOC(op_count, sizeof(*ops));
   if (!ops)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   if (bo) {
      for (uint32_t i = 0; i < op_count; i++) {
         ops[i] = (D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION){
            .OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP_PROTECT,
            .MapProtect =
               {
                  .BaseAddress = (i ? low_va : parent->base.va) + offset,
                  .SizeInBytes = size,
                  .hAllocation = bo->base.handle,
                  .AllocationOffsetInBytes = bo_offset,
                  .AllocationSizeInBytes = size,
                  .Protection =
                     {
                        .Write = 1,
                     },
                  .DriverProtection = 1,
               },
         };
      }
   } else {
      ops[0] = (D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION){
         .OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_UNMAP,
         .Unmap =
            {
               .BaseAddress = parent->base.va + offset,
               .SizeInBytes = size,
               .Protection =
                  {
                     .Zero = 1,
                  },
            },
      };
      for (uint32_t i = 1; i < op_count; i++) {
         const uint64_t chunk_offset = (i - 1) * zero_bo->base.size;
         const uint64_t chunk_size = MIN2(size - chunk_offset, zero_bo->base.size);

         ops[i] = (D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION){
            .OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP_PROTECT,
            .MapProtect =
               {
                  .BaseAddress = low_va + offset + chunk_offset,
                  .SizeInBytes = chunk_size,
                  .hAllocation = zero_bo->base.handle,
                  .AllocationSizeInBytes = chunk_size,
                  .DriverProtection = 1,
               },
         };
      }
   }

   /* One operation per update, each waiting for the previous one: an update that maps the same
    * allocation range twice (both aliases) fails with STATUS_INVALID_PARAMETER.
    */
   struct radv_wddm2_queue *queue;
   VkResult result = radv_wddm2_ctx_get_queue(ctx, ip_type, ring_index, &queue);
   for (uint32_t i = 0; result == VK_SUCCESS && i < op_count; i++) {
      uint64_t fence_value;
      result = radv_wddm2_queue_begin_vm_update(queue, &fence_value);
      if (result != VK_SUCCESS)
         break;

      const D3DKMT_UPDATEGPUVIRTUALADDRESS update = {
         .hDevice = ws->device_h,
         .hContext = queue->context_h,
         .hFenceObject = queue->vm_fence.handle,
         .FenceValue = fence_value,
         .Operations = &ops[i],
         .NumOperations = 1,
      };
      NTSTATUS status = WDDM2_DISPATCH(UpdateGpuVirtualAddress(&update));
      if (!NT_SUCCESS(status)) {
         const uint64_t va = ops[i].OperationType == D3DDDI_UPDATEGPUVIRTUALADDRESS_UNMAP
                                ? ops[i].Unmap.BaseAddress
                                : ops[i].MapProtect.BaseAddress;
         fprintf(stderr, "radv/wddm2: UpdateGpuVirtualAddress at 0x%" PRIx64 " failed: 0x%X\n", va, (unsigned)status);
         result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
         break;
      }

      radv_wddm2_queue_end_vm_update(queue);
   }

   FREE(ops);
   return result;
}

static void
radv_wddm2_dump_bo_log(struct radeon_winsys *_ws, FILE *file)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(_ws);

   if (!ws->debug_log_bos)
      return;

   radv_winsys_dump_bo_log(&ws->bo_log, file);
}

static void
radv_wddm2_dump_bo_ranges(struct radeon_winsys *_ws, FILE *file)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(_ws);

   if (ws->debug_all_bos)
      radv_winsys_dump_bo_ranges(&ws->global_bo_list, file);
   else
      fprintf(file, "  To get BO VA ranges, please specify RADV_DEBUG=allbos\n");
}

VkResult
radv_wddm2_bo_create_queue_aux(struct radv_wddm2_winsys *ws, uint32_t engine_id, struct radeon_winsys_bo **out_bo)
{
   /* As AMD's driver creates it for compute contexts without hardware scheduling: 64 KiB,
    * CPU-visible, not virtual, cacheable GTT only, GPU-mapped but never CPU-mapped.
    */
   const struct radv_wddm2_bo_info_override override = {
      .flags = ALLOC_FLAG_CPU_VISIBLE | ALLOC_FLAG_NOT_VIRTUAL | (1u << ALLOC_HEAP_GART_CACHEABLE),
      .priority = 0x1805,
      .flags2 = 0x1810000,
      .heaps = {ALLOC_HEAP_GART_CACHEABLE + 1},
      .usage = engine_id, /* the same as in the compute context private data */
   };

   /* Like AMD's driver, put the GPU address into the allocation description and map exactly
    * there. Reserve it from the kernel first so it can't collide with kernel-chosen addresses.
    */
   const uint64_t size = 0x10000;
   D3DDDI_RESERVEGPUVIRTUALADDRESS reserve = {
      .hAdapter = ws->adapter_h,
      .MinimumAddress = RADV_WDDM2_HEAP_START,
      .MaximumAddress = RADV_WDDM2_REPLAY_HEAP_START,
      .Size = size,
      .ReservationType = D3DDDIGPUVIRTUALADDRESS_RESERVE_NO_ACCESS,
   };
   NTSTATUS status = WDDM2_DISPATCH(ReserveGpuVirtualAddress(&reserve));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: ReserveGpuVirtualAddress failed: 0x%X\n", (unsigned)status);
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   }

   VkResult result =
      radv_wddm2_bo_create_internal(&ws->base, size, 0x1000, RADEON_DOMAIN_GTT, RADEON_FLAG_NO_INTERPROCESS_SHARING, 0,
                                    reserve.VirtualAddress, NULL, &override, out_bo);
   if (result == VK_SUCCESS)
      radv_wddm2_bo(*out_bo)->owns_va_range = true;
   else
      radv_wddm2_free_va_range(ws, reserve.VirtualAddress, size);
   return result;
}

void
radv_wddm2_bo_init_functions(struct radv_wddm2_winsys *ws)
{
   ws->base.buffer_create = radv_wddm2_bo_create;
   ws->base.buffer_destroy = radv_wddm2_bo_destroy;
   ws->base.buffer_map = radv_wddm2_bo_map;
   ws->base.buffer_unmap = radv_wddm2_bo_unmap;
   ws->base.buffer_make_resident = radv_wddm2_bo_make_resident;
   ws->base.buffer_from_ptr = radv_wddm2_bo_from_ptr;
   ws->base.buffer_get_handle = radv_wddm2_bo_get_handle;
   ws->base.buffer_from_handle = radv_wddm2_bo_from_handle;
   ws->base.buffer_get_flags_from_handle = radv_wddm2_bo_get_flags_from_handle;
   ws->base.buffer_set_metadata = radv_wddm2_bo_set_metadata;
   ws->base.buffer_get_metadata = radv_wddm2_bo_get_metadata;
   ws->base.buffer_virtual_bind = radv_wddm2_bo_virtual_bind;
   ws->base.dump_bo_ranges = radv_wddm2_dump_bo_ranges;
   ws->base.dump_bo_log = radv_wddm2_dump_bo_log;
}
