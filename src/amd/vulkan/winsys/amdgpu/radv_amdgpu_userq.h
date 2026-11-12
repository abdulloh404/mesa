/*
 * Copyright © 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_AMDGPU_USERQ_H
#define RADV_AMDGPU_USERQ_H

#include <stdbool.h>
#include <stdint.h>

#include "util/simple_mtx.h"
#include "ac_userq.h"
#include "amd_family.h"
#include "radv_radeon_winsys.h"

#ifdef __cplusplus
extern "C" {
#endif

struct radv_amdgpu_winsys;

struct radv_amdgpu_userq_gfx_data {
   struct radeon_winsys_bo *csa_bo;
   struct radeon_winsys_bo *shadow_bo;
};

struct radv_amdgpu_userq_compute_data {
   struct radeon_winsys_bo *eop_bo;
};

struct radv_amdgpu_userq_sdma_data {
   struct radeon_winsys_bo *csa_bo;
};

struct radv_amdgpu_userq {
   struct ac_userq base;
   struct radeon_winsys_bo *gtt_bo;

   struct radeon_winsys_bo *wptr_bo;
   struct radeon_winsys_bo *vram_bo;
   struct radeon_winsys_bo *doorbell_bo;

   union {
      struct radv_amdgpu_userq_gfx_data gfx_data;
      struct radv_amdgpu_userq_compute_data compute_data;
      struct radv_amdgpu_userq_sdma_data sdma_data;
   };

   /* For gang submission the follower job has to be submittion in its own queue. Both
    * the queues are tied together using AMDGPU_USERQ_OP_CREATE_GANG operation in Kernel.
    * The follower's job has to be submitted first and then master's job.
    */
   struct radv_amdgpu_userq *follower;

   /* Used in userq job log thread to print debug data. */
   int queue_index;
   char name[8];

   /* Track AC_USERQ_NUM_MAX_JOBS so that oldest job can be waited if needed. */
   uint32_t job_timeline_syncobj;
   uint64_t job_timeline_points[AC_USERQ_NUM_MAX_JOBS];
   /* job_timeline_i has to be masked with AC_USERQ_NUM_MAX_JOBS_MASK. */
   uint32_t job_timeline_i;
};

bool radv_amdgpu_userq_init(struct radeon_winsys *ws, struct radv_amdgpu_userq *userq, enum amd_ip_type ip_type,
                            uint32_t amdgpu_priority, int queue_index);
void radv_amdgpu_userq_deinit(struct radeon_winsys *ws, struct radv_amdgpu_userq *userq);

#ifdef __cplusplus
}
#endif

#endif
