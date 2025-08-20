/*
 * Copyright © 2024 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */

#pragma once

struct nvk_process_cmd_push {
   uint64_t in_addr;
   uint64_t out_addr;
   uint64_t qmd_pool_addr;
   uint64_t count_addr;
   uint32_t max_seq_count;
   uint32_t ies_stride;
   uint64_t ies_addr;
   uint64_t root_addr;
};
