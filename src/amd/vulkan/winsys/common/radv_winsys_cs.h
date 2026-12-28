/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * SPDX-License-Identifier: MIT
 */

/* Winsys-agnostic command stream (IB) management, shared by the amdgpu and WDDM2 winsyses.
 *
 * A winsys using these helpers embeds struct radv_winsys_cs at the start of its CS object and
 * must implement radeon_winsys::cs_domain, cs_add_buffer, cs_finalize and cs_execute_ib.
 */

#ifndef RADV_WINSYS_CS_H
#define RADV_WINSYS_CS_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "radv_radeon_winsys.h"

#include "util/hash_table.h"

#include "ac_debug.h"

struct radv_winsys_bo_list;
struct radv_winsys_bo_log;

struct radv_winsys_ib {
   struct radeon_winsys_bo *bo;
   uint64_t va;
   unsigned cdw;
};

struct radv_winsys_cs {
   struct ac_cmdbuf base;
   struct radeon_winsys *ws;
   const struct radeon_info *info;
   /* Resolves GPU addresses for IB dumps, with radv_winsys_cs_get_addr_info(). */
   ac_debug_addr_callback get_cpu_addr;

   /* The IB currently being recorded, NULL once the CS is finalized. */
   struct radeon_winsys_bo *ib_buffer;
   uint8_t *ib_mapped;

   /* Finalized IBs, in submission order. */
   struct radv_winsys_ib *ib_buffers;
   unsigned num_ib_buffers;
   unsigned max_num_ib_buffers;

   /* With chain_ib, receives the dword count of the current IB on finalize: chain_ib_size for the first IB,
    * otherwise the size dword of the INDIRECT_BUFFER packet that jumps to it. For an IB that follows a DGC IB,
    * that is the size dword in the WRITE_DATA packet that patches the DGC trailer.
    */
   unsigned *ib_size_ptr;
   VkResult status;
   struct radv_winsys_cs *chained_to;
   /* Header of the last CP DMA packet in the current IB, NULL once the IB changes. */
   uint32_t *last_cp_dma_header;
   bool chain_ib;
   /* Dword count and VA of the first IB, used when another CS chains to this one. */
   unsigned chain_ib_size;
   uint64_t chain_ib_va;
   bool is_secondary;

   unsigned hw_ip;

   struct hash_table *annotations;
};

static inline void
radv_winsys_emit_unchecked(struct radv_winsys_cs *cs, uint32_t value)
{
   cs->base.buf[cs->base.cdw++] = value;
}

static inline struct radv_winsys_cs *
radv_winsys_cs(struct ac_cmdbuf *base)
{
   return (struct radv_winsys_cs *)base;
}

static inline void
radv_winsys_cs_set_last_cp_dma_header(struct ac_cmdbuf *_cs, uint32_t *ib_ptr)
{
   radv_winsys_cs(_cs)->last_cp_dma_header = ib_ptr;
}

static inline uint32_t *
radv_winsys_cs_get_last_cp_dma_header(struct ac_cmdbuf *_cs)
{
   return radv_winsys_cs(_cs)->last_cp_dma_header;
}

/* Initializes a zero-allocated CS and allocates its first IB. On failure, frees what it allocated, but not the
 * CS object itself.
 */
VkResult radv_winsys_cs_init(struct radv_winsys_cs *cs, struct radeon_winsys *ws, const struct radeon_info *info,
                             ac_debug_addr_callback get_cpu_addr, enum amd_ip_type ip_type, bool is_secondary);

/* Frees the resources owned by the CS, but not the CS object itself. */
void radv_winsys_cs_destroy(struct radv_winsys_cs *cs);

void radv_winsys_cs_reset(struct radv_winsys_cs *cs);

void radv_winsys_cs_pad(struct ac_cmdbuf *_cs, unsigned leave_dw_space);

void radv_winsys_cs_grow(struct ac_cmdbuf *_cs, size_t min_size);

VkResult radv_winsys_cs_finalize(struct ac_cmdbuf *_cs);

void radv_winsys_cs_unchain(struct ac_cmdbuf *cs);

bool radv_winsys_cs_chain(struct ac_cmdbuf *cs, struct ac_cmdbuf *next_cs, bool pre_ena);

void radv_winsys_cs_execute_secondary(struct radv_winsys_cs *parent, struct radv_winsys_cs *child, bool allow_ib2);

void radv_winsys_cs_execute_ib(struct ac_cmdbuf *_cs, struct radeon_winsys_bo *bo, uint64_t va, const uint32_t cdw,
                               const bool predicate);

void radv_winsys_cs_chain_dgc_ib(struct ac_cmdbuf *_cs, uint64_t va, uint32_t cdw, uint64_t trailer_va,
                                 const bool predicate);

/* Resolves addr for IB dumps, for the get_cpu_addr callback of a winsys. An address that the BO log records as
 * destroyed is a use after free. Otherwise, addr is looked up in the IBs of the CS and of the CS objects it is
 * chained to, then in global_bo_list. With all_bos, global_bo_list holds every BO, so other addresses are invalid.
 */
void radv_winsys_cs_get_addr_info(struct radv_winsys_cs *cs, struct radv_winsys_bo_log *log,
                                  struct radv_winsys_bo_list *global_bo_list, bool all_bos, uint64_t addr,
                                  struct ac_addr_info *info);

void radv_winsys_cs_dump(struct ac_cmdbuf *_cs, FILE *file, const int *trace_ids, int trace_id_count,
                         enum radv_cs_dump_type type);

void radv_winsys_cs_annotate(struct ac_cmdbuf *_cs, const char *annotation);

#endif /* RADV_WINSYS_CS_H */
