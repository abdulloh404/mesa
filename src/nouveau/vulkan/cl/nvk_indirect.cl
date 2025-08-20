/*
 * Copyright © 2024 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */

#include "compiler/libcl/libcl_vk.h"
#include "nvk_indirect.h"
#include "nvk_push_constants.h"

void
nvk_init_indirect_commands()
{
   struct nvk_process_cmd_push params;
   load_push_constants(&params, sizeof(params));

   /* Initialize the QMD allocator to 1 * QMD_ALIGN so that the QMDs we
    * allocate don't stomp the allocator.
    */
   global uint32_t *qmd_pool_addr = (global uint32_t *)params.qmd_pool_addr;
   *qmd_pool_addr = 1;
}
