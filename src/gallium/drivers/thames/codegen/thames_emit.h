/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_EMIT_H
#define THAMES_EMIT_H

#include <assert.h>
#include <stdint.h>

#include "util/macros.h"

#include "thames_codegen.h"
#include "thames_kernel_buffer.h"

#include "asm/assembler.h"

#define THAMES_EMIT_DELAY_LOAD 5u
#define THAMES_EMIT_DELAY_ALU  1u

#define THAMES_EMIT_FETCH_PACKET_WORDS 16u

struct thames_emitter {
   struct thames_kernel_buffer *buf;
   struct packet_state packet;
   unsigned constants_slot;
   unsigned copy_cycle_offset;
};

#define EMIT(insn)                                       \
   do {                                                  \
      struct packet_state packet_state = {0};            \
      (insn);                                            \
      thames_emit_slot(emitter, &packet_state.slots[0]); \
   } while (0)

static inline void
thames_emit_slot(struct thames_emitter *emitter, const struct insn_slot *slot)
{
   emitter->packet.slots[emitter->packet.count++] = *slot;

   if (!slot->packet_continue)
      packet_flush(&emitter->packet, emitter->buf);
}

static inline void
thames_emit_nop(struct thames_emitter *emitter, unsigned cycles)
{
   assert(cycles > 0u);

   EMIT(NOP(cycles));
}

static inline unsigned
thames_emit_position(struct thames_emitter *emitter)
{
   return (unsigned)(emitter->buf->cursor - emitter->buf->data);
}

static inline bool
thames_emit_span_fits_fetch_packet(struct thames_emitter *emitter, unsigned distance,
                                   unsigned span)
{
   unsigned start = thames_emit_position(emitter) + distance;
   unsigned end = start + span - 1u;
   unsigned start_packet = start / THAMES_EMIT_FETCH_PACKET_WORDS;
   unsigned end_packet = end / THAMES_EMIT_FETCH_PACKET_WORDS;

   return start_packet == end_packet;
}

static inline void
thames_emit_keep_span_in_fetch_packet(struct thames_emitter *emitter,
                                      unsigned distance, unsigned span)
{
   while (!thames_emit_span_fits_fetch_packet(emitter, distance, span))
      thames_emit_nop(emitter, 1u);
}

#define THAMES_EMIT_DELAY_SLOTS 5u

static inline void
thames_emit_delay_slots(struct thames_emitter *emitter)
{
   for (unsigned i = 0; i < THAMES_EMIT_DELAY_SLOTS; i++)
      thames_emit_nop(emitter, 1u);
}

static inline void
thames_emit_loop_end(struct thames_emitter *emitter, unsigned loop)
{
   EMIT(B_P(PRED(A0), B1, thames_calc_branch_offset(emitter, thames_emit_position(emitter), loop)));
   thames_emit_delay_slots(emitter);
}

static inline void
thames_emit_patch_branch(struct thames_emitter *emitter, unsigned branch, unsigned target)
{
   int32_t words = thames_calc_branch_offset(emitter, branch, target) / 4;

   emitter->buf->data[branch] |= ((uint32_t)words & 0x7FFFFu) << 8;
}

#define THAMES_EMIT_TABLE_ORIGIN(table_slot, reg)               \
   do {                                                         \
      EMIT(LDD(D1, THAMES_REG_PARAMS_BASE, (table_slot), reg)); \
      thames_emit_nop((emitter), THAMES_EMIT_DELAY_LOAD);       \
   } while (0)

#define THAMES_EMIT_SLOT_ORIGIN(offset, address_range, reg)     \
   do {                                                         \
      EMIT(LDUW(D1, THAMES_REG_CONSTANTS_BASE, (offset), reg)); \
      thames_emit_nop((emitter), THAMES_EMIT_DELAY_LOAD);       \
      if (thames_address_range_is_in_l2(address_range))         \
         EMIT(ADDD(D1, reg, THAMES_REG_L2_BASE, reg));          \
      else                                                      \
         EMIT(ADDD(D1, reg, THAMES_REG_IO_BASE, reg));          \
   } while (0)

#define THAMES_EMIT_ADDRESS_RANGE_BASE(reg, address_range)                                          \
   do {                                                                                             \
      switch ((address_range)->region) {                                                            \
      case THAMES_REGION_CONSTANTS:                                                                 \
         EMIT(ADDD_I(D1, THAMES_REG_CONSTANTS_BASE, (address_range)->offset, reg));                 \
         break;                                                                                     \
      case THAMES_REGION_IO:                                                                        \
         EMIT(ADDD_I(D1, THAMES_REG_IO_BASE, (address_range)->offset, reg));                        \
         break;                                                                                     \
      case THAMES_REGION_L2:                                                                        \
         EMIT(ADDD_I(D1, THAMES_REG_L2_BASE, (address_range)->offset, reg));                        \
         break;                                                                                     \
      case THAMES_REGION_AUX:                                                                       \
         EMIT(MVKU32(L1, thames_subgraph_get_aux_address(subgraph, (address_range)->offset), reg)); \
         break;                                                                                     \
      }                                                                                             \
   } while (0)

#endif /* THAMES_EMIT_H */
