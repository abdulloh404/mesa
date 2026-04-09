/*
 * Copyright 2026 Valve Corporation
 * SPDX-License-Identifier: MIT
 */
#include "nvk_transfer.h"
#include <stdint.h>
#include "util/macros.h"

#include "nv_push.h"
#include "nv_push_cl9039.h"
#include "nv_push_cl90b5.h"
#include "nv_push_cla040.h"

#define NVK_MAX_DMA_FILL_SIZE (1 << 17)
#define NVK_MAX_DMA_COPY_SIZE (1 << 17)
#define NVK_MAX_I2M_COPY_SIZE (1 << 9)

uint32_t
nvk_transfer_fill_memory_dw_count(uint64_t fill_size)
{
   if (fill_size == 0)
      return 0;

   const uint32_t transfer_count =
      DIV_ROUND_UP(fill_size, NVK_MAX_DMA_FILL_SIZE);
   return transfer_count * 7 + 4;
}

void
nvk_transfer_fill_memory(struct nv_push *p, uint64_t gpu_addr, uint32_t value,
                         uint64_t size, bool flush_enable)
{
   if (size == 0)
      return;

   assert(size % 4 == 0);
   assert(p->end + nvk_transfer_fill_memory_dw_count(size) <= p->limit);

   P_IMMD(p, NV90B5, SET_REMAP_CONST_A, value);
   P_IMMD(p, NV90B5, SET_REMAP_COMPONENTS, {
      .dst_x = DST_X_CONST_A,
      .dst_y = DST_Y_CONST_A,
      .dst_z = DST_Z_CONST_A,
      .dst_w = DST_W_CONST_A,
      .component_size = COMPONENT_SIZE_FOUR,
      .num_src_components = NUM_SRC_COMPONENTS_ONE,
      .num_dst_components = NUM_DST_COMPONENTS_ONE,
   });

   while (size) {
      const uint64_t dma_size = MIN2(size, NVK_MAX_DMA_FILL_SIZE);
      const uint32_t dma_len = dma_size / 4;
      P_MTHD(p, NV90B5, OFFSET_OUT_UPPER);
      P_NV90B5_OFFSET_OUT_UPPER(p, gpu_addr >> 32);
      P_NV90B5_OFFSET_OUT_LOWER(p, gpu_addr & 0xffffffff);

      P_MTHD(p, NV90B5, LINE_LENGTH_IN);
      P_NV90B5_LINE_LENGTH_IN(p, dma_len);

      gpu_addr += dma_size;
      size -= dma_size;

      P_IMMD(p, NV90B5, LAUNCH_DMA, {
         .data_transfer_type = DATA_TRANSFER_TYPE_PIPELINED,
         .flush_enable = flush_enable && size == 0,
         .src_memory_layout = SRC_MEMORY_LAYOUT_PITCH,
         .dst_memory_layout = DST_MEMORY_LAYOUT_PITCH,
         .remap_enable = REMAP_ENABLE_TRUE,
      });
   }
}

uint32_t
nvk_transfer_copy_memory_dw_count(uint64_t copy_size)
{
   if (copy_size == 0)
      return 0;

   const uint32_t transfer_count =
      DIV_ROUND_UP(copy_size, NVK_MAX_DMA_COPY_SIZE);
   return transfer_count * 9;
}

void
nvk_transfer_copy_memory(struct nv_push *p, uint64_t dst_addr,
                         uint64_t src_addr, uint64_t size, bool flush_enable)
{
   assert(p->end + nvk_transfer_copy_memory_dw_count(size) <=
          p->limit);

   while (size) {
      const uint64_t dma_size = MIN2(size, NVK_MAX_DMA_FILL_SIZE);

      P_MTHD(p, NV90B5, OFFSET_IN_UPPER);
      P_NV90B5_OFFSET_IN_UPPER(p, src_addr >> 32);
      P_NV90B5_OFFSET_IN_LOWER(p, src_addr & 0xffffffff);
      P_NV90B5_OFFSET_OUT_UPPER(p, dst_addr >> 32);
      P_NV90B5_OFFSET_OUT_LOWER(p, dst_addr & 0xffffffff);

      P_MTHD(p, NV90B5, LINE_LENGTH_IN);
      P_NV90B5_LINE_LENGTH_IN(p, dma_size);

      src_addr += dma_size;
      dst_addr += dma_size;
      size -= dma_size;

      P_IMMD(p, NV90B5, LAUNCH_DMA, {
         .data_transfer_type = DATA_TRANSFER_TYPE_PIPELINED,
         .flush_enable = flush_enable && size == 0,
         .src_memory_layout = SRC_MEMORY_LAYOUT_PITCH,
         .dst_memory_layout = DST_MEMORY_LAYOUT_PITCH,
      });
   }
}

uint32_t
nvk_transfer_upload_inline_memory_dw_count(uint64_t copy_size)
{
   if (copy_size == 0)
      return 0;

   const uint32_t transfer_count =
      DIV_ROUND_UP(copy_size, NVK_MAX_I2M_COPY_SIZE);

   return transfer_count * 7 + copy_size / sizeof(uint32_t);
}

void
nvk_transfer_upload_inline_memory(struct nv_push *p, uint8_t subc,
                                  uint64_t gpu_addr, const void *data,
                                  uint64_t size, bool flush_enable)
{
   assert(nvk_transfer_can_do_inline_copy(BITFIELD_BIT(subc)));

   if (size == 0)
      return;

   assert(size % 4 == 0);
   assert(p->end + nvk_transfer_upload_inline_memory_dw_count(size) <=
          p->limit);

   const uint32_t *user_data = data;
   while (size) {
      const uint64_t copy_size = MIN2(size, NVK_MAX_I2M_COPY_SIZE);
      const uint64_t dw_count = copy_size / sizeof(uint32_t);

      /* 3D, Compute and I2M share the same interface so let's make this simple. */
      __push_mthd(p, subc, NVA040_LINE_LENGTH_IN);
      P_NVA040_LINE_LENGTH_IN(p, copy_size);
      /* Needed as we cannot disable multil-line. */
      P_NVA040_LINE_COUNT(p, 1);
      P_NVA040_OFFSET_OUT_UPPER(p, gpu_addr >> 32);
      P_NVA040_OFFSET_OUT(p, gpu_addr & 0xffffffff);

      size -= copy_size;
      __push_1inc(p, subc, NVA040_LAUNCH_DMA);
      P_NVA040_LAUNCH_DMA(p, {
         .dst_memory_layout = DST_MEMORY_LAYOUT_PITCH,
         .completion_type = flush_enable ? COMPLETION_TYPE_FLUSH_ONLY
                                         : COMPLETION_TYPE_FLUSH_DISABLE,
         .semaphore_struct_size = SEMAPHORE_STRUCT_SIZE_ONE_WORD,
         .sysmembar_disable = !flush_enable,
      });
      P_INLINE_ARRAY(p, user_data, dw_count);

      gpu_addr += copy_size;
      user_data += dw_count;
   }
}
