/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * based on amdgpu winsys.
 * Copyright © 2011 Marek Olšák <maraeo@gmail.com>
 * Copyright © 2015 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_WINSYS_BO_H
#define RADV_WINSYS_BO_H

#include <vulkan/vulkan_core.h>

#include "radv_radeon_winsys.h"

#include "util/list.h"
#include "util/rwlock.h"

struct radv_winsys_bo_list {
   struct radeon_winsys_bo **bos;
   uint32_t count;
   uint32_t capacity;
   struct u_rwlock lock;
};

struct radv_winsys_bo_log_entry {
   struct list_head list;
   uint64_t va;
   uint64_t size;
   uint64_t timestamp; /* CPU timestamp */
   uint64_t mapped_va;
   uint8_t is_virtual : 1;
   uint8_t destroyed : 1;
   uint8_t virtual_mapping : 1;
};

struct radv_winsys_bo_log {
   struct u_rwlock lock;
   struct list_head list;
   bool keep_log;
   FILE *history_logfile;
};

void
radv_winsys_bo_list_init(struct radv_winsys_bo_list *list);

void
radv_winsys_bo_list_destroy(struct radv_winsys_bo_list *list);

VkResult
radv_winsys_bo_list_add(struct radv_winsys_bo_list *list, struct radeon_winsys_bo *bo);

void
radv_winsys_bo_list_del(struct radv_winsys_bo_list *list, struct radeon_winsys_bo *bo);

bool
radv_winsys_bo_list_get_cpu_addr(struct radv_winsys_bo_list *list, struct radeon_winsys *ws,
                                 uint64_t addr, void **cpu_addr);

void
radv_winsys_dump_bo_ranges(struct radv_winsys_bo_list *list, FILE *file);

void
radv_winsys_bo_log_init(struct radv_winsys_bo_log *log, bool keep_log, bool dump_bo_history);

void
radv_winsys_bo_log_destroy(struct radv_winsys_bo_log *log);

void
radv_winsys_log_bo(struct radv_winsys_bo_log *log, struct radeon_winsys_bo *bo, bool destroyed);

void
radv_winsys_log_va_op(struct radv_winsys_bo_log *log, struct radeon_winsys_bo *bo,
                      uint64_t offset, uint64_t size, uint64_t virtual_va);

bool
radv_winsys_bo_log_find(struct radv_winsys_bo_log *log, uint64_t addr, bool *destroyed);

void
radv_winsys_dump_bo_log(struct radv_winsys_bo_log *log, FILE *file);

#endif /* RADV_WINSYS_BO_H */
