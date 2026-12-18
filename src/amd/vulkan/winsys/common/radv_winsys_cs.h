/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_WINSYS_CS_H
#define RADV_WINSYS_CS_H

#include "radv_radeon_winsys.h"

struct radv_winsys_ib {
   struct radeon_winsys_bo *bo;
   uint64_t va;
   unsigned cdw;
};

struct radv_winsys_cs {
   struct ac_cmdbuf base;
   struct radeon_winsys *ws;

   struct radeon_winsys_bo *ib_buffer;
   uint8_t *ib_mapped;

   struct radv_winsys_ib *ib_buffers;
   unsigned num_ib_buffers;
   unsigned max_num_ib_buffers;
   unsigned *ib_size_ptr;
   VkResult status;
   struct radv_winsys_cs *chained_to;
   bool chain_ib;
   unsigned chain_ib_size;
   uint64_t chain_ib_va;
   bool is_secondary;

   unsigned hw_ip;

   struct hash_table *annotations;

   /* The header dword of the last CP DMA packet in the command buffer. */
   uint32_t *last_cp_dma_header;
};

static inline struct radv_winsys_cs *
radv_winsys_cs(struct ac_cmdbuf *base)
{
   return (struct radv_winsys_cs *)base;
}

VkResult
radv_winsys_cs_init(struct radv_winsys_cs *cs, struct radeon_winsys *ws, enum amd_ip_type ip_type,
                    bool is_secondary);

void
radv_winsys_cs_destroy(struct radv_winsys_cs *cs);

void
radv_winsys_cs_reset(struct radv_winsys_cs *cs);

void
radv_winsys_cs_grow(struct ac_cmdbuf *cs, size_t min_size);

void
radv_winsys_cs_set_last_cp_dma_header(struct ac_cmdbuf *cs, uint32_t *ib_ptr);

uint32_t *
radv_winsys_cs_get_last_cp_dma_header(struct ac_cmdbuf *cs);

void
radv_winsys_cs_pad(struct ac_cmdbuf *cs, unsigned leave_dw_space);

VkResult
radv_winsys_cs_finalize(struct ac_cmdbuf *cs);

bool
radv_winsys_cs_chain(struct ac_cmdbuf *cs, struct ac_cmdbuf *next_cs, bool pre_ena);

void
radv_winsys_cs_unchain(struct ac_cmdbuf *cs);

void
radv_winsys_cs_execute_secondary(struct radv_winsys_cs *parent, struct radv_winsys_cs *child, bool allow_ib2);

void
radv_winsys_cs_execute_ib(struct ac_cmdbuf *cs, struct radeon_winsys_bo *bo, uint64_t va, uint32_t cdw,
                          bool predicate);

void
radv_winsys_cs_chain_dgc_ib(struct ac_cmdbuf *cs, uint64_t va, uint32_t cdw, uint64_t trailer_va, bool predicate);

bool
radv_winsys_cs_get_cpu_addr(struct radv_winsys_cs *cs, uint64_t addr, void **cpu_addr);

void
radv_winsys_cs_dump(struct ac_cmdbuf *cs, FILE *file, const int *trace_ids, int trace_id_count,
                    enum radv_cs_dump_type type);

void
radv_winsys_cs_annotate(struct ac_cmdbuf *cs, const char *annotation);

#endif /* RADV_WINSYS_CS_H */
