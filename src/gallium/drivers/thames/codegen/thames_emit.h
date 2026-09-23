/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_EMIT_H
#define THAMES_EMIT_H

#include <assert.h>
#include <stdint.h>

#include "thames_codegen.h"
#include "thames_kernel_buffer.h"

#include "asm/assembler.h"

#define THAMES_EMIT_DELAY_LOAD 5u

struct thames_emitter {
   struct thames_kernel_buffer *buf;
   struct packet_state packet;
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

#define THAMES_EMIT_DELAY_SLOTS 5u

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

#endif /* THAMES_EMIT_H */
