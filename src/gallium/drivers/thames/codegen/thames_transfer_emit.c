/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>

#include "../thames_device.h"
#include "../thames_ml.h"
#include "../thames_transfer.h"
#include "thames_codegen.h"
#include "thames_emit.h"

#include "asm/assembler.h"

#define TRANSFER_REG_WAIT_ADDRESS D1
#define TRANSFER_REG_WAIT_STATUS  A1
#define TRANSFER_REG_WAIT_HELD    A2
#define TRANSFER_REG_WAIT_QUEUED  A3

#define TRANSFER_REG_TRIGGER_ADDRESS D1
#define TRANSFER_REG_TRIGGER_GLOBAL0 A1

void
thames_transfer_emit_trigger(struct thames_emitter *emitter,
                             const struct thames_subgraph *subgraph,
                             unsigned channel)
{
   const uint64_t trigger_address =
      thames_transfer_get_trigger_address(subgraph, channel);

   assert(trigger_address <= UINT32_MAX);

   EMIT(MVKU32(L1, (uint32_t)trigger_address, TRANSFER_REG_TRIGGER_ADDRESS));
   EMIT(MVKU32(L1, 0x1u, TRANSFER_REG_TRIGGER_GLOBAL0));
   EMIT(STD(D1, TRANSFER_REG_TRIGGER_GLOBAL0, TRANSFER_REG_TRIGGER_ADDRESS,
            0x0u));
}

void
thames_transfer_emit_wait(struct thames_emitter *emitter,
                          const struct thames_subgraph *subgraph,
                          unsigned channel, unsigned queued_behind)
{
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   const uint64_t status_address =
      thames_transfer_get_status_address(subgraph, channel);
   unsigned loop;

   assert(status_address <= UINT32_MAX);
   assert(queued_behind < core_info->dru_queue_depth);

   EMIT(MVKU32(L1, (uint32_t)status_address, TRANSFER_REG_WAIT_ADDRESS));

   thames_emit_copy_cycle_start(emitter);

   loop = thames_emit_position(emitter);
   EMIT(LDD(D1, TRANSFER_REG_WAIT_ADDRESS, 0x0u, TRANSFER_REG_WAIT_STATUS));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);
   EMIT(SHLD_I(L1, TRANSFER_REG_WAIT_STATUS, 40u, TRANSFER_REG_WAIT_HELD));
   EMIT(SHLD_I(L1, TRANSFER_REG_WAIT_STATUS, 32u, TRANSFER_REG_WAIT_QUEUED));
   EMIT(SHRUD_I(L1, TRANSFER_REG_WAIT_HELD, 56u, TRANSFER_REG_WAIT_HELD));
   EMIT(SHRUD_I(L1, TRANSFER_REG_WAIT_QUEUED, 56u, TRANSFER_REG_WAIT_QUEUED));
   EMIT(ADDD(L1, TRANSFER_REG_WAIT_HELD, TRANSFER_REG_WAIT_QUEUED,
             TRANSFER_REG_WAIT_HELD));
   EMIT(CMPGTW_I(L1, TRANSFER_REG_WAIT_HELD, queued_behind, A0));
   thames_emit_loop_end(emitter, loop);

   thames_emit_copy_cycle_stop(emitter);
}
