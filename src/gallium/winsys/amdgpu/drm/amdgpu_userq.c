/*
 * Copyright © 2024 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "amdgpu_bo.h"
#include "amdgpu_cs.h"
#include "ac_linux_drm.h"
#include "ac_pm4.h"
#include "sid.h"
#include "util/log.h"

static void
update_vm_timeline_point_to_wait(uint64_t *vm_timeline_point_to_wait, struct pb_buffer_lean *_buf)
{
   struct amdgpu_winsys_bo *bo = amdgpu_winsys_bo(_buf);
   struct amdgpu_bo_real *bo_real;

   if (bo->type == AMDGPU_BO_SLAB_ENTRY)
      bo_real = get_slab_entry_real_bo(bo);
   else
      bo_real = get_real_bo(bo);

   if (bo_real->vm_timeline_point > *vm_timeline_point_to_wait)
      *vm_timeline_point_to_wait = bo_real->vm_timeline_point;
}

static bool
amdgpu_userq_ring_init(struct amdgpu_winsys *aws, struct amdgpu_userq *userq,
                       uint64_t *vm_timeline_point_to_wait)
{
   /* Allocate ring and user fence in one buffer. Also allocate for wait packet debug count
    * variable. */
   uint32_t gtt_bo_size = AC_USERQ_RING_SIZE + aws->info.gart_page_size;
   userq->gtt_bo = amdgpu_bo_create(aws, gtt_bo_size, 256, RADEON_DOMAIN_GTT,
                                    RADEON_FLAG_GL2_BYPASS | RADEON_FLAG_NO_INTERPROCESS_SHARING);
   if (!userq->gtt_bo)
      return false;

   userq->base.gtt_bo_map = amdgpu_bo_map(&aws->dummy_sws.base, userq->gtt_bo, NULL,
                                          PIPE_MAP_READ | PIPE_MAP_WRITE | PIPE_MAP_UNSYNCHRONIZED);
   if (!userq->base.gtt_bo_map)
      return false;

   userq->wptr_bo = amdgpu_bo_create(aws, aws->info.gart_page_size, 256, RADEON_DOMAIN_GTT,
                                     RADEON_FLAG_GL2_BYPASS | RADEON_FLAG_NO_SUBALLOC |
                                        RADEON_FLAG_NO_INTERPROCESS_SHARING);
   if (!userq->wptr_bo)
      return false;

   userq->base.wptr_bo_map = amdgpu_bo_map(&aws->dummy_sws.base, userq->wptr_bo, NULL,
                                           PIPE_MAP_READ | PIPE_MAP_WRITE |
                                           PIPE_MAP_UNSYNCHRONIZED);
   if (!userq->base.wptr_bo_map)
      return false;

   /* Allocate memory for rptr. */
   userq->vram_bo = amdgpu_bo_create(aws, aws->info.gart_page_size, 256, RADEON_DOMAIN_VRAM,
                                        RADEON_FLAG_GL2_BYPASS |
                                        RADEON_FLAG_NO_SUBALLOC |
                                        RADEON_FLAG_NO_INTERPROCESS_SHARING);
   if (!userq->vram_bo)
      return false;

   update_vm_timeline_point_to_wait(vm_timeline_point_to_wait, userq->vram_bo);
   ac_userq_ring_init(&userq->base, amdgpu_bo_get_va(userq->gtt_bo),
                      amdgpu_bo_get_va(userq->vram_bo));

   return true;
}

static void *
userq_log_thread(void *data)
{
   struct amdgpu_winsys *aws = data;
   struct amdgpu_userq *userq;

   while (aws->userq_log) {
      os_time_sleep(1000 * 700);
      for (unsigned i = 0; i < AMDGPU_MAX_QUEUES; i++) {
         userq = &aws->queues[i].userq;
         if (userq->base.userq_handle) {
            uint64_t last_submitted_job;
            uint64_t last_completed_job;
            uint64_t last_write_data_pkt_dbg_count;

            if (userq->follower) {
               last_submitted_job = *userq->follower->base.wptr_bo_map;
               last_completed_job = *userq->follower->base.user_fence_ptr;
               last_write_data_pkt_dbg_count = *userq->follower->base.write_data_pkt_dbg_count_ptr;

               if (userq->follower->base.last_submitted_job != last_submitted_job ||
                   userq->follower->base.last_completed_job != last_completed_job ||
                   userq->follower->base.last_write_data_pkt_dbg_count !=
                   last_write_data_pkt_dbg_count) {
                  mesa_logi("amdgpu: uq_log: %s:  submitted_job=%llx  completed_job=%llx"
                           " write_data_pkt_dbg_count=%llx\n",
                            "comp_f", (long long)last_submitted_job, (long long)last_completed_job,
                            (long long)last_write_data_pkt_dbg_count);
                  userq->follower->base.last_submitted_job = last_submitted_job;
                  userq->follower->base.last_completed_job = last_completed_job;
                  userq->follower->base.last_write_data_pkt_dbg_count =
                     last_write_data_pkt_dbg_count;
               }
            }

            last_submitted_job = *userq->base.wptr_bo_map;
            last_completed_job =
               ac_userq_dw_to_native_unit(&userq->base, *userq->base.user_fence_ptr);
            last_write_data_pkt_dbg_count = *userq->base.write_data_pkt_dbg_count_ptr;

            if (userq->base.last_submitted_job != last_submitted_job ||
                userq->base.last_completed_job != last_completed_job ||
                userq->base.last_write_data_pkt_dbg_count != last_write_data_pkt_dbg_count) {
               mesa_logi("amdgpu: uq_log: %s:  submitted_job=%llx  completed_job=%llx"
                         " write_data_pkt_dbg_count=%llx\n", amdgpu_userq_str[i],
                         (long long)last_submitted_job, (long long)last_completed_job,
                         (long long)last_write_data_pkt_dbg_count);
               userq->base.last_submitted_job = last_submitted_job;
               userq->base.last_completed_job = last_completed_job;
               userq->base.last_write_data_pkt_dbg_count = last_write_data_pkt_dbg_count;
            }
         }
      }
   }

   return NULL;
}

void
amdgpu_userq_start_log_thread(struct amdgpu_winsys *aws)
{
   pthread_create(&aws->userq_log_thread, NULL, userq_log_thread, aws);
}

void
amdgpu_userq_deinit(struct amdgpu_winsys *aws, struct amdgpu_userq *userq)
{
   if (userq->base.userq_handle)
      ac_drm_free_userqueue(aws->dev, userq->base.userq_handle);

   radeon_bo_reference(&aws->dummy_sws.base, &userq->gtt_bo, NULL);
   radeon_bo_reference(&aws->dummy_sws.base, &userq->wptr_bo, NULL);
   radeon_bo_reference(&aws->dummy_sws.base, &userq->vram_bo, NULL);
   radeon_bo_reference(&aws->dummy_sws.base, &userq->doorbell_bo, NULL);

   switch (userq->base.ip_type) {
   case AMD_IP_GFX:
      radeon_bo_reference(&aws->dummy_sws.base, &userq->gfx_data.csa_bo, NULL);
      radeon_bo_reference(&aws->dummy_sws.base, &userq->gfx_data.shadow_bo, NULL);
      radeon_bo_reference(&aws->dummy_sws.base, &userq->cs_preamble_ib_bo, NULL);
      radeon_bo_reference(&aws->dummy_sws.base, &userq->f32_shadowing_ib_bo, NULL);
      break;
   case AMD_IP_COMPUTE:
      radeon_bo_reference(&aws->dummy_sws.base, &userq->compute_data.eop_bo, NULL);
      break;
   case AMD_IP_SDMA:
      radeon_bo_reference(&aws->dummy_sws.base, &userq->sdma_data.csa_bo, NULL);
      break;
   default:
      mesa_loge("amdgpu: userq unsupported for ip = %d\n", userq->base.ip_type);
   }
}

bool
amdgpu_userq_init(struct amdgpu_winsys *aws, struct amdgpu_userq *userq, enum amd_ip_type ip_type,
                  unsigned priority)
{
   int r = -1;
   uint32_t hw_ip_type;
   /* The VA page table for ring, rtr, wptr buffer should be ready before job submission so that
    * the packets submitted can be read by gpu.
    */
   uint64_t vm_timeline_point_to_wait = 0;
   struct drm_amdgpu_userq_mqd_gfx11 gfx_mqd;
   struct drm_amdgpu_userq_mqd_compute_gfx11 compute_mqd;
   struct drm_amdgpu_userq_mqd_sdma_gfx11 sdma_mqd;
   void *mqd;

   simple_mtx_lock(&userq->base.lock);

   if (userq->gtt_bo) {
      simple_mtx_unlock(&userq->base.lock);
      return true;
   }

   userq->base.ip_type = ip_type;
   if (!amdgpu_userq_ring_init(aws, userq, &vm_timeline_point_to_wait))
      goto fail;

   switch (userq->base.ip_type) {
   case AMD_IP_GFX:
      hw_ip_type = AMDGPU_HW_IP_GFX;
      userq->gfx_data.csa_bo = amdgpu_bo_create(aws, aws->info.fw_based_mcbp.csa_size,
                                                aws->info.fw_based_mcbp.csa_alignment,
                                                RADEON_DOMAIN_VRAM,
                                                RADEON_FLAG_NO_INTERPROCESS_SHARING);
      if (!userq->gfx_data.csa_bo)
         goto fail;

      userq->gfx_data.shadow_bo = amdgpu_bo_create(aws, aws->info.fw_based_mcbp.shadow_size,
                                                   aws->info.fw_based_mcbp.shadow_alignment,
                                                   RADEON_DOMAIN_VRAM,
                                                   RADEON_FLAG_NO_INTERPROCESS_SHARING);
      if (!userq->gfx_data.shadow_bo)
         goto fail;

      gfx_mqd.shadow_va = amdgpu_bo_get_va(userq->gfx_data.shadow_bo);
      gfx_mqd.csa_va = amdgpu_bo_get_va(userq->gfx_data.csa_bo);
      mqd = &gfx_mqd;
      update_vm_timeline_point_to_wait(&vm_timeline_point_to_wait, userq->gfx_data.csa_bo);
      update_vm_timeline_point_to_wait(&vm_timeline_point_to_wait, userq->gfx_data.shadow_bo);
      break;
   case AMD_IP_COMPUTE:
      hw_ip_type = AMDGPU_HW_IP_COMPUTE;
      userq->compute_data.eop_bo = amdgpu_bo_create(aws, aws->info.fw_based_mcbp.eop_size,
                                                    aws->info.fw_based_mcbp.eop_alignment,
                                                    RADEON_DOMAIN_VRAM,
                                                    RADEON_FLAG_NO_INTERPROCESS_SHARING);
      if (!userq->compute_data.eop_bo)
         goto fail;

      compute_mqd.eop_va = amdgpu_bo_get_va(userq->compute_data.eop_bo);
      mqd = &compute_mqd;
      update_vm_timeline_point_to_wait(&vm_timeline_point_to_wait, userq->compute_data.eop_bo);
      break;
   case AMD_IP_SDMA:
      hw_ip_type = AMDGPU_HW_IP_DMA;
      userq->sdma_data.csa_bo = amdgpu_bo_create(aws, aws->info.fw_based_mcbp.sdma_csa_size,
                                                 aws->info.fw_based_mcbp.sdma_csa_alignment,
                                                 RADEON_DOMAIN_VRAM,
                                                 RADEON_FLAG_NO_INTERPROCESS_SHARING);
      if (!userq->sdma_data.csa_bo)
         goto fail;

      sdma_mqd.csa_va = amdgpu_bo_get_va(userq->sdma_data.csa_bo);
      userq->base.sdma_csa_va = sdma_mqd.csa_va;
      mqd = &sdma_mqd;
      update_vm_timeline_point_to_wait(&vm_timeline_point_to_wait, userq->sdma_data.csa_bo);
      break;
   default:
      mesa_loge("amdgpu: userq unsupported for ip = %d\n", userq->base.ip_type);
      goto fail;
   }

   userq->doorbell_bo = amdgpu_bo_create(aws, aws->info.gart_page_size, 256,
                                         RADEON_DOMAIN_DOORBELL,
                                         RADEON_FLAG_NO_INTERPROCESS_SHARING);
   if (!userq->doorbell_bo)
      goto fail;

   userq->base.doorbell_bo_map = amdgpu_bo_map(&aws->dummy_sws.base, userq->doorbell_bo, NULL,
                                          PIPE_MAP_WRITE | PIPE_MAP_UNSYNCHRONIZED);
   if (!userq->base.doorbell_bo_map)
      goto fail;

   r = ac_drm_cs_syncobj_timeline_wait(aws->dev, &aws->vm_timeline_syncobj,
                                       &vm_timeline_point_to_wait, 1,
                                       INT64_MAX, DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL |
                                          DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT, NULL);
   if (r) {
      mesa_loge("amdgpu: waiting for vm fences failed\n");
      goto fail;
   }

   uint64_t ring_va = amdgpu_bo_get_va(userq->gtt_bo);
   userq->base.priority = priority;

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
      r = ac_drm_create_userqueue(aws->dev, hw_ip_type,
                                  get_real_bo(amdgpu_winsys_bo(userq->doorbell_bo))->kms_handle,
                                  userq->base.doorbell_index, ring_va, AC_USERQ_RING_SIZE,
                                  amdgpu_bo_get_va(userq->wptr_bo), userq->base.rptr_va, mqd,
                                  userq->base.priority, &userq->base.userq_handle);
      if (r == -EACCES && userq->base.priority == AMDGPU_USERQ_CREATE_FLAGS_QUEUE_PRIORITY_HIGH) {
         /* Try again with a lower priority. */
         userq->base.priority = AMDGPU_USERQ_CREATE_FLAGS_QUEUE_PRIORITY_NORMAL_HIGH;
         continue;
      }
      break;
   }

   if (r) {
      mesa_loge("amdgpu: failed to create userq\n");
      goto fail;
   }

   simple_mtx_unlock(&userq->base.lock);
   return true;
fail:
   amdgpu_userq_deinit(aws, userq);
   simple_mtx_unlock(&userq->base.lock);
   return false;
}

static bool
amdgpu_userq_submit_cs_preamble_ib_once(struct radeon_cmdbuf *rcs, struct ac_pm4_state *pm4)
{
   struct amdgpu_cs *acs = amdgpu_cs(rcs);
   struct amdgpu_winsys *aws =  acs->aws;
   struct amdgpu_userq *userq = &aws->queues[acs->queue_index].userq;
   uint8_t *cs_preamble_ib_bo_map;

   simple_mtx_lock(&userq->base.lock);

   if (userq->is_cs_preamble_ib_sent) {
      simple_mtx_unlock(&userq->base.lock);
      return true;
   }

   userq->is_cs_preamble_ib_sent = true;
   assert(userq->base.ip_type == AMD_IP_GFX);

   userq->cs_preamble_ib_bo = amdgpu_bo_create(aws, pm4->ndw * 4, 256, RADEON_DOMAIN_GTT,
                                                  RADEON_FLAG_GL2_BYPASS |
                                                     RADEON_FLAG_NO_INTERPROCESS_SHARING);
   if (!userq->cs_preamble_ib_bo) {
      simple_mtx_unlock(&userq->base.lock);
      return false;
   }

   cs_preamble_ib_bo_map = amdgpu_bo_map(&aws->dummy_sws.base, userq->cs_preamble_ib_bo,
                                            NULL, PIPE_MAP_READ | PIPE_MAP_WRITE |
                                               PIPE_MAP_UNSYNCHRONIZED);
   if (!cs_preamble_ib_bo_map) {
      simple_mtx_unlock(&userq->base.lock);
      return false;
   }

   memcpy(cs_preamble_ib_bo_map, &pm4->pm4, pm4->ndw * 4);

   ac_userq_pkt_begin();
   ac_userq_pkt_add_dw(PKT3(PKT3_INDIRECT_BUFFER, 2, 0));
   ac_userq_pkt_add_dw(amdgpu_bo_get_va(userq->cs_preamble_ib_bo));
   ac_userq_pkt_add_dw(amdgpu_bo_get_va(userq->cs_preamble_ib_bo) >> 32);
   ac_userq_pkt_add_dw(pm4->ndw | S_3F3_INHERIT_VMID_PFP(1));
   ac_userq_pkt_end();

   simple_mtx_unlock(&userq->base.lock);
   return true;
}

static bool
amdgpu_userq_f32_init_reg_shadowing(struct radeon_cmdbuf *rcs, struct ac_pm4_state *pm4)
{
   struct amdgpu_cs *acs = amdgpu_cs(rcs);
   struct amdgpu_winsys *aws =  acs->aws;
   struct amdgpu_userq *userq = &aws->queues[acs->queue_index].userq;
   uint8_t *shadowing_ib_bo_map;

   simple_mtx_lock(&userq->base.lock);

   if (userq->f32_is_shadowing_ib_initialized) {
      simple_mtx_unlock(&userq->base.lock);
      return true;
   }

   userq->f32_is_shadowing_ib_initialized = true;
   assert(userq->base.ip_type == AMD_IP_GFX);
   assert(!userq->base.next_wptr);

   userq->f32_shadowing_ib_bo = amdgpu_bo_create(aws, pm4->ndw * 4, 256, RADEON_DOMAIN_VRAM,
                                                 RADEON_FLAG_NO_INTERPROCESS_SHARING);
   if (!userq->f32_shadowing_ib_bo) {
      simple_mtx_unlock(&userq->base.lock);
      return false;
   }

   shadowing_ib_bo_map = amdgpu_bo_map(&aws->dummy_sws.base, userq->f32_shadowing_ib_bo, NULL,
                                       PIPE_MAP_READ | PIPE_MAP_WRITE | PIPE_MAP_UNSYNCHRONIZED);
   if (!shadowing_ib_bo_map) {
      simple_mtx_unlock(&userq->base.lock);
      return false;
   }

   userq->base.f32_shadowing_ib_va = amdgpu_bo_get_va(userq->f32_shadowing_ib_bo);
   memcpy(shadowing_ib_bo_map, &pm4->pm4, pm4->ndw * 4);
   userq->base.f32_shadowing_ib_pm4_dw = pm4->ndw;

   ac_userq_pkt_begin();
   ac_userq_pkt_add_dw(PKT3(PKT3_INDIRECT_BUFFER, 2, 0));
   ac_userq_pkt_add_dw(amdgpu_bo_get_va(userq->f32_shadowing_ib_bo));
   ac_userq_pkt_add_dw(amdgpu_bo_get_va(userq->f32_shadowing_ib_bo) >> 32);
   ac_userq_pkt_add_dw(pm4->ndw | S_3F3_INHERIT_VMID_PFP(1));
   ac_userq_pkt_end();

   simple_mtx_unlock(&userq->base.lock);
   return true;
}

static uint64_t
amdgpu_userq_f32_get_shadow_regs_va(struct radeon_cmdbuf *rcs) {
   struct amdgpu_cs *acs = amdgpu_cs(rcs);
   struct amdgpu_winsys *aws =  acs->aws;
   struct amdgpu_userq *userq = &aws->queues[acs->queue_index].userq;

   assert(userq->base.ip_type == AMDGPU_HW_IP_GFX);
   return amdgpu_bo_get_va(userq->gfx_data.shadow_bo);
}

void amdgpu_userq_init_functions(struct amdgpu_screen_winsys *sws)
{
   sws->base.userq_submit_cs_preamble_ib_once = amdgpu_userq_submit_cs_preamble_ib_once;
   sws->base.userq_f32_init_reg_shadowing = amdgpu_userq_f32_init_reg_shadowing;
   sws->base.userq_f32_get_shadow_regs_va = amdgpu_userq_f32_get_shadow_regs_va;
}
