/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <string.h>

#include "util/macros.h"

#include "../thames_device.h"
#include "../thames_l2.h"
#include "thames_codegen.h"
#include "thames_emit.h"
#include "thames_kernel_buffer.h"

#include "asm/assembler.h"

#define THAMES_SYSCALL_TRANSFER_GROUP 2u

#define THAMES_SYSCALL_TILE_EVENT 3u

unsigned
thames_allocate_constants(struct thames_subgraph *subgraph, unsigned size,
                          unsigned align)
{
   unsigned start = ALIGN_POT(subgraph->constants_size, align);
   uint8_t *grown = reralloc_size(subgraph, subgraph->constants_data, start + size);

   memset(grown + subgraph->constants_size, 0, start + size - subgraph->constants_size);

   subgraph->constants_data = grown;
   subgraph->constants_size = start + size;

   return start;
}

int32_t
thames_calc_branch_offset(struct thames_emitter *emitter, unsigned branch,
                          unsigned target)
{
   return (int32_t)((int32_t)target - (int32_t)(branch & ~15u)) * 4;
}

static void
emit_stamp(struct thames_emitter *emitter, unsigned offset)
{
   EMIT(MVC(S1, TSC, D0));
   THAMES_EMIT_TABLE_ORIGIN(THAMES_TABLE_STATUS_SLOT, D10);
   EMIT(STD(D1, D0, D10, offset));
}

void
thames_emit_copy_cycle_start(struct thames_emitter *emitter)
{
   EMIT(MVC(S1, TSC, D0));
}

void
thames_emit_copy_cycle_stop(struct thames_emitter *emitter)
{
   EMIT(MVC(S1, TSC, D10));
   EMIT(SUBD(D1, D10, D0, D10));
   THAMES_EMIT_TABLE_ORIGIN(THAMES_TABLE_STATUS_SLOT, D0);
   EMIT(LDD(D1, D0, emitter->copy_cycle_offset, D11));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);
   EMIT(ADDD(D1, D11, D10, D11));
   EMIT(STD(D1, D11, D0, emitter->copy_cycle_offset));
}

static void
emit_system_call(struct thames_emitter *emitter, unsigned number)
{
   EMIT(SYSCALL(B1, number));
   for (unsigned nop = 0; nop < THAMES_EMIT_DELAY_SLOTS; nop++)
      EMIT(NOP(1u));
}

void
thames_emit_tile_event_wait(struct thames_emitter *emitter)
{
   thames_emit_copy_cycle_start(emitter);
   emit_system_call(emitter, THAMES_SYSCALL_TILE_EVENT);
   thames_emit_copy_cycle_stop(emitter);
}

static void
emit_save_frame(struct thames_emitter *emitter)
{
   EMIT(MVC(S1, RP, A0));
   EMIT(ADDD_I(D2, D15, -(int64_t)THAMES_ENTRY_FRAME, D15));
   EMIT(STD(D1, A0, D15, THAMES_RP_SLOT));
   EMIT(STD(D1, A8, D15, THAMES_A8_SLOT));
   EMIT(STD(D1, A9, D15, THAMES_A9_SLOT));
   EMIT(STD(D1, A10, D15, THAMES_A10_SLOT));
   EMIT(STD(D1, A11, D15, THAMES_A11_SLOT));
   EMIT(STD(D1, A12, D15, THAMES_A12_SLOT));
   EMIT(STD(D1, A13, D15, THAMES_A13_SLOT));
   EMIT(STD(D1, A14, D15, THAMES_A14_SLOT));
   EMIT(STD(D1, A15, D15, THAMES_A15_SLOT));
   EMIT(VST32B(D2, VB14, D15, THAMES_VB14_SLOT));
   EMIT(VST32B(D2, VB15, D15, THAMES_VB15_SLOT));
}

static void
emit_restore_frame(struct thames_emitter *emitter)
{
   EMIT(VLD32B(D1, D15, THAMES_VB14_SLOT, VB14));
   EMIT(VLD32B(D1, D15, THAMES_VB15_SLOT, VB15));
   EMIT(LDD(D1, D15, THAMES_A14_SLOT, A14));
   EMIT(LDD(D1, D15, THAMES_A15_SLOT, A15));
   EMIT(LDD(D1, D15, THAMES_A11_SLOT, A11));
   EMIT(LDD(D1, D15, THAMES_A12_SLOT, A12));
   EMIT(LDD(D1, D15, THAMES_A13_SLOT, A13));
   EMIT(LDD(D1, D15, THAMES_A10_SLOT, A10));
   EMIT(LDD(D1, D15, THAMES_A8_SLOT, A8));
   EMIT(LDD(D1, D15, THAMES_A9_SLOT, A9));
   EMIT(LDD(D1, D15, THAMES_RP_SLOT, A0));
   EMIT(NOP(THAMES_EMIT_DELAY_LOAD));
   EMIT(MVC(S1, A0, RP));
   EMIT(ADDD_I(D2, D15, THAMES_ENTRY_FRAME, D15));
}

static void
emit_return_zero(struct thames_emitter *emitter)
{
   EMIT(MVKU32(L1, 0x0u, A4));
   emit_restore_frame(emitter);
   EMIT(RET(B1));
   for (unsigned nop = 0; nop < THAMES_EMIT_DELAY_SLOTS; nop++)
      EMIT(NOP(1u));
}

static void
emit_l2_base(struct thames_emitter *emitter,
             const struct thames_core_info *core_info)
{
   assert(core_info->l2_main_dsp_va <= UINT32_MAX);

   EMIT(MVKU32(L1, (uint32_t)core_info->l2_main_dsp_va, THAMES_REG_L2_BASE));
}

static void
emit_table_bases(struct thames_emitter *emitter)
{
   EMIT(LDD(D1, THAMES_REG_PARAMS_BASE,
            THAMES_TABLE_CONSTANTS_SLOT,
            THAMES_REG_CONSTANTS_BASE));
   EMIT(NOP(THAMES_EMIT_DELAY_LOAD));
   EMIT(LDD(D1, THAMES_REG_PARAMS_BASE,
            THAMES_TABLE_IO_SLOT,
            THAMES_REG_IO_BASE));
   EMIT(NOP(THAMES_EMIT_DELAY_LOAD));
}

static void
emit_epilogue(struct thames_emitter *emitter)
{
   const uint32_t result_offset = offsetof(struct thames_status, result);
   const uint32_t exit_tsc_offset = offsetof(struct thames_status, exit_tsc);

   EMIT(MVKU32(L1, 0x0u, A0));
   THAMES_EMIT_TABLE_ORIGIN(THAMES_TABLE_STATUS_SLOT, D10);
   EMIT(STW(D1, A0, D10, result_offset));
   EMIT(MVC(S1, TSC, D0));
   EMIT(STD(D1, D0, D10, exit_tsc_offset));
   emit_return_zero(emitter);
}

void
thames_compile_graph(struct thames_subgraph *subgraph)
{
   const unsigned entry_offset = offsetof(struct thames_status, entry_tsc);
   const unsigned operations_offset = offsetof(struct thames_status, operations);
   const unsigned end_offset = offsetof(struct thames_status_operation, end_tsc);
   const unsigned copy_offset = offsetof(struct thames_status_operation, copy_cycles);
   struct thames_kernel_buffer *kernel;
   struct thames_emitter emitter = {0};
   unsigned word_count;
   unsigned index = 0;

   kernel = thames_kernel_buffer_new();

   emitter.buf = kernel;

   emit_save_frame(&emitter);

   emit_stamp(&emitter, entry_offset);

   emit_l2_base(&emitter, thames_subgraph_get_core_info(subgraph));

   emit_table_bases(&emitter);

   util_dynarray_foreach (&subgraph->operations, struct thames_operation,
                          operation) {
      unsigned status_offset;

      status_offset = operations_offset + index * (unsigned)sizeof(struct thames_status_operation);
      for (unsigned call = 0; call < operation->group_calls; call++)
         emit_system_call(&emitter, THAMES_SYSCALL_TRANSFER_GROUP);

      switch (operation->type) {
      case THAMES_OPERATION_TYPE_ADD:
         thames_compile_add(subgraph, operation, kernel);
         break;

      case THAMES_OPERATION_TYPE_CONV:
         operation->conv.copy_cycle_offset = status_offset + copy_offset;
         if (operation->conv.depthwise)
            thames_compile_dw(subgraph, operation, kernel);
         else
            thames_compile_conv(subgraph, operation, kernel);
         break;

      case THAMES_OPERATION_TYPE_TO_NCHW:
      case THAMES_OPERATION_TYPE_FROM_NCHW:
         thames_compile_nchw(subgraph, operation, kernel);
         break;
      }

      emit_stamp(&emitter, status_offset + end_offset);
      index++;
   }

   emit_epilogue(&emitter);

   word_count = (unsigned)(kernel->cursor - kernel->data);
   subgraph->kernel_bytes = word_count * sizeof(*kernel->data);
   subgraph->kernel = ralloc_size(subgraph, subgraph->kernel_bytes);
   memcpy(subgraph->kernel, kernel->data, subgraph->kernel_bytes);

   thames_kernel_buffer_free(kernel);
}
