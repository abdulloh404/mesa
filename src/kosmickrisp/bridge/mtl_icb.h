/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 */

#ifndef MTL_ICB_H
#define MTL_ICB_H 1

#include "mtl_types.h"

#include <inttypes.h>


/* Draw and indexed-draw commands that inherit the pipeline and render state
 * but set their own buffers (root, samplers and per-draw data at 0..2). */
mtl_indirect_command_buffer *mtl_new_icb(mtl_device *device,
                                         uint32_t max_count);

uint64_t mtl_icb_resource_id(mtl_indirect_command_buffer *icb);

/* Runs the range of commands that the MTLIndirectCommandBufferExecutionRange
 * at range_addr describes */
void mtl_render_execute_icb_indirect(mtl_render_encoder *encoder,
                                     mtl_indirect_command_buffer *icb,
                                     uint64_t range_addr);

#endif /* MTL_ICB_H */
