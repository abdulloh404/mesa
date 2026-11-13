/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 */

#include "mtl_icb.h"

mtl_indirect_command_buffer *
mtl_new_icb(mtl_device *device, uint32_t max_count)
{
   return NULL;
}

uint64_t
mtl_icb_resource_id(mtl_indirect_command_buffer *icb)
{
   return 0u;
}

void
mtl_render_execute_icb_indirect(mtl_render_encoder *encoder,
                                mtl_indirect_command_buffer *icb,
                                uint64_t range_addr)
{
}
