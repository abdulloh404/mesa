/*
 * Copyright © 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <ctype.h>
#include <inttypes.h>
#include "ac_userq.h"
#include "amd/common/sid.h"
#include "util/u_memory.h"
#include "util/log.h"

void ac_userq_ring_init(struct ac_userq *userq, uint64_t gtt_bo_va, uint64_t vram_bo_va)
{
   userq->ring_ptr = (uint32_t*)userq->gtt_bo_map;
   userq->user_fence_ptr = (uint64_t*)(userq->gtt_bo_map + AC_USERQ_RING_SIZE);
   userq->user_fence_va = gtt_bo_va + AC_USERQ_RING_SIZE;
   *userq->user_fence_ptr = 0;
   *userq->wptr_bo_map = 0;
   userq->next_wptr = 0;

   userq->write_data_pkt_dbg_count_ptr = (uint64_t*)(userq->gtt_bo_map + AC_USERQ_RING_SIZE + 8);
   userq->write_data_pkt_dbg_count_va = gtt_bo_va + AC_USERQ_RING_SIZE + 8;
   *userq->write_data_pkt_dbg_count_ptr = 0;

   userq->rptr_va = vram_bo_va;
   return;
}

struct cond_exec_skip_count {
   uint32_t *count_dw_ptr;
   uint64_t start_wptr;
};

#define ac_pkt_begin() uint32_t *__ring_ptr = userq->ring_ptr; \
   uint64_t __next_wptr = userq->next_wptr;

#define ac_pkt_add_dw(value) do { \
   *(__ring_ptr + (__next_wptr & AC_USERQ_RING_SIZE_DW_MASK)) = value; \
   __next_wptr++; \
} while (0)

#define ac_pkt_end() do { \
   assert(__next_wptr - *userq->user_fence_ptr <= AC_USERQ_RING_SIZE_DW); \
   userq->next_wptr = __next_wptr; \
} while (0)

#define ac_pkt_get_ptr_skip_dw() \
   (__ring_ptr + (__next_wptr++ & AC_USERQ_RING_SIZE_DW_MASK))

#define ac_pkt_get_next_wptr() __next_wptr

#define add_dbg_count_write_data_pkt(number) do { \
   ac_pkt_add_dw(PKT3(PKT3_WRITE_DATA, 4, 0)); \
   ac_pkt_add_dw(WRITE_DATA_DST_SEL(5) | WRITE_DATA_WR_CONFIRM | WRITE_DATA_CACHE_POLICY(3)); \
   ac_pkt_add_dw(userq->write_data_pkt_dbg_count_va); \
   ac_pkt_add_dw(userq->write_data_pkt_dbg_count_va >> 32); \
   ac_pkt_add_dw(number); \
   ac_pkt_add_dw((uint64_t)number >> 32); \
} while (0)

#define add_dbg_count_write_data_pkt_sdma(number) do { \
   ac_pkt_add_dw(SDMA_PACKET(SDMA_OPCODE_WRITE, SDMA_WRITE_SUB_OPCODE_LINEAR, 0)); \
   ac_pkt_add_dw(userq->write_data_pkt_dbg_count_va); \
   ac_pkt_add_dw(userq->write_data_pkt_dbg_count_va >> 32); \
   ac_pkt_add_dw(1); \
   ac_pkt_add_dw(number); \
   ac_pkt_add_dw((uint64_t)number >> 32); \
} while (0)

#define MAX_FWM_FENCES_GFX11_5 4

void ac_add_userq_packets(struct radeon_info *info, bool userq_log, struct ac_userq *userq,
                          uint16_t num_fences, struct drm_amdgpu_userq_fence_info *fence_info,
                          struct drm_amdgpu_userq_fence_info *follower_fence_info,
                          bool is_ganged_ibs, uint32_t number_of_ibs,
                          struct ac_cs_ib_info *ib_infos)
{
   ac_pkt_begin();

   if (userq->ip_type == AMD_IP_GFX || userq->ip_type == AMD_IP_COMPUTE) {
      struct cond_exec_skip_count *cond_exec_skip_counts = NULL;

      if ((info->gfx_level == GFX11_5 || info->gfx_level == GFX11_7) && userq->ip_type == AMD_IP_GFX) {
         /* index 0 holds skip count for skipping the entire job. Rest for FENCE_WAIT_MULTI
          * packet pre-emption going to end of the job.
          */
         cond_exec_skip_counts = (struct cond_exec_skip_count*)alloca(
            sizeof(struct cond_exec_skip_count) *
            (1 + DIV_ROUND_UP(num_fences, MAX_FWM_FENCES_GFX11_5)));
         ac_pkt_add_dw(PKT3(PKT3_COND_EXEC, 3, 0));
         ac_pkt_add_dw(0);
         ac_pkt_add_dw(0);
         ac_pkt_add_dw(0);
         cond_exec_skip_counts[0].count_dw_ptr = ac_pkt_get_ptr_skip_dw();
         cond_exec_skip_counts[0].start_wptr = ac_pkt_get_next_wptr();
      }

      if (userq_log)
         add_dbg_count_write_data_pkt(1);

      if (num_fences) {
         unsigned max_num_fences_fwm;
         unsigned num_fences_in_iter;

         if (info->has_dedicated_vram || info->gfx_level >= GFX12)
            max_num_fences_fwm = 32;
         else
            max_num_fences_fwm = MAX_FWM_FENCES_GFX11_5;

         for (unsigned i = 0; i < num_fences; i = i + max_num_fences_fwm) {
            num_fences_in_iter = (i + max_num_fences_fwm > num_fences) ?
                                    num_fences - i : max_num_fences_fwm;
            ac_pkt_add_dw(PKT3(PKT3_FENCE_WAIT_MULTI, num_fences_in_iter * 4, 0));
            ac_pkt_add_dw(S_D10_ENGINE_SEL(1) | S_D10_POLL_INTERVAL(4) | S_D10_PREEMPTABLE(1));
            for (unsigned j = 0; j < num_fences_in_iter; j++) {
               ac_pkt_add_dw(fence_info[i + j].va);
               ac_pkt_add_dw(fence_info[i + j].va >> 32);
               ac_pkt_add_dw(fence_info[i + j].value);
               ac_pkt_add_dw(fence_info[i + j].value >> 32);
            }

            if ((info->gfx_level == GFX11_5 || info->gfx_level == GFX11_7) &&
                userq->ip_type == AMD_IP_GFX) {
               ac_pkt_add_dw(PKT3(PKT3_COND_EXEC, 3, 0));
               ac_pkt_add_dw(0);
               ac_pkt_add_dw(0);
               ac_pkt_add_dw(0);
               cond_exec_skip_counts[1 + i / MAX_FWM_FENCES_GFX11_5].count_dw_ptr =
                  ac_pkt_get_ptr_skip_dw();
               cond_exec_skip_counts[1 + i / MAX_FWM_FENCES_GFX11_5].start_wptr =
                  ac_pkt_get_next_wptr();
            }
         }
      }

      if (userq_log)
         add_dbg_count_write_data_pkt(2);

      ac_pkt_add_dw(PKT3(PKT3_HDP_FLUSH, 0, 0));
      ac_pkt_add_dw(0x0);

      if (userq->f32_shadowing_ib_va) {
         ac_pkt_add_dw(PKT3(PKT3_INDIRECT_BUFFER, 2, 0));
         ac_pkt_add_dw(userq->f32_shadowing_ib_va);
         ac_pkt_add_dw(userq->f32_shadowing_ib_va >> 32);
         ac_pkt_add_dw(userq->f32_shadowing_ib_pm4_dw | S_3F3_INHERIT_VMID_PFP(1));
      }

      for (unsigned i = 0; i < number_of_ibs; i++) {
         if (ib_infos[i].ip_type != userq->ip_type)
            continue;

         ac_pkt_add_dw(PKT3(PKT3_INDIRECT_BUFFER, 2, 0));
         ac_pkt_add_dw(ib_infos[i].ib_va_address);
         ac_pkt_add_dw(ib_infos[i].ib_va_address >> 32);
         if (userq->ip_type == AMD_IP_GFX)
            ac_pkt_add_dw(ib_infos[i].size | S_3F3_INHERIT_VMID_PFP(1) |
                          ((!is_ganged_ibs && info->gfx_level != GFX11_5 &&
                            info->gfx_level != GFX11_7)? S_3F3_PRE_ENA(1) : 0));
         else
            ac_pkt_add_dw(ib_infos[i].size | S_3F3_VALID(1) | S_3F3_INHERIT_VMID_MEC(1));
      }

      if (follower_fence_info) {
         ac_pkt_add_dw(PKT3(PKT3_WAIT_REG_MEM64, 7, 0));
         ac_pkt_add_dw(WAIT_REG_MEM_MEM_SPACE(1) | WAIT_REG_MEM_GREATER_OR_EQUAL |
                       WAIT_REG_MEM_PFP);
         ac_pkt_add_dw(follower_fence_info->va);
         ac_pkt_add_dw(follower_fence_info->va >> 32);
         ac_pkt_add_dw(follower_fence_info->value);
         ac_pkt_add_dw(follower_fence_info->value >> 32);
         ac_pkt_add_dw(0xffffffff); /* mask low */
         ac_pkt_add_dw(0xffffffff); /* mask high */
         ac_pkt_add_dw(4); /* poll interval */
      }

      /* Add 8 for release mem packet and 2 for protected fence signal packet.
       * Calculcating userq_fence_seq_num this way to match with kernel fence that is
       * returned in userq_wait iotl.
       */
      userq->user_fence_seq_num = ac_pkt_get_next_wptr() + 8 + 2;

      /* add release mem for user fence */
      ac_pkt_add_dw(PKT3(PKT3_RELEASE_MEM, 6, 0));
      ac_pkt_add_dw(S_491_EVENT_TYPE(V_028A90_CACHE_FLUSH_AND_INV_TS_EVENT) | S_491_EVENT_INDEX(5) |
                    (info->gfx_level >= GFX12 ? 0 : S_491_GLM_WB(1) | S_491_GLM_INV(1)) |
                    S_491_GL2_WB(1) | S_491_SEQ(1) | S_491_CACHE_POLICY(3));
      ac_pkt_add_dw(S_030358_DATA_SEL(2));
      ac_pkt_add_dw(userq->user_fence_va);
      ac_pkt_add_dw(userq->user_fence_va >> 32);
      ac_pkt_add_dw(userq->user_fence_seq_num);
      ac_pkt_add_dw(userq->user_fence_seq_num >> 32);
      ac_pkt_add_dw(0);

      /* protected signal packet. This is trusted RELEASE_MEM packet.
       *
       * Kernel allocates the memory for the protected fence and passes the protected fence address
       * in MQD (memory queue descriptor - where static and dynamic queue states are stored). This
       * fence memory is mapped as write, only for VMID 0. This packet writes the ring buffer
       * monotonic (non-wrapping) read pointer value to the fence address passed in MQD when the
       * job is completed.
       *
       * The protected fence memory is mapped as read only to the user VMID. The
       * DRM_AMDGPU_USERQ_WAIT ioctl will return read only fence memory address along with protected
       * fence sequence number to wait which is used in FENCE_WAIT_MULTI packet.
       *
       * PKT3_PROTECTED_FENCE_SIGNAL packet should be the last packet before ringing doorbell so
       * that mesa user fence sequence number matches with protected fence sequence number. This
       * is helpful in debugging.
       */
      ac_pkt_add_dw(PKT3(PKT3_PROTECTED_FENCE_SIGNAL, 0, 0));
      ac_pkt_add_dw(0);

      if ((info->gfx_level == GFX11_5 || info->gfx_level == GFX11_7) &&
          userq->ip_type == AMD_IP_GFX) {
         for (unsigned i = 0; i < 1 + DIV_ROUND_UP(num_fences, 4); i++)
            *cond_exec_skip_counts[i].count_dw_ptr = (ac_pkt_get_next_wptr() -
                                                      cond_exec_skip_counts[i].start_wptr) |
                                                      S_224_EXEC_USERQ_OVERRULE_CMD(1);
      }
   } else if (userq->ip_type == AMD_IP_SDMA) {
      if (userq_log)
         add_dbg_count_write_data_pkt_sdma(1);

      /* TBD: 64bit fence dependencies support to be added when available
       * FENCE_WAIT_MULTI-equivalent for SDMA packet that can wait on several fences
       * with one packet, it waits on each dependency fence individually using POLL_REGMEM.
       */
      for (unsigned i = 0; i < num_fences; i++) {
         ac_pkt_add_dw(SDMA_PACKET(SDMA_OPCODE_POLL_REGMEM, 0, 0) |
                       WAIT_REG_MEM_GREATER_OR_EQUAL << 28 | SDMA_POLL_MEM);
         ac_pkt_add_dw(fence_info[i].va);
         ac_pkt_add_dw(fence_info[i].va >> 32);
         assert(fence_info[i].value < UINT32_MAX);
         ac_pkt_add_dw((uint32_t)fence_info[i].value);
         ac_pkt_add_dw(0xffffffff);
         ac_pkt_add_dw(SDMA_POLL_INTERVAL | SDMA_POLL_RETRY_INDEFINITELY << 16);
      }

      if (userq_log)
         add_dbg_count_write_data_pkt_sdma(2);

      /* Indirect Buffer packet */
      for (unsigned i = 0; i < number_of_ibs; i++) {
         if (ib_infos[i].ip_type != userq->ip_type)
            continue;

         /* Each six-DWORD IB packet must end on an eight-DWORD boundary. */
         unsigned pad = (2 - (uint32_t)ac_pkt_get_next_wptr()) & 7;
         while (pad--)
            ac_pkt_add_dw(SDMA_PACKET(SDMA_OPCODE_NOP, 0, 0));

         assert(ib_infos[i].size < (1u << 20));
         ac_pkt_add_dw(SDMA_PACKET(SDMA_OPCODE_INDIRECT_BUFFER, 0, 0));
         ac_pkt_add_dw((uint32_t)ib_infos[i].ib_va_address);
         ac_pkt_add_dw(ib_infos[i].ib_va_address >> 32);
         ac_pkt_add_dw(ib_infos[i].size);
         ac_pkt_add_dw(userq->sdma_csa_va);
         ac_pkt_add_dw(userq->sdma_csa_va >> 32);
      }

      if (follower_fence_info) {
         /* TBD: 64bit fence dependencies support to be added when available
          * FENCE_WAIT_MULTI-equivalent for SDMA packet that can wait on several fences
          * with one packet, it waits on each dependency fence individually using POLL_REGMEM.
          */
         ac_pkt_add_dw(SDMA_PACKET(SDMA_OPCODE_POLL_REGMEM, 0, 0) |
                       WAIT_REG_MEM_GREATER_OR_EQUAL << 28 | SDMA_POLL_MEM);
         ac_pkt_add_dw(follower_fence_info->va);
         ac_pkt_add_dw(follower_fence_info->va >> 32);
         assert(follower_fence_info->value < UINT32_MAX);
         ac_pkt_add_dw((uint32_t)follower_fence_info->value);
         ac_pkt_add_dw(0xffffffff);
         ac_pkt_add_dw(SDMA_POLL_INTERVAL | SDMA_POLL_RETRY_INDEFINITELY << 16);
      }

      /* Add 9 for the two fence packets below (4 dwords each, low + high 32
       * bits of the sequence number) plus the trailing protected fence
       * packet (1 dword). Calculating userq_fence_seq_num this way to
       * match with the kernel fence that is returned in the userq_wait
       * ioctl.
       */
      userq->user_fence_seq_num = ac_pkt_get_next_wptr() + 9;

      /* SDMA release-mem equivalent (Low 32 bits) */
      assert((userq->user_fence_va & 0x3) == 0);
      ac_pkt_add_dw(SDMA_PACKET(SDMA_OPCODE_FENCE, 0, SDMA_FENCE_MTYPE_UC));
      ac_pkt_add_dw(userq->user_fence_va);
      ac_pkt_add_dw(userq->user_fence_va >> 32);
      ac_pkt_add_dw((uint32_t)userq->user_fence_seq_num);

      /* High 32 bits of the 64-bit fence sequence number too */
      assert(((userq->user_fence_va + 4) & 0x3) == 0);
      ac_pkt_add_dw(SDMA_PACKET(SDMA_OPCODE_FENCE, 0, SDMA_FENCE_MTYPE_UC));
      ac_pkt_add_dw(userq->user_fence_va + 4);
      ac_pkt_add_dw((userq->user_fence_va + 4) >> 32);
      ac_pkt_add_dw((uint32_t)(userq->user_fence_seq_num >> 32));

      ac_pkt_add_dw(SDMA_PACKET(SDMA_OPCODE_FENCE, SDMA_FENCE_SUB_OPCODE_PROTECTED, 0));
   } else {
      mesa_loge("amdgpu: unsupported userq ip submission = %d\n", userq->ip_type);
   }

   ac_pkt_end();
}
