/*
 * Copyright © 2024 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AMDGPU_USERQ_H
#define AMDGPU_USERQ_H

#include "ac_userq.h"

#ifdef __cplusplus
extern "C" {
#endif

struct amdgpu_winsys;
struct amdgpu_screen_winsys;

struct amdgpu_userq_gfx_data {
   struct pb_buffer_lean *csa_bo;
   struct pb_buffer_lean *shadow_bo;
};

struct amdgpu_userq_compute_data {
   struct pb_buffer_lean *eop_bo;
};

struct amdgpu_userq_sdma_data {
   struct pb_buffer_lean *csa_bo;
};

/* For gfx, compute and sdma ip there will be one userqueue per process.
 * i.e. commands from all context will be submitted to single userqueue.
 * There will be one struct amdgpu_userq per gfx, compute and sdma ip.
 */
struct amdgpu_userq {
   struct ac_userq base;
   struct pb_buffer_lean *gtt_bo;
   struct pb_buffer_lean *wptr_bo;
   struct pb_buffer_lean *vram_bo;
   struct pb_buffer_lean *doorbell_bo;

   /* In case of gfx11.5 shadow register address has to be initialized using LOAD_* packet.
    * Also for every new ib/job submission, the shadowed registers has to be loaded using LOAD_*
    * packets.
    */
   struct pb_buffer_lean *f32_shadowing_ib_bo;
   bool f32_is_shadowing_ib_initialized;
   struct pb_buffer_lean *cs_preamble_ib_bo;
   bool is_cs_preamble_ib_sent;
   simple_mtx_t lock;
   /* flags used for queue priority level */
   uint32_t flags;

   union {
      struct amdgpu_userq_gfx_data gfx_data;
      struct amdgpu_userq_compute_data compute_data;
      struct amdgpu_userq_sdma_data sdma_data;
   };

   /* For gang submission the follower job has to be submittion in its own queue. Both
    * the queues are tied together using AMDGPU_USERQ_OP_CREATE_GANG operation in Kernel.
    * The follower's job has to be submitted first and then master's job.
    */
   struct amdgpu_userq *follower;
};

void
amdgpu_userq_start_log_thread(struct amdgpu_winsys *aws);

bool
amdgpu_userq_init(struct amdgpu_winsys *aws, struct amdgpu_userq *userq, enum amd_ip_type ip_type,
                  unsigned priority);
void
amdgpu_userq_deinit(struct amdgpu_winsys *aws, struct amdgpu_userq *userq);

void amdgpu_userq_init_functions(struct amdgpu_screen_winsys *sws);

#ifdef __cplusplus
}
#endif

#endif
