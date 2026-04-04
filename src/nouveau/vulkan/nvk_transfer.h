/*
 * Copyright 2026 Valve Corporation
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "nv_push.h"

uint32_t nvk_transfer_fill_memory_dw_count(uint64_t fill_size);
void nvk_transfer_fill_memory(struct nv_push *p, uint64_t gpu_addr,
                              uint32_t value, uint64_t size, bool flush_enable);

uint32_t nvk_transfer_copy_memory_dw_count(uint64_t copy_size);
void nvk_transfer_copy_memory(struct nv_push *p, uint64_t dst_addr,
                              uint64_t src_addr, uint64_t size,
                              bool flush_enable);

inline static bool
nvk_transfer_can_do_inline_copy(uint8_t subc_mask)
{
   /* This is only valid if we have access to gfx or compute */
   const uint8_t i2m_mask = BITFIELD_BIT(SUBC_NV9097) |
                            BITFIELD_BIT(SUBC_NV90C0) |
                            BITFIELD_BIT(SUBC_NVA140);

   return subc_mask & i2m_mask;
}

uint32_t nvk_transfer_upload_inline_memory_dw_count(uint64_t copy_size);

/** Perform a inline to memory copy.
 *
 * NOTE: This is not availaible on async CE engines and is affected by
 * RENDER_OVERRIDE.
 */
void nvk_transfer_upload_inline_memory(struct nv_push *p, uint8_t subc,
                                       uint64_t gpu_addr, const void *data,
                                       uint64_t size, bool flush_enable);
