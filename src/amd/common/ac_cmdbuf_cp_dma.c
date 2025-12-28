/*
 * Copyright 2012 Advanced Micro Devices, Inc.
 * Copyright 2024 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_cmdbuf.h"
#include "ac_cmdbuf_cp.h"
#include "ac_cmdbuf_cp_dma.h"
#include "ac_gpu_info.h"

#include "amd_family.h"
#include "sid.h"

#define SI_CPDMA_ALIGNMENT 32

/* The max number of bytes that can be copied per packet. */
static inline unsigned
ac_cp_dma_max_byte_count(const enum amd_gfx_level gfx_level)
{
   const unsigned max = gfx_level >= GFX11 ? 32767
                        : gfx_level >= GFX9 ? S_506_BYTE_COUNT(~0u)
                        : S_415_BYTE_COUNT(~0u);

   /* make it aligned for optimal performance */
   return max & ~(SI_CPDMA_ALIGNMENT - 1);
}

/**
 * Only relevant when CP DMA needs realign.
 * Returns the size of the first extra DMA copy.
 *
 * If the size is not aligned, we must add a dummy copy at the end
 * just to align the internal counter. Otherwise, the DMA engine
 * would slow down by an order of magnitude for following copies.
 */
static uint32_t
ac_cp_dma_calc_realign_size(const uint64_t size)
{

   if (size % SI_CPDMA_ALIGNMENT)
      return SI_CPDMA_ALIGNMENT - (size % SI_CPDMA_ALIGNMENT);

   return 0;
}

/**
 * Only relevant when CP DMA needs realign.
 * Returns the size of the second extra DMA copy.
 *
 * If the copy begins unaligned, we must start copying from the next
 * aligned block and the skipped part should be copied after everything
 * else has been copied. Only the src alignment matters, not dst.
 */
static uint32_t
ac_cp_dma_calc_misaligned_size(const uint64_t src_va_start, const uint64_t size)
{
   uint64_t misaligned_size = 0;

   if (src_va_start % SI_CPDMA_ALIGNMENT) {
         misaligned_size = SI_CPDMA_ALIGNMENT - (src_va_start % SI_CPDMA_ALIGNMENT);

         /* The main part will be skipped if the size is too small. */
         misaligned_size = MIN2(misaligned_size, size);
   }

   return misaligned_size;
}

unsigned
ac_cp_dma_packets_dwords(const struct radeon_info *const info, const uint64_t src_va_start,
                         const uint64_t bytes, const uint32_t flags)
{
   const enum amd_gfx_level gfx_level = info->gfx_level;
   const unsigned bytes_per_packet = ac_cp_dma_max_byte_count(gfx_level);
   unsigned num_packets = MAX2(1, DIV_ROUND_UP(bytes, bytes_per_packet));
   unsigned dw_per_packet = 7;

   if (!(flags & AC_CP_DMA_SRC_IS_DATA) && info->cp_dma_needs_realign) {
      if (ac_cp_dma_calc_realign_size(bytes))
         ++num_packets;

      if (ac_cp_dma_calc_misaligned_size(src_va_start, bytes))
         ++num_packets;
   }

   if (gfx_level == GFX6)
      dw_per_packet = 6;

   unsigned dw = dw_per_packet * num_packets;

   if (flags & AC_CP_DMA_PFP_SYNC_ME)
      dw += 2;

   return dw;
}

/**
 * Emit a CP DMA prefetch.
 * This is useful for warming up caches before draw commands,
 * for example we use it to load shader binaries and VBO descriptors into the cache.
 * Implemented by starting a CP DMA copy where the source and destination are the same.
 *
 * On GPUs where CP DMA uses L2, it loads binaries into L2.
 * On GPUs that have MALL (infinity cache), it loads binaries into MALL.
 *
 * More specifically:
 *
 * | GPU generation  | CP DMA L2 | CP DMA MALL | Prefetch location |
 * |-----------------|-----------|-------------|-------------------|
 * | GFX6            | -         | -           | -                 |
 * | GFX7 - 10       | yes       | -           | L2                |
 * | GFX10.3 - 11.5  | yes       | yes         | L2, MALL          |
 * | GFX12           | -         | yes         | MALL              |
 *
 */
void
ac_emit_cp_dma_prefetch(const struct radeon_info *const info, struct ac_cmdbuf *const cs, const uint64_t va,
                        const uint32_t prefetch_size, const uint32_t flags)
{
   const enum amd_gfx_level gfx_level = info->gfx_level;
   uint32_t header = 0, command = 0, size = prefetch_size;

   if (gfx_level >= GFX11)
      size = MIN2(size, 32768 - SI_CPDMA_ALIGNMENT);

   assert(size <= ac_cp_dma_max_byte_count(gfx_level));

   uint64_t aligned_va = va & ~(SI_CPDMA_ALIGNMENT - 1);
   uint64_t aligned_size = ((va + size + SI_CPDMA_ALIGNMENT - 1) & ~(SI_CPDMA_ALIGNMENT - 1)) - aligned_va;

   if (gfx_level >= GFX9) {
      command |= S_506_BYTE_COUNT(aligned_size) | S_506_DISABLE_WR_CONFIRM(1);
      header |= S_501_DST_SEL(V_501_DST_NOWHERE);
   } else {
      command |= S_415_BYTE_COUNT(aligned_size) | S_415_DISABLE_WR_CONFIRM(1);
      header |= S_501_DST_SEL(V_501_DST_ADDR_USING_L2);
   }

   header |= S_501_SRC_SEL(V_501_SRC_ADDR_USING_L2);

   ac_cmdbuf_begin(cs);
   ac_cmdbuf_emit(PKT3(PKT3_DMA_DATA, 5, flags & AC_CP_DMA_PREDICATING));
   ac_cmdbuf_emit(header);
   ac_cmdbuf_emit(aligned_va);       /* SRC_ADDR_LO [31:0] */
   ac_cmdbuf_emit(aligned_va >> 32); /* SRC_ADDR_HI [31:0] */
   ac_cmdbuf_emit(aligned_va);       /* DST_ADDR_LO [31:0] */
   ac_cmdbuf_emit(aligned_va >> 32); /* DST_ADDR_HI [31:0] */
   ac_cmdbuf_emit(command);
   ac_cmdbuf_end();
}

/**
 * Emit a CP DMA packet to do a copy from one buffer to another, or to clear
 * a buffer. If CP_DMA_CLEAR is set, src_va is a 32-bit clear value.
 */
static void
ac_emit_cp_dma(const struct radeon_info *const info, struct ac_cmdbuf *const cs,
               const uint64_t dst_va, const uint64_t src_va, const uint32_t size, const uint32_t flags)
{
   const enum amd_gfx_level gfx_level = info->gfx_level;
   const bool predicating = flags & AC_CP_DMA_PREDICATING;
   const bool cp_dma_use_L2 = (flags & AC_CP_DMA_USE_L2) && info->cp_dma_use_L2;
   const bool cp_dma_use_mall = gfx_level == GFX12;
   /* GFX12: TC_L2 means MALL, which should always be set. */
   const bool cp_dma_tc_l2_flag = cp_dma_use_L2 || cp_dma_use_mall;
   uint32_t header = 0, command = 0;

   assert(size <= ac_cp_dma_max_byte_count(gfx_level));

   if (gfx_level >= GFX9)
      command |= S_506_BYTE_COUNT(size);
   else
      command |= S_415_BYTE_COUNT(size);

   /* Sync flags. */
   if (flags & AC_CP_DMA_SYNC)
      header |= S_501_CP_SYNC(1);

   if (flags & AC_CP_DMA_RAW_WAIT)
      command |= S_506_RAW_WAIT(1);

   /* Src and dst flags. */
   if (cp_dma_tc_l2_flag)
      header |= S_501_DST_SEL(V_501_DST_ADDR_USING_L2);

   if (flags & AC_CP_DMA_SRC_IS_DATA)
      header |= S_501_SRC_SEL(V_501_DATA);
   else if (cp_dma_tc_l2_flag)
      header |= S_501_SRC_SEL(V_501_SRC_ADDR_USING_L2);

   ac_cmdbuf_begin(cs);

   if (gfx_level >= GFX7) {
      ac_cmdbuf_emit(PKT3(PKT3_DMA_DATA, 5, predicating));
      ac_cmdbuf_emit(header);
      ac_cmdbuf_emit(src_va);       /* SRC_ADDR_LO [31:0] */
      ac_cmdbuf_emit(src_va >> 32); /* SRC_ADDR_HI [31:0] */
      ac_cmdbuf_emit(dst_va);       /* DST_ADDR_LO [31:0] */
      ac_cmdbuf_emit(dst_va >> 32); /* DST_ADDR_HI [31:0] */
      ac_cmdbuf_emit(command);
   } else {
      /* GFX6 has neither L2 nor MALL. */
      assert(!cp_dma_tc_l2_flag);

      header |= S_412_SRC_ADDR_HI(src_va >> 32);
      ac_cmdbuf_emit(PKT3(PKT3_CP_DMA, 4, predicating));
      ac_cmdbuf_emit(src_va);                  /* SRC_ADDR_LO [31:0] */
      ac_cmdbuf_emit(header);                  /* SRC_ADDR_HI [15:0] + flags. */
      ac_cmdbuf_emit(dst_va);                  /* DST_ADDR_LO [31:0] */
      ac_cmdbuf_emit((dst_va >> 32) & 0xffff); /* DST_ADDR_HI [15:0] */
      ac_cmdbuf_emit(command);
   }

   ac_cmdbuf_end();
}

/**
 * Issue a dummy DMA that copies zero bytes.
 *
 * The DMA engine will see that there's no work to do and skip this
 * DMA request, however, the CP will see the sync flag and still wait
 * for all DMAs to complete.
 */
void
ac_emit_cp_dma_wait_for_idle(const struct radeon_info *const info, struct ac_cmdbuf *const cs)
{
   if (info->gfx_level < GFX7 || !info->has_cp_dma)
      return;

   ac_emit_cp_dma(info, cs, 0, 0, 0, AC_CP_DMA_SYNC);
}

void
ac_emit_cp_dma_fill_memory(const struct radeon_info *const info, struct ac_cmdbuf *const cs,
                           const uint64_t va_start, const uint64_t total_size, const uint32_t value,
                           const uint32_t flags)
{
   if (!total_size)
      return;

   const enum amd_gfx_level gfx_level = info->gfx_level;
   assert(va_start % 4 == 0 && total_size % 4 == 0);

   uint32_t byte_count;
   uint32_t packet_flags = AC_CP_DMA_SRC_IS_DATA | (flags & (AC_CP_DMA_PREDICATING | AC_CP_DMA_USE_L2 | AC_CP_DMA_RAW_WAIT));

   for (uint64_t va = va_start, size = total_size; size; size -= byte_count, va += byte_count) {
      byte_count = MIN2(size, ac_cp_dma_max_byte_count(gfx_level));
      const bool last = (va + byte_count) == (va_start + total_size);

      /* If the caller wants CP to wait for CP DMA packets,
       * do that in the last packet.
       */
      if (last && (flags & AC_CP_DMA_SYNC))
         packet_flags |= AC_CP_DMA_SYNC;

      ac_emit_cp_dma(info, cs, va, value, byte_count, packet_flags);
      packet_flags &= ~AC_CP_DMA_RAW_WAIT;
   }

   /* CP DMA is executed in ME, but index buffers are read by PFP.
    * This ensures that ME (CP DMA) is idle before PFP starts fetching
    * indices. If we wanted to execute CP DMA in PFP, this packet
    * should precede it.
    */
   if (flags & AC_CP_DMA_PFP_SYNC_ME)
      ac_emit_cp_pfp_sync_me(cs, flags & AC_CP_DMA_PREDICATING);
}

void
ac_emit_cp_dma_copy_memory(const struct radeon_info *const info, struct ac_cmdbuf *const cs,
                           const uint64_t src_va_start, const uint64_t dst_va_start, const uint64_t total_size,
                           const uint64_t realign_va, const uint32_t flags)
{
   const enum amd_gfx_level gfx_level = info->gfx_level;

   uint64_t size = total_size, misaligned_size = 0, realign_size = 0;

   if (info->cp_dma_needs_realign) {
      realign_size = ac_cp_dma_calc_realign_size(total_size);
      misaligned_size = ac_cp_dma_calc_misaligned_size(src_va_start, total_size);
      size -= misaligned_size;
   }

   uint32_t byte_count;
   uint32_t packet_flags = flags & (AC_CP_DMA_PREDICATING | AC_CP_DMA_USE_L2 | AC_CP_DMA_RAW_WAIT);

   for (uint64_t src_va = src_va_start + misaligned_size, dst_va = dst_va_start + misaligned_size;
        size; size -= byte_count, src_va += byte_count, dst_va += byte_count) {
      byte_count = MIN2(size, ac_cp_dma_max_byte_count(gfx_level));
      const bool last = (src_va + byte_count) == (src_va_start + total_size);

      /* If the caller wants CP to wait for CP DMA packets,
       * do that in the last packet.
       */
      if (last && !realign_size && !misaligned_size && (flags & AC_CP_DMA_SYNC))
         packet_flags |= AC_CP_DMA_SYNC;

      ac_emit_cp_dma(info, cs, dst_va, src_va, byte_count, packet_flags);
      packet_flags &= ~AC_CP_DMA_RAW_WAIT;
   }

   if (misaligned_size) {
      if (!realign_size && (flags & AC_CP_DMA_SYNC))
         packet_flags |= AC_CP_DMA_SYNC;

      ac_emit_cp_dma(info, cs, dst_va_start, src_va_start, misaligned_size, packet_flags);
      packet_flags &= ~AC_CP_DMA_RAW_WAIT;
   }

   if (realign_size) {
      if (flags & AC_CP_DMA_SYNC)
         packet_flags |= AC_CP_DMA_SYNC;

      assert(size < SI_CPDMA_ALIGNMENT);
      assert(realign_va);

      ac_emit_cp_dma(info, cs, realign_va, realign_va + SI_CPDMA_ALIGNMENT, realign_size, packet_flags);
   }

   if (flags & AC_CP_DMA_PFP_SYNC_ME)
      ac_emit_cp_pfp_sync_me(cs, flags & AC_CP_DMA_PREDICATING);
}
