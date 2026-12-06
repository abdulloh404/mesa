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

/* Winsys-agnostic BO tracking: the global BO list, and the BO log of RADV_DEBUG=hang and bo_history. */

#ifndef RADV_WINSYS_BO_H
#define RADV_WINSYS_BO_H

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "radv_radeon_winsys.h"

#include "util/list.h"
#include "util/macros.h"
#include "util/os_time.h"
#include "util/rwlock.h"

/* A list of BOs, such as the BOs amdgpu adds to every submission. With RADV_DEBUG=allbos, it holds every BO,
 * which resolves GPU addresses in IB dumps and gives the BO VA ranges.
 */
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
   uint64_t mapped_va; /* for virtual mappings, the address mapped at va, 0 for an unmap */
   uint8_t is_virtual : 1;
   uint8_t destroyed : 1;
   uint8_t virtual_mapping : 1;
};

/* Log of BO creations and destructions, used to detect use-after-free in hang dumps. */
struct radv_winsys_bo_log {
   struct u_rwlock lock;
   struct list_head list;
   bool keep_log;
   FILE *history_logfile;
};

static inline uint64_t
radv_winsys_canonicalize_va(uint64_t va)
{
   /* Would be less hardcoded to use addr32_hi (0xffff8000) to generate a mask,
    * but there are confusing differences between page fault reports from kernel where
    * it seems to report the top 48 bits, where addr32_hi has 47-bits. */
   return va & ((1ull << 48) - 1);
}

void radv_winsys_bo_list_init(struct radv_winsys_bo_list *list);

void radv_winsys_bo_list_destroy(struct radv_winsys_bo_list *list);

VkResult radv_winsys_bo_list_add(struct radv_winsys_bo_list *list, struct radeon_winsys_bo *bo);

void radv_winsys_bo_list_del(struct radv_winsys_bo_list *list, struct radeon_winsys_bo *bo);

/* Finds a listed BO containing addr. If it can be mapped, returns the CPU address of addr in *cpu_addr
 * and leaves the BO mapped. Returns false if there is no such BO.
 */
bool radv_winsys_bo_list_get_cpu_addr(struct radv_winsys_bo_list *list, struct radeon_winsys *ws, uint64_t addr,
                                      void **cpu_addr);

void radv_winsys_dump_bo_ranges(struct radv_winsys_bo_list *list, FILE *file);

void radv_winsys_bo_log_init(struct radv_winsys_bo_log *log, bool keep_log, bool dump_history);

void radv_winsys_bo_log_destroy(struct radv_winsys_bo_log *log);

void radv_winsys_log_bo(struct radv_winsys_bo_log *log, struct radeon_winsys_bo *bo, bool destroyed);

/* Logs a virtual mapping of [va, va + size) to mapped_va, or an unmap if mapped_va is 0. */
void radv_winsys_log_va_op(struct radv_winsys_bo_log *log, uint64_t va, uint64_t size, uint64_t mapped_va);

/* Looks up the most recent log entry containing addr and returns in *destroyed (if not NULL)
 * whether it records a destruction. Returns false if there is no such entry.
 */
bool radv_winsys_bo_log_find(struct radv_winsys_bo_log *log, uint64_t addr, bool *destroyed);

void radv_winsys_dump_bo_log(struct radv_winsys_bo_log *log, FILE *file);

#endif /* RADV_WINSYS_BO_H */
