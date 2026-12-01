/*
 * Copyright © 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_USERQ_H
#define AC_USERQ_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "util/simple_mtx.h"
#include "amd_family.h"
#include "ac_gpu_info.h"
#include "ac_cmdbuf.h"
#include "drm-uapi/amdgpu_drm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* max jobs should be power of 2 */
#define AC_USERQ_NUM_MAX_JOBS 32
#define AC_USERQ_NUM_MAX_JOBS_MASK (AC_USERQ_NUM_MAX_JOBS - 1)

#define AC_USERQ_NUM_MAX_FENCE_DEPENDENCY 64

/* ring size should be power of 2 and enough to hold AMDGPU_FENCE_RING_SIZE or
 * AC_USERQ_NUM_MAX_JOBS. The ring size should also be enough to hold max number
 * of fence dependency for max number of jobs. Also in case of radv it should be
 * big enough to hold max number of max_submitted_ibs.
 *
 * For max 32 jobs, 64 fence dependency and 96 max ibs,
 * max ring size = 32 * (64 * 8(sdma) + 96 * 8(sdma IB) + 12(debug counter) +
 *                       4(gfx11_5) + 16 * 4(gfx11_5)) + 4(gfx11_5) +
 *                       12(hdp, rel_mem, protected_fence) + 128(extra))
 *               = 48,128 dwords
 *
 */
#define AC_USERQ_RING_SIZE 0x40000
#define AC_USERQ_RING_SIZE_DW (AC_USERQ_RING_SIZE >> 2)
#define AC_USERQ_RING_SIZE_DW_MASK (AC_USERQ_RING_SIZE_DW - 1)

#define AC_USERQ_DOORBELL_INDEX_GFX     0x08D
#define AC_USERQ_DOORBELL_INDEX_COMPUTE 4
#define AC_USERQ_DOORBELL_INDEX_SDMA    0x100

#define ac_userq_pkt_begin() uint32_t *__ring_ptr = userq->base.ring_ptr; \
   uint64_t __next_wptr = userq->base.next_wptr;

#define ac_userq_pkt_add_dw(value) do { \
   *(__ring_ptr + (__next_wptr & AC_USERQ_RING_SIZE_DW_MASK)) = value; \
   __next_wptr++; \
} while (0)

#define ac_userq_pkt_end() do { \
   assert(__next_wptr - *userq->base.user_fence_ptr <= AC_USERQ_RING_SIZE_DW); \
   userq->base.next_wptr = __next_wptr; \
} while (0)

#define ac_userq_pkt_get_ptr_skip_dw() \
   (__ring_ptr + (__next_wptr++ & AC_USERQ_RING_SIZE_DW_MASK))

#define ac_userq_pkt_get_next_wptr() __next_wptr

struct ac_userq {
   uint32_t userq_handle;
   enum amd_ip_type ip_type;

   simple_mtx_t lock;

   uint8_t *gtt_bo_map;
   uint32_t *ring_ptr;
   uint64_t *user_fence_ptr;
   uint64_t user_fence_va;
   uint64_t user_fence_seq_num;

   uint64_t *wptr_bo_map;
   /* Holds the wptr value for the in-progress submission. When we're ready
    * to submit it, this value will be written to the door bell.
    * (this avoids writing multiple times to the door bell for the same
    * submission) */
   uint64_t next_wptr;
   uint64_t rptr_va;

   uint64_t *doorbell_bo_map;
   uint32_t doorbell_index;

   uint64_t sdma_csa_va;

   /* For debugging where the ring is stuck, WRITE_DATA packet with unique number is
    * inserted in the ring. The number will indicate the packets that are parsed by CP.
    * This value is printed in job log.
    */
   uint64_t *write_data_pkt_dbg_count_ptr;
   uint64_t write_data_pkt_dbg_count_va;

   /* Used in userq job log thread to only print if data has changed */
   uint64_t last_submitted_job;
   uint64_t last_completed_job;
   uint64_t last_write_data_pkt_dbg_count;

   /* In case of gfx11.5 shadow register address has to be initialized using LOAD_* packet.
    * Also for every new ib/job submission, the shadowed registers has to be loaded using LOAD_*
    * packets.
    */
   uint64_t f32_shadowing_ib_va;
   uint32_t f32_shadowing_ib_pm4_dw;

   /* Priority variable is kept here so that when creating compute queue for gang submission
    * priority saved here can be used.
    */
   unsigned priority;
};

/* SDMA wptr/doorbell value are byte-based, GFX/compute are dword-based;
   shifting left by 2 for SDMA for the same reason  */
static inline uint64_t
ac_userq_dw_to_native_unit(const struct ac_userq *userq, uint64_t value)
{
   return userq->ip_type == AMD_IP_SDMA ? value << 2 : value;
}

void ac_userq_ring_init(struct ac_userq *userq, uint64_t gtt_bo_va, uint64_t vram_bo_va);

void ac_add_userq_packets(struct radeon_info *info, bool userq_log, struct ac_userq *userq,
                          uint16_t num_fences, struct drm_amdgpu_userq_fence_info *fence_info,
                          struct drm_amdgpu_userq_fence_info *follower_fence_info,
                          bool is_ganged_ibs, uint32_t number_of_ibs,
                          struct ac_cs_ib_info *ib_infos);

#ifdef __cplusplus
}
#endif

#endif /* AC_USERQ_H */
