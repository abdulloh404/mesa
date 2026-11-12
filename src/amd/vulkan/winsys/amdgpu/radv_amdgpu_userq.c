/*
 * Copyright © 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "radv_amdgpu_userq.h"
#include "util/log.h"
#include "ac_linux_drm.h"
#include "radv_amdgpu_bo.h"
#include "radv_amdgpu_cs.h"
#include "sid.h"

static bool
radv_amdgpu_userq_ring_init(struct radv_amdgpu_winsys *ws, struct radv_amdgpu_userq *userq)
{
   VkResult result;

   /* Allocate ring and user fence in one buffer. */
   uint32_t gtt_bo_size = AC_USERQ_RING_SIZE + ws->info.gart_page_size;
   result = ws->base.buffer_create(&ws->base, gtt_bo_size, 256, RADEON_DOMAIN_GTT,
                                   RADEON_FLAG_GL2_BYPASS | RADEON_FLAG_NO_INTERPROCESS_SHARING,
                                   RADV_BO_PRIORITY_SCRATCH, 0, &userq->gtt_bo);
   if (result != VK_SUCCESS)
      return false;

   userq->base.gtt_bo_map = ws->base.buffer_map(&ws->base, userq->gtt_bo, false, NULL);
   if (!userq->base.gtt_bo_map)
      return false;

   result = ws->base.buffer_create(&ws->base, ws->info.gart_page_size, 256, RADEON_DOMAIN_GTT,
                                   RADEON_FLAG_GL2_BYPASS | RADEON_FLAG_NO_INTERPROCESS_SHARING,
                                   RADV_BO_PRIORITY_SCRATCH, 0, &userq->wptr_bo);
   if (result != VK_SUCCESS)
      return false;

   userq->base.wptr_bo_map = ws->base.buffer_map(&ws->base, userq->wptr_bo, false, NULL);
   if (!userq->base.wptr_bo_map)
      return false;

   /* Allocate memory for rptr. */
   result = ws->base.buffer_create(&ws->base, ws->info.gart_page_size, 256, RADEON_DOMAIN_VRAM,
                                   RADEON_FLAG_GL2_BYPASS | RADEON_FLAG_NO_INTERPROCESS_SHARING,
                                   RADV_BO_PRIORITY_SCRATCH, 0, &userq->vram_bo);
   if (result != VK_SUCCESS)
      return false;

   ac_userq_ring_init(&userq->base, userq->gtt_bo->va, userq->vram_bo->va);
   return true;
}

static void
radv_amdgpu_userq_destroy_buffer(struct radv_amdgpu_winsys *ws, struct radeon_winsys_bo *bo)
{
   if (bo)
      ws->base.buffer_destroy(&ws->base, bo);
}

void
radv_amdgpu_userq_deinit(struct radeon_winsys *_ws, struct radv_amdgpu_userq *userq)
{
   struct radv_amdgpu_winsys *ws = radv_amdgpu_winsys(_ws);

   if (userq->base.userq_handle)
      ac_drm_free_userqueue(ws->dev, userq->base.userq_handle);

   simple_mtx_destroy(&userq->base.lock);

   if (userq->job_timeline_syncobj)
      ac_drm_cs_destroy_syncobj(ws->dev, userq->job_timeline_syncobj);

   radv_amdgpu_userq_destroy_buffer(ws, userq->gtt_bo);
   radv_amdgpu_userq_destroy_buffer(ws, userq->wptr_bo);
   radv_amdgpu_userq_destroy_buffer(ws, userq->vram_bo);
   radv_amdgpu_userq_destroy_buffer(ws, userq->doorbell_bo);

   switch (userq->base.ip_type) {
   case AMD_IP_GFX:
      radv_amdgpu_userq_destroy_buffer(ws, userq->gfx_data.csa_bo);
      radv_amdgpu_userq_destroy_buffer(ws, userq->gfx_data.shadow_bo);
      break;
   case AMD_IP_COMPUTE:
      radv_amdgpu_userq_destroy_buffer(ws, userq->compute_data.eop_bo);
      break;
   case AMD_IP_SDMA:
      radv_amdgpu_userq_destroy_buffer(ws, userq->sdma_data.csa_bo);
      break;
   default:
      fprintf(stderr, "amdgpu: userq unsupported for ip = %d\n", userq->base.ip_type);
   }

   userq->gtt_bo = NULL;
   userq->base.userq_handle = 0;
}

static uint32_t
amdgpu_to_userq_priority(uint32_t amdgpu_priority)
{
   switch (amdgpu_priority) {
   case AMDGPU_CTX_PRIORITY_UNSET:
   case AMDGPU_CTX_PRIORITY_NORMAL:
      return AMDGPU_USERQ_CREATE_FLAGS_QUEUE_PRIORITY_NORMAL_LOW;
   case AMDGPU_CTX_PRIORITY_VERY_HIGH:
      return AMDGPU_USERQ_CREATE_FLAGS_QUEUE_PRIORITY_HIGH;
   case AMDGPU_CTX_PRIORITY_HIGH:
      return AMDGPU_USERQ_CREATE_FLAGS_QUEUE_PRIORITY_NORMAL_HIGH;
   case AMDGPU_CTX_PRIORITY_LOW:
   case AMDGPU_CTX_PRIORITY_VERY_LOW:
      return AMDGPU_USERQ_CREATE_FLAGS_QUEUE_PRIORITY_LOW;
   default:
      UNREACHABLE("Invalid context priority");
   }
}

bool
radv_amdgpu_userq_init(struct radeon_winsys *_ws, struct radv_amdgpu_userq *userq, enum amd_ip_type ip_type,
                       uint32_t amdgpu_priority, int queue_index)
{
   struct radv_amdgpu_winsys *ws = radv_amdgpu_winsys(_ws);

   /* In case of prime blit path, sdma userqueue is used privately. In code flow path
    * radv_wsi_get_prime_blit_queue() -> radv_queue_init() ... radv_amdgpu_userq_init()
    * re-initializing the userqueue has to be skipped.
    */
   if (userq->gtt_bo)
      return true;

   simple_mtx_init(&userq->base.lock, mtx_plain);

   int r = -1;
   uint32_t hw_ip_type;
   /* The VA page table for ring, rtr, wptr buffer should be ready before job submission so that
    * the packets submitted can be read by gpu.
    */
   struct drm_amdgpu_userq_mqd_gfx11 gfx_mqd;
   struct drm_amdgpu_userq_mqd_compute_gfx11 compute_mqd;
   struct drm_amdgpu_userq_mqd_sdma_gfx11 sdma_mqd;
   void *mqd;
   uint32_t userq_handle = 0;

   assert(ws->info.has_timeline_syncobj);

   userq->base.ip_type = ip_type;
   userq->queue_index = queue_index;
   if (ac_drm_cs_create_syncobj2(ws->dev, 0, &userq->job_timeline_syncobj))
      goto fail;
   if (!radv_amdgpu_userq_ring_init(ws, userq))
      goto fail;

   VkResult result;
   switch (userq->base.ip_type) {
   case AMD_IP_GFX:
      hw_ip_type = AMDGPU_HW_IP_GFX;
      result = ws->base.buffer_create(&ws->base, ws->info.fw_based_mcbp.csa_size, ws->info.fw_based_mcbp.csa_alignment,
                                      RADEON_DOMAIN_VRAM, RADEON_FLAG_NO_INTERPROCESS_SHARING, RADV_BO_PRIORITY_SCRATCH,
                                      0, &userq->gfx_data.csa_bo);
      if (result != VK_SUCCESS)
         goto fail;

      result = ws->base.buffer_create(
         &ws->base, ws->info.fw_based_mcbp.shadow_size, ws->info.fw_based_mcbp.shadow_alignment, RADEON_DOMAIN_VRAM,
         RADEON_FLAG_NO_INTERPROCESS_SHARING, RADV_BO_PRIORITY_SCRATCH, 0, &userq->gfx_data.shadow_bo);
      if (result != VK_SUCCESS)
         goto fail;

      gfx_mqd.shadow_va = userq->gfx_data.shadow_bo->va;
      gfx_mqd.csa_va = userq->gfx_data.csa_bo->va;
      mqd = &gfx_mqd;
      strcpy(userq->name, "gfx");
      break;
   case AMD_IP_COMPUTE:
      hw_ip_type = AMDGPU_HW_IP_COMPUTE;
      result = ws->base.buffer_create(&ws->base, ws->info.fw_based_mcbp.eop_size, ws->info.fw_based_mcbp.eop_alignment,
                                      RADEON_DOMAIN_VRAM, RADEON_FLAG_NO_INTERPROCESS_SHARING, RADV_BO_PRIORITY_SCRATCH,
                                      0, &userq->compute_data.eop_bo);
      if (result != VK_SUCCESS)
         goto fail;

      compute_mqd.eop_va = userq->compute_data.eop_bo->va;
      mqd = &compute_mqd;
      strcpy(userq->name, "comp");
      break;
   case AMD_IP_SDMA:
      hw_ip_type = AMDGPU_HW_IP_DMA;
      result = ws->base.buffer_create(
         &ws->base, ws->info.fw_based_mcbp.sdma_csa_size, ws->info.fw_based_mcbp.sdma_csa_alignment, RADEON_DOMAIN_VRAM,
         RADEON_FLAG_NO_INTERPROCESS_SHARING, RADV_BO_PRIORITY_SCRATCH, 0, &userq->sdma_data.csa_bo);
      if (result != VK_SUCCESS)
         goto fail;

      sdma_mqd.csa_va = userq->sdma_data.csa_bo->va;
      userq->base.sdma_csa_va = sdma_mqd.csa_va;
      mqd = &sdma_mqd;
      strcpy(userq->name, "sdma");
      break;
   default:
      fprintf(stderr, "amdgpu: userq unsupported for ip = %d\n", userq->base.ip_type);
      strcpy(userq->name, "na");
      goto fail;
   }

   result = ws->base.buffer_create(&ws->base, ws->info.gart_page_size, 256, RADEON_DOMAIN_DOORBELL,
                                   RADEON_FLAG_GL2_BYPASS | RADEON_FLAG_NO_INTERPROCESS_SHARING,
                                   RADV_BO_PRIORITY_SCRATCH, 0, &userq->doorbell_bo);
   if (result != VK_SUCCESS)
      goto fail;

   userq->base.doorbell_bo_map = ws->base.buffer_map(&ws->base, userq->doorbell_bo, false, NULL);
   if (!userq->base.doorbell_bo_map)
      goto fail;

   uint64_t vm_timeline_point = p_atomic_read(&ws->vm_timeline_seq_num);
   r = ac_drm_cs_syncobj_timeline_wait(ws->dev, &ws->vm_timeline_syncobj, &vm_timeline_point, 1, INT64_MAX,
                                       DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL | DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT, NULL);
   if (r) {
      fprintf(stderr, "amdgpu: failed to wait on vm timeline syncobj\n");
      goto fail;
   }

   uint64_t ring_va = userq->gtt_bo->va;
   userq->base.priority = amdgpu_to_userq_priority(amdgpu_priority);
   struct radv_amdgpu_winsys_bo *doorbell_bo = radv_amdgpu_winsys_bo(userq->doorbell_bo);

   switch (userq->base.ip_type) {
   case AMD_IP_GFX:
      userq->base.doorbell_index = AC_USERQ_DOORBELL_INDEX_GFX;
      break;
   case AMD_IP_COMPUTE:
   default:
      userq->base.doorbell_index = AC_USERQ_DOORBELL_INDEX_COMPUTE;
      break;
   case AMD_IP_SDMA:
      userq->base.doorbell_index = AC_USERQ_DOORBELL_INDEX_SDMA;
      break;
   }

   while (1) {
      r = ac_drm_create_userqueue(ws->dev, hw_ip_type, doorbell_bo->bo_handle, userq->base.doorbell_index, ring_va,
                                  AC_USERQ_RING_SIZE, userq->wptr_bo->va, userq->base.rptr_va, mqd,
                                  userq->base.priority, &userq_handle);
      if (r == -EACCES && userq->base.priority == AMDGPU_USERQ_CREATE_FLAGS_QUEUE_PRIORITY_HIGH) {
         /* Try again with a lower priority. */
         userq->base.priority = AMDGPU_USERQ_CREATE_FLAGS_QUEUE_PRIORITY_NORMAL_HIGH;
         continue;
      }
      break;
   }

   if (r) {
      fprintf(stderr, "amdgpu: failed to create userq\n");
      goto fail;
   }

   p_atomic_set(&userq->base.userq_handle, userq_handle);
   return true;
fail:
   radv_amdgpu_userq_deinit(_ws, userq);
   return false;
}
