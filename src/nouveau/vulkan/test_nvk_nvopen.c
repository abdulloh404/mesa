/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */

#include "nvkmd/nvkmd.h"
#include "nvkmd/nvopen/nvkmd_nvopen.h"
#include "nv_push.h"
#include "nv_push_cl90b5.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <xf86drm.h>

#define MESON_TEST_SKIP 77

static struct nvkmd_pdev *
probe_nvopen_pdev(void)
{
   drmDevicePtr devices[16];
   int count = drmGetDevices2(0, devices, ARRAY_SIZE(devices));
   if (count <= 0)
      return NULL;

   struct nvkmd_pdev *found = NULL;
   for (int i = 0; i < count && !found; i++) {
      struct nvkmd_pdev *pdev = NULL;
      if (nvkmd_try_create_pdev_for_drm(devices[i], NULL, 0, &pdev) == VK_SUCCESS) {
         if (pdev->ops == &nvkmd_nvopen_pdev_ops)
            found = pdev;
         else
            nvkmd_pdev_destroy(pdev);
      }
   }

   drmFreeDevices(devices, count);
   return found;
}

int
main(int argc, char **argv)
{
   struct nvkmd_pdev *pdev = probe_nvopen_pdev();
   if (!pdev) {
      fprintf(stderr, "No nvidia-open / GSP device available; skipping.\n");
      return MESON_TEST_SKIP;
   }

   assert(pdev->dev_info.sm >= 75);
   assert(pdev->dev_info.cls_eng3d != 0);
   assert(pdev->dev_info.cls_compute != 0);
   assert(pdev->dev_info.cls_copy != 0);
   assert(pdev->dev_info.cls_gpfifo != 0);
   assert(pdev->dev_info.vram_size_B > 0);
   assert(nvkmd_pdev_get_vram_used(pdev) > 0);

   struct nvkmd_dev *dev = NULL;
   assert(nvkmd_pdev_create_dev(pdev, NULL, &dev) == VK_SUCCESS);
   assert(nvkmd_dev_get_drm_fd(dev) >= 0);

   uint64_t ts0 = nvkmd_dev_get_gpu_timestamp(dev);
   uint64_t ts1 = nvkmd_dev_get_gpu_timestamp(dev);
   assert(ts0 > 0 && ts1 >= ts0);

   /* 1. Coherent GART + 2 MiB VRAM allocations, client map, and overmap */
   struct nvkmd_mem *src_mem = NULL;
   assert(nvkmd_dev_alloc_mapped_mem(dev, NULL, 65536, 65536,
                                     NVKMD_MEM_GART | NVKMD_MEM_COHERENT,
                                     NVKMD_MEM_MAP_RDWR, &src_mem) == VK_SUCCESS);
   uint32_t *src_cpu = src_mem->map;
   for (uint32_t i = 0; i < 16384; i++)
      src_cpu[i] = 0xa5000000u ^ (i * 17u + 3u);

   struct nvkmd_mem *vram_huge = NULL;
   assert(nvkmd_dev_alloc_mem(dev, NULL, 2u << 20, 2u << 20,
                              NVKMD_MEM_VRAM | NVKMD_MEM_CAN_MAP,
                              &vram_huge) == VK_SUCCESS);
   void *cmap = NULL;
   assert(nvkmd_mem_map(vram_huge, NULL,
                        NVKMD_MEM_MAP_RDWR | NVKMD_MEM_MAP_CLIENT,
                        NULL, &cmap) == VK_SUCCESS);
   assert(nvkmd_mem_overmap(vram_huge, NULL, NVKMD_MEM_MAP_CLIENT) == VK_SUCCESS);
   void *fixed_map = NULL;
   assert(nvkmd_mem_map(vram_huge, NULL,
                        NVKMD_MEM_MAP_RDWR | NVKMD_MEM_MAP_CLIENT | NVKMD_MEM_MAP_FIXED,
                        cmap, &fixed_map) == VK_SUCCESS);
   assert(fixed_map == cmap);
   nvkmd_mem_unmap(vram_huge, NVKMD_MEM_MAP_CLIENT);

   /* 2. DMA-BUF export and import roundtrip */
   struct nvkmd_mem *shared_mem = NULL;
   assert(nvkmd_dev_alloc_mapped_mem(dev, NULL, 65536, 65536,
                                     NVKMD_MEM_LOCAL | NVKMD_MEM_SHARED,
                                     NVKMD_MEM_MAP_RDWR, &shared_mem) == VK_SUCCESS);
   ((uint32_t *)shared_mem->map)[0] = 0xdeadbeefu;
   ((uint32_t *)shared_mem->map)[1023] = 0x12345678u;

   int dmabuf_fd = -1;
   assert(nvkmd_mem_export_dma_buf(shared_mem, NULL, &dmabuf_fd) == VK_SUCCESS);
   assert(dmabuf_fd >= 0);

   struct nvkmd_mem *imported_mem = NULL;
   assert(nvkmd_dev_import_dma_buf(dev, NULL, dmabuf_fd, 0, &imported_mem) == VK_SUCCESS);
   close(dmabuf_fd);

   void *imp_map = NULL;
   assert(nvkmd_mem_map(imported_mem, NULL, NVKMD_MEM_MAP_RD, NULL, &imp_map) == VK_SUCCESS);
   assert(((uint32_t *)imp_map)[0] == 0xdeadbeefu);
   assert(((uint32_t *)imp_map)[1023] == 0x12345678u);
   nvkmd_mem_unmap(imported_mem, 0);
   nvkmd_mem_unref(imported_mem);
   nvkmd_mem_unref(shared_mem);

   /* 3. Fixed replay VA, sparse VA bind_ctx, and hardware NV90B5 DMA copy */
   struct nvkmd_va *replay_va = NULL;
   const uint64_t fixed_replay_addr = NVKMD_NVOPEN_REPLAY_HEAP_START + (16ull << 20);
   assert(nvkmd_dev_alloc_va(dev, NULL,
                             NVKMD_VA_REPLAY | NVKMD_VA_ALLOC_FIXED, 0,
                             65536, 65536, fixed_replay_addr,
                             &replay_va) == VK_SUCCESS);
   assert(replay_va->addr == fixed_replay_addr);
   nvkmd_va_free(replay_va);

   struct nvkmd_va *sparse_va = NULL;
   assert(nvkmd_dev_alloc_va(dev, NULL, NVKMD_VA_SPARSE, 0,
                             131072, 65536, 0, &sparse_va) == VK_SUCCESS);

   struct nvkmd_mem *dst_mem = NULL;
   assert(nvkmd_dev_alloc_mapped_mem(dev, NULL, 65536, 65536,
                                     NVKMD_MEM_GART | NVKMD_MEM_COHERENT,
                                     NVKMD_MEM_MAP_RDWR, &dst_mem) == VK_SUCCESS);
   memset(dst_mem->map, 0, 65536);

   struct nvkmd_ctx *bind_ctx = NULL;
   struct nvkmd_ctx *copy_ctx = NULL;
   assert(nvkmd_dev_create_ctx(dev, NULL, NVKMD_ENGINE_BIND, &bind_ctx) == VK_SUCCESS);
   assert(nvkmd_dev_create_ctx(dev, NULL, NVKMD_ENGINE_COPY, &copy_ctx) == VK_SUCCESS);

   /* Bind vram_huge[0..64K) into sparse_va[64K..128K) via bind_ctx */
   struct nvkmd_ctx_bind b_op = {
      .op = NVKMD_BIND_OP_BIND,
      .va = sparse_va,
      .va_offset_B = 65536,
      .mem = vram_huge,
      .mem_offset_B = 0,
      .range_B = 65536,
   };
   assert(nvkmd_ctx_bind(bind_ctx, NULL, 1, &b_op) == VK_SUCCESS);
   assert(nvkmd_ctx_flush(bind_ctx, NULL) == VK_SUCCESS);

   /* Build pushbuffer: copy src_mem -> sparse_va+64K -> dst_mem */
   struct nvkmd_mem *pb_mem = NULL;
   assert(nvkmd_dev_alloc_mapped_mem(dev, NULL, 4096, 4096,
                                     NVKMD_MEM_GART | NVKMD_MEM_COHERENT,
                                     NVKMD_MEM_MAP_RDWR, &pb_mem) == VK_SUCCESS);

   struct nv_push push;
   nv_push_init(&push, pb_mem->map, 256, BITFIELD_BIT(SUBC_NV90B5));
   struct nv_push *p = &push;

   const uint64_t mid_va = sparse_va->addr + 65536;

   P_MTHD(p, NV90B5, OFFSET_IN_UPPER);
   P_NV90B5_OFFSET_IN_UPPER(p, src_mem->va->addr >> 32);
   P_NV90B5_OFFSET_IN_LOWER(p, src_mem->va->addr & 0xffffffffu);
   P_NV90B5_OFFSET_OUT_UPPER(p, mid_va >> 32);
   P_NV90B5_OFFSET_OUT_LOWER(p, mid_va & 0xffffffffu);
   P_MTHD(p, NV90B5, LINE_LENGTH_IN);
   P_NV90B5_LINE_LENGTH_IN(p, 65536);
   P_NV90B5_LINE_COUNT(p, 1);
   P_IMMD(p, NV90B5, LAUNCH_DMA, {
      .data_transfer_type = DATA_TRANSFER_TYPE_NON_PIPELINED,
      .multi_line_enable = MULTI_LINE_ENABLE_TRUE,
      .flush_enable = FLUSH_ENABLE_TRUE,
      .src_memory_layout = SRC_MEMORY_LAYOUT_PITCH,
      .dst_memory_layout = DST_MEMORY_LAYOUT_PITCH,
   });

   P_MTHD(p, NV90B5, OFFSET_IN_UPPER);
   P_NV90B5_OFFSET_IN_UPPER(p, mid_va >> 32);
   P_NV90B5_OFFSET_IN_LOWER(p, mid_va & 0xffffffffu);
   P_NV90B5_OFFSET_OUT_UPPER(p, dst_mem->va->addr >> 32);
   P_NV90B5_OFFSET_OUT_LOWER(p, dst_mem->va->addr & 0xffffffffu);
   P_MTHD(p, NV90B5, LINE_LENGTH_IN);
   P_NV90B5_LINE_LENGTH_IN(p, 65536);
   P_NV90B5_LINE_COUNT(p, 1);
   P_IMMD(p, NV90B5, LAUNCH_DMA, {
      .data_transfer_type = DATA_TRANSFER_TYPE_NON_PIPELINED,
      .multi_line_enable = MULTI_LINE_ENABLE_TRUE,
      .flush_enable = FLUSH_ENABLE_TRUE,
      .src_memory_layout = SRC_MEMORY_LAYOUT_PITCH,
      .dst_memory_layout = DST_MEMORY_LAYOUT_PITCH,
   });

   struct nvkmd_ctx_exec exec = {
      .addr = pb_mem->va->addr,
      .size_B = nv_push_dw_count(&push) * 4u,
   };
   assert(nvkmd_ctx_exec(copy_ctx, NULL, 1, &exec) == VK_SUCCESS);
   assert(nvkmd_ctx_sync(copy_ctx, NULL) == VK_SUCCESS);

   const uint32_t *dst_cpu = dst_mem->map;
   for (uint32_t i = 0; i < 16384; i++)
      assert(dst_cpu[i] == (0xa5000000u ^ (i * 17u + 3u)));

   nvkmd_ctx_destroy(copy_ctx);
   nvkmd_ctx_destroy(bind_ctx);
   nvkmd_mem_unref(pb_mem);
   nvkmd_mem_unref(dst_mem);
   nvkmd_va_free(sparse_va);
   nvkmd_mem_unref(vram_huge);
   nvkmd_mem_unref(src_mem);
   nvkmd_dev_destroy(dev);
   nvkmd_pdev_destroy(pdev);

   return 0;
}
