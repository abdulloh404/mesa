/*
 * Copyright © 2022 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */
#include "nvk_device.h"

#include "nvk_cmd_buffer.h"
#include "nvk_entrypoints.h"
#include "nvk_instance.h"
#include "nvk_physical_device.h"
#include "nvk_sampler.h"
#include "nvk_shader.h"
#include "nvkmd/nvkmd.h"

#include "vk_app_workarounds.h"
#include "vk_common_entrypoints.h"
#include "vk_drm_syncobj.h"
#include "vk_pipeline_cache.h"
#include "vk_debug_utils.h"
#include "util/os_time.h"
#include "util/u_printf.h"
#include "util/u_thread.h"
#include "vulkan/wsi/wsi_common.h"

#include "cl9097.h"
#include "clb097.h"
#include "clb197.h"
#include "clc397.h"

static void
nvk_shader_trap_handler_dump_regs(struct nvk_shader_trap_ctx *ctx, unsigned warp_index)
{
   struct nak_trap_warp_data *warp = &ctx->map->warp[warp_index];
   const struct nak_trap_warp_regs *regs = &ctx->map->regs;

   warp->driver_request = NAK_TRAP_DRIVER_REQUEST_DUMP_REGISTERS;
   while (warp->driver_request != NAK_TRAP_DRIVER_REQUEST_NONE)
      os_time_sleep(10); // 10 us

   _debug_printf("MACTIVE: %08x MKILL: %08x MEXITED: %08x SHADER_TYPE: %u\n",
                 regs->mactive,
                 regs->mkill,
                 regs->mexited,
                 regs->shader_type);

   for (unsigned i = 0; i < 16; i++)
      if (regs->bar[i] != 0)
         _debug_printf("B%u: %08x\n", i, regs->bar[i]);

   for (unsigned i = 0; i < regs->regalloc; i++)
      if (regs->ur[i] != 0)
         _debug_printf("UR%u: %08x\n", i, regs->ur[i]);

   _debug_printf("UP:");
   for (unsigned i = 0; i < 8; i++)
      _debug_printf("%i", regs->up[i]);
   _debug_printf("\n");

   _debug_printf("LANE:");
   for (unsigned lane = 0; lane < 32; ++lane)
      _debug_printf(" %08x", regs->lane[lane].lane);
   _debug_printf("\n");

   for (unsigned i = 0; i < regs->regalloc; i++) {
      unsigned lane;
      for (lane = 0; lane < 32; ++lane)
         if (regs->lane[lane].r[i] != 0)
            break;
      if (lane == 32) // all lanes are 0
         continue;
      _debug_printf("R%u:", i);
      for (unsigned lane = 0; lane < 32; ++lane)
         _debug_printf(" %08x", regs->lane[lane].r[i]);
      _debug_printf("\n");
   }

   for (unsigned i = 0; i < 8; i++) {
      unsigned lane;
      for (lane = 0; lane < 32; ++lane)
         if (regs->lane[lane].p[i] != 0)
            break;
      if (lane == 32) // all lanes are 0
         continue;
      _debug_printf("P%u:", i);
      for (lane = 0; lane < 32; ++lane)
         _debug_printf(" %i", regs->lane[lane].p[i]);
      _debug_printf("\n");
   }

   if (regs->shader_type == 6) // no attributes in CS
      return;

   for (unsigned i = 0; i < 256; i++) {
      unsigned lane;
      for (lane = 0; lane < 32; ++lane)
         if (regs->lane[lane].attr[i] != 0)
            break;
      if (lane == 32) // all lanes are 0
         continue;
      _debug_printf("A[%x]:", i * 4);
      for (lane = 0; lane < 32; ++lane)
         _debug_printf(" %08x", regs->lane[lane].attr[i]);
      _debug_printf("\n");
   }
}

static int
nvk_shader_trap_handler(void *priv)
{
   struct nvk_shader_trap_ctx *ctx = (struct nvk_shader_trap_ctx *)priv;

   while (ctx->stay_alive) {
      os_time_sleep(1000); // 1 ms
      if (!ctx->map->active_counter)
         continue;
      for (uint w = 0; w < ctx->num_warps; ++w) {
         struct nak_trap_warp_data *warp = &ctx->map->warp[w];
         if (warp->status == NAK_TRAP_STATUS_INACTIVE)
            continue;
         if (warp->status != NAK_TRAP_STATUS_ACTIVE_ACKED) {
            const uint sm_id = (warp->virtid >> 20) & 0xff;
            const uint warp_id = (warp->virtid >> 8) & 0x3f;
            _debug_printf("------------------------\n");
            _debug_printf("TRAP on SM%u/WARP%u/%08x\n", sm_id, warp_id, warp->trap_return_mask);
            _debug_printf("PC: %016lx\n", warp->trap_return_pc);
            _debug_printf("WARPERRORSTATUS: %08x\n", warp->warperrorstatus);
            _debug_printf("GLOBALERRORSTATUS: %08x\n", warp->globalerrorstatus);
            nvk_shader_trap_handler_dump_regs(ctx, w);
            _debug_printf("------------------------\n");
            warp->status = NAK_TRAP_STATUS_ACTIVE_ACKED;
         }
         if (warp->driver_request == NAK_TRAP_DRIVER_REQUEST_NONE) {
            _debug_printf("Requesting resume\n");
            warp->driver_request = NAK_TRAP_DRIVER_REQUEST_RESUME;
         }
      }
   }
   return thrd_success;
}

static VkResult
nvk_start_shader_trap_handler(struct nvk_shader_trap_ctx *ctx)
{
   ctx->stay_alive = true;
   int rv = u_thread_create(&ctx->thread, nvk_shader_trap_handler, (void *)ctx);
   if (rv != thrd_success) {
      _debug_printf("failed to start shader trap handler\n");
      ctx->stay_alive = false;
      return VK_ERROR_INITIALIZATION_FAILED;
   }
   return VK_SUCCESS;
}

static void
nvk_stop_shader_trap_handler(struct nvk_shader_trap_ctx *ctx)
{
   if (!ctx->stay_alive)
      return;
   ctx->stay_alive = false;
   if (thrd_join(ctx->thread, NULL) != thrd_success)
      _debug_printf("failed to stop shader trap handler thread\n");
}

static VkResult
nvk_shader_trap_ctx_init(struct nvk_device *dev, struct nvk_shader_trap_ctx *ctx)
{
   memset(ctx, 0, sizeof(*ctx));

   const struct nvk_physical_device *pdev = nvk_device_physical(dev);

   if (!(pdev->debug_flags & NVK_DEBUG_INSTALL_TRAP_HANDLER))
      return VK_SUCCESS;

   ctx->num_warps  = pdev->info.max_warps_per_mp;
   ctx->num_warps *= pdev->info.mp_per_tpc;
   ctx->num_warps *= pdev->info.tpc_count;

   ctx->size  = sizeof(struct nak_trap_data);
   ctx->size += ctx->num_warps * sizeof(struct nak_trap_warp_data);
   ctx->size  = align64(ctx->size, 0x1000);

   const uint64_t align = 0;

   VkResult res;
   res = nvkmd_dev_alloc_mapped_mem(dev->nvkmd, &dev->vk.base,
                                    ctx->size, align,
                                    NVKMD_MEM_GART | NVKMD_MEM_COHERENT,
                                    NVKMD_MEM_MAP_RDWR,
                                    &ctx->mem);
   if (res != VK_SUCCESS)
      return res;

   res = nvkmd_dev_alloc_va(dev->nvkmd, &dev->vk.base,
                            0, 0,
                            ctx->size, align, 0,
                            &ctx->va);
   if (res != VK_SUCCESS)
      return res;

   res = nvkmd_va_bind_mem(ctx->va, &dev->vk.base,
                           0,
                           ctx->mem, 0, ctx->size);
   if (res != VK_SUCCESS)
      return res;

   struct nak_shader_bin *nak = nak_build_trap_handler(&pdev->info, ctx->va->addr, false);
   if (!nak)
      return VK_ERROR_FEATURE_NOT_PRESENT;
   ctx->handler.size = nak->code_size;
   ctx->handler.slm_size = nak->info.slm_size;
   ctx->handler.num_gprs = nak->info.num_gprs;

   res = nvk_heap_upload(dev, &dev->shader_heap,
                         nak->code, ctx->handler.size, 0x100,
                         &ctx->handler.addr);
   nak_shader_bin_destroy(nak);
   if (res != VK_SUCCESS)
      return res;

   ctx->map = ctx->mem->map;
   memset(ctx->map, 0, ctx->size);
   ctx->map->num_warps = ctx->num_warps;

   return nvk_start_shader_trap_handler(ctx);
}

static void
nvk_shader_trap_ctx_finish(struct nvk_device *dev, struct nvk_shader_trap_ctx *ctx)
{
   nvk_stop_shader_trap_handler(ctx);
   if (ctx->handler.addr)
      nvk_heap_free(dev, &dev->shader_heap, ctx->handler.addr, ctx->handler.size);
   if (ctx->va)
      nvkmd_va_free(ctx->va);
   if (ctx->mem)
      nvkmd_mem_unref(ctx->mem);
}

static VkResult
nvk_init_printf(struct nvk_device *dev)
{
   VkResult result;
   struct nvkmd_mem *mem;
   const uint64_t mem_size = NAK_PRINTF_BUFFER_SIZE;

   result = nvkmd_dev_alloc_mapped_mem(dev->nvkmd, &dev->vk.base,
                                       mem_size, 0 /* align_B */,
                                       NVKMD_MEM_GART | NVKMD_MEM_COHERENT,
                                       NVKMD_MEM_MAP_RDWR,
                                       &mem);

   if (result != VK_SUCCESS)
      return result;

   u_printf_init(&dev->printf, mem, mem->map);

   return VK_SUCCESS;
}

static void
nvk_destroy_printf(struct nvk_device *dev) {
   struct nvkmd_mem *mem = dev->printf.bo;
   u_printf_destroy(&dev->printf);
   nvkmd_mem_unref(mem);
}

static VkResult
nvk_device_check_status(struct vk_device *vk_dev)
{
   VkResult status = VK_SUCCESS;
   struct nvk_device *dev = container_of(vk_dev, struct nvk_device, vk);

   if (NAK_CAN_PRINTF)
      status = vk_check_printf_status(&dev->vk, &dev->printf);

   return status;
}

static VkResult
nvk_device_get_timestamp(struct vk_device *vk_dev, uint64_t *timestamp)
{
   struct nvk_device *dev = container_of(vk_dev, struct nvk_device, vk);
   *timestamp = nvkmd_dev_get_gpu_timestamp(dev->nvkmd);
   return VK_SUCCESS;
}

struct dispatch_table_builder {
   struct vk_device_dispatch_table *tables[NVK_DISPATCH_TABLE_COUNT];
   bool used[NVK_DISPATCH_TABLE_COUNT];
   bool initialized[NVK_DISPATCH_TABLE_COUNT];
};

static void
add_entrypoints(struct dispatch_table_builder *b, const struct vk_device_entrypoint_table *entrypoints,
                enum nvk_dispatch_table table)
{
   for (int32_t i = table - 1; i >= NVK_DEVICE_DISPATCH_TABLE; i--) {
      if (i == NVK_DEVICE_DISPATCH_TABLE || b->used[i]) {
         vk_device_dispatch_table_from_entrypoints(b->tables[i], entrypoints, !b->initialized[i]);
         b->initialized[i] = true;
      }
   }

   if (table < NVK_DISPATCH_TABLE_COUNT)
      b->used[table] = true;
}

static void
init_dispatch_tables(struct nvk_device *dev)
{
   struct dispatch_table_builder b = {0};
   b.tables[NVK_DEVICE_DISPATCH_TABLE] = &dev->vk.dispatch_table;

   add_entrypoints(&b, &nvk_device_entrypoints, NVK_DISPATCH_TABLE_COUNT);
   add_entrypoints(&b, &wsi_device_entrypoints, NVK_DISPATCH_TABLE_COUNT);
   add_entrypoints(&b, &vk_common_device_entrypoints, NVK_DISPATCH_TABLE_COUNT);
}

VKAPI_ATTR VkResult VKAPI_CALL
nvk_CreateDevice(VkPhysicalDevice physicalDevice,
                 const VkDeviceCreateInfo *pCreateInfo,
                 const VkAllocationCallbacks *pAllocator,
                 VkDevice *pDevice)
{
   VK_FROM_HANDLE(nvk_physical_device, pdev, physicalDevice);
   const struct nvk_instance *instance = nvk_physical_device_instance(pdev);
   VkResult result = VK_ERROR_OUT_OF_HOST_MEMORY;
   struct nvk_device *dev;

   dev = vk_zalloc2(&pdev->vk.instance->alloc, pAllocator,
                    sizeof(*dev), 8, VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
   if (!dev)
      return vk_error(pdev, VK_ERROR_OUT_OF_HOST_MEMORY);

   result = vk_device_init(&dev->vk, &pdev->vk, NULL, pCreateInfo, pAllocator);
   if (result != VK_SUCCESS)
      goto fail_alloc;

   init_dispatch_tables(dev);

   result = vk_device_init_app_workarounds(&dev->vk, instance->drirc.debug.vk_app_layer);
   if (result != VK_SUCCESS)
      goto fail_init;

   dev->vk.shader_ops = &nvk_device_shader_ops;
   dev->vk.check_status = &nvk_device_check_status;

   uint32_t queue_count = 0;
   for (uint32_t i = 0; i < pCreateInfo->queueCreateInfoCount; i++)
      queue_count += pCreateInfo->pQueueCreateInfos[i].queueCount;

   if (queue_count > 0) {
      result = nvkmd_pdev_create_dev(pdev->nvkmd, &pdev->vk.base, &dev->nvkmd);
      if (result != VK_SUCCESS)
         goto fail_init;

      vk_device_set_drm_fd(&dev->vk, nvkmd_dev_get_drm_fd(dev->nvkmd));
      dev->vk.command_buffer_ops = &nvk_cmd_buffer_ops;

      dev->vk.get_timestamp = nvk_device_get_timestamp;
      dev->vk.copy_sync_payloads = vk_drm_syncobj_copy_payloads;

      result = nvk_upload_queue_init(dev, &dev->upload);
      if (result != VK_SUCCESS)
         goto fail_nvkmd;

      result = nvkmd_dev_alloc_mapped_mem(dev->nvkmd, &pdev->vk.base,
                                          0x1000, 0, NVKMD_MEM_LOCAL,
                                          NVKMD_MEM_MAP_WR, &dev->zero_page);
      if (result != VK_SUCCESS)
         goto fail_upload;

      memset(dev->zero_page->map, 0, 0x1000);
      nvkmd_mem_sync_map_to_gpu(dev->zero_page, 0, 0x1000);
      nvkmd_mem_unmap(dev->zero_page, 0);

      result = nvk_descriptor_table_init(dev, &dev->images,
                                         sizeof(struct nil_descriptor),
                                         1024, 1024 * 1024);
      if (result != VK_SUCCESS)
         goto fail_zero_page;

      /* Reserve the descriptor at offset 0 to be the null descriptor */
      const struct nil_descriptor null_desc =
         nil_null_descriptor(&pdev->info, dev->zero_page->va->addr);

      ASSERTED uint32_t null_image_index;
      result = nvk_descriptor_table_add(dev, &dev->images,
                                        &null_desc, sizeof(null_desc),
                                        &null_image_index);
      assert(result == VK_SUCCESS);
      assert(null_image_index == 0);

      result = nvk_descriptor_table_init(dev, &dev->samplers,
                                         8 * 4 /* tsc entry size */,
                                         4096, 4096);
      if (result != VK_SUCCESS)
         goto fail_images;

      /* On Kepler and earlier, TXF takes a sampler but SPIR-V defines it as
       * not taking one so we need to reserve one at device create time.  If
       * we do so now then it will always have sampler index 0 so we can rely
       * on that in the compiler lowering code (similar to null descriptors).
       */
      if (pdev->info.cls_eng3d < MAXWELL_A) {
         const struct nvk_sampler_header txf_sampler =
            nvk_txf_sampler_header(pdev);

         ASSERTED uint32_t txf_sampler_index;
         result = nvk_descriptor_table_add(dev, &dev->samplers,
                                           &txf_sampler, sizeof(txf_sampler),
                                           &txf_sampler_index);
         assert(result == VK_SUCCESS);
         assert(txf_sampler_index == 0);
      }

      if (dev->vk.enabled_features.descriptorBuffer ||
          nvk_use_edb_buffer_views(pdev)) {
         result = nvk_edb_bview_cache_init(dev, &dev->edb_bview_cache);
         if (result != VK_SUCCESS)
            goto fail_samplers;
      }

      /* If we have a full BAR, go ahead and do shader uploads on the CPU.
       * Otherwise, we fall back to doing shader uploads via the upload queue.
       *
       * Also, the I-cache pre-fetches and NVIDIA has informed us
       * overallocating shaders BOs by 2K is sufficient.
       */
      enum nvkmd_mem_map_flags shader_map_flags = 0;
      if (pdev->info.bar_size_B >= pdev->info.vram_size_B)
         shader_map_flags = NVKMD_MEM_MAP_WR;
      result = nvk_heap_init(dev, &dev->shader_heap,
                             NVKMD_MEM_LOCAL, shader_map_flags,
                             2048 /* overalloc */,
                             pdev->info.cls_eng3d < VOLTA_A);
      if (result != VK_SUCCESS)
         goto fail_edb_bview_cache;

      result = nvk_heap_init(dev, &dev->event_heap,
                             NVKMD_MEM_LOCAL | NVKMD_MEM_COHERENT,
                             NVKMD_MEM_MAP_WR,
                             0 /* overalloc */, false /* contiguous */);
      if (result != VK_SUCCESS)
         goto fail_shader_heap;

      if (pdev->info.cls_eng3d < MAXWELL_B) {
         result = nvk_heap_init(dev, &dev->qmd_heap,
                                NVKMD_MEM_LOCAL, NVKMD_MEM_MAP_WR,
                                0 /* overalloc */, false /* contiguous */);
         if (result != VK_SUCCESS)
            goto fail_event_heap;
      }

      nvk_shader_trap_ctx_init(dev, &dev->trap_ctx);

      if (pdev->info.cls_eng3d >= FERMI_A &&
          pdev->info.cls_eng3d < MAXWELL_A) {
         /* max size is 256k */
         result = nvkmd_dev_alloc_mem(dev->nvkmd, &pdev->vk.base,
                                      256 * 1024, 0, NVKMD_MEM_LOCAL,
                                      &dev->vab_memory);
         if (result != VK_SUCCESS)
            goto fail_vab;
      }

      for (unsigned i = 0; i < pCreateInfo->queueCreateInfoCount; i++) {
         for (unsigned q = 0; q < pCreateInfo->pQueueCreateInfos[i].queueCount; q++) {
            result = nvk_queue_create(dev, &pCreateInfo->pQueueCreateInfos[i], q);
            if (result != VK_SUCCESS)
               goto fail_queues;
         }
      }
   }

   struct vk_pipeline_cache_create_info cache_info = {
      .weak_ref = true,
   };
   dev->vk.mem_cache = vk_pipeline_cache_create(&dev->vk, &cache_info, NULL);
   if (dev->vk.mem_cache == NULL) {
      result = VK_ERROR_OUT_OF_HOST_MEMORY;
      goto fail_queues;
   }

   if (queue_count > 0) {
      result = nvk_device_init_meta(dev);
      if (result != VK_SUCCESS)
         goto fail_mem_cache;
   }

   if (queue_count > 0 && NAK_CAN_PRINTF) {
      result = nvk_init_printf(dev);
      if (result != VK_SUCCESS)
         goto fail_mem_cache;
   }

   *pDevice = nvk_device_to_handle(dev);

   return VK_SUCCESS;

fail_mem_cache:
   vk_pipeline_cache_destroy(dev->vk.mem_cache, NULL);
fail_queues:
   vk_foreach_queue_safe(iter, &dev->vk) {
      struct nvk_queue *queue = container_of(iter, struct nvk_queue, vk);
      nvk_queue_destroy(dev, queue);
   }
   if (dev->vab_memory)
      nvkmd_mem_unref(dev->vab_memory);
fail_vab:
   nvk_shader_trap_ctx_finish(dev, &dev->trap_ctx);
   if (pdev->info.cls_eng3d < MAXWELL_B)
      nvk_heap_finish(dev, &dev->qmd_heap);
fail_event_heap:
   nvk_heap_finish(dev, &dev->event_heap);
fail_shader_heap:
   nvk_heap_finish(dev, &dev->shader_heap);
fail_edb_bview_cache:
   nvk_edb_bview_cache_finish(dev, &dev->edb_bview_cache);
fail_samplers:
   nvk_descriptor_table_finish(dev, &dev->samplers);
fail_images:
   nvk_descriptor_table_finish(dev, &dev->images);
fail_zero_page:
   nvkmd_mem_unref(dev->zero_page);
fail_upload:
   nvk_upload_queue_finish(dev, &dev->upload);
fail_nvkmd:
   nvkmd_dev_destroy(dev->nvkmd);
fail_init:
   vk_device_finish(&dev->vk);
fail_alloc:
   vk_free(&dev->vk.alloc, dev);
   return result;
}

VKAPI_ATTR void VKAPI_CALL
nvk_DestroyDevice(VkDevice _device, const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(nvk_device, dev, _device);

   if (!dev)
      return;

   const struct nvk_physical_device *pdev = nvk_device_physical(dev);

   /* finish early so we receive output in case of a crash */
   if (dev->nvkmd)
      nvk_shader_trap_ctx_finish(dev, &dev->trap_ctx);

   if (dev->nvkmd && NAK_CAN_PRINTF)
      nvk_destroy_printf(dev);

   if (dev->copy_queries)
      vk_shader_destroy(&dev->vk, &dev->copy_queries->vk, &dev->vk.alloc);

   if (dev->copy_indirect)
      vk_shader_destroy(&dev->vk, &dev->copy_indirect->vk, &dev->vk.alloc);

   if (dev->clear_r32g32b32)
      vk_shader_destroy(&dev->vk, &dev->clear_r32g32b32->vk, &dev->vk.alloc);

   if (dev->nvkmd)
      nvk_device_finish_meta(dev);

   vk_pipeline_cache_destroy(dev->vk.mem_cache, NULL);

   vk_foreach_queue_safe(iter, &dev->vk) {
      struct nvk_queue *queue = container_of(iter, struct nvk_queue, vk);
      nvk_queue_destroy(dev, queue);
   }

   if (dev->vab_memory)
      nvkmd_mem_unref(dev->vab_memory);

   if (dev->nvkmd) {
      /* Idle the upload queue before we tear down heaps */
      nvk_upload_queue_sync(dev, &dev->upload);

      if (pdev->info.cls_eng3d < MAXWELL_B)
         nvk_heap_finish(dev, &dev->qmd_heap);
      nvk_heap_finish(dev, &dev->event_heap);
      nvk_heap_finish(dev, &dev->shader_heap);
      nvk_edb_bview_cache_finish(dev, &dev->edb_bview_cache);
      nvk_descriptor_table_finish(dev, &dev->samplers);
      nvk_descriptor_table_finish(dev, &dev->images);
      nvkmd_mem_unref(dev->zero_page);
      nvk_upload_queue_finish(dev, &dev->upload);
      nvkmd_dev_destroy(dev->nvkmd);
   }

   vk_device_finish(&dev->vk);
   vk_free(&dev->vk.alloc, dev);
}
