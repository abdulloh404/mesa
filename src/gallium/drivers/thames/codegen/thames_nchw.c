/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>

#include "thames_codegen.h"
#include "thames_emit.h"
#include "thames_kernel_buffer.h"
#include "thames_nchw_priv.h"

#include "asm/assembler.h"

/*
 * A layout conversion is the transpose of a square block whose edge is the
 * vector width, so its loads and stores are whole vectors on both the NHWC and
 * the NCHW side.  The transpose runs as a network of byte de-interleave
 * permutes on the .C unit, one destination vector each.
 *
 * The block's 32 live vectors do not fit the caller-save vector registers a
 * load or a store can name, so the network is split into two passes -- stages
 * 0 to 2 over aligned groups of eight, stages 3 and 4 over aligned quads --
 * with a scratch block between them, the fewest this register file allows.  A
 * permute reads its operands only from a narrow set of vector registers, so a
 * stage whose operands are in the working slots moves them there first, while
 * the loads write those registers directly.
 *
 * A permute gathers its 64-byte source pair through a byte-index vector held
 * in a control register (CUCR0); the operation loads the ascending ramp that
 * makes it the plain de-interleave into that register once, at its start.
 */

#define NCHW_REG_BRANCH_PREDICATE                 A0
#define NCHW_REG_CHANNEL_BLOCK_COUNTER            A1
#define NCHW_REG_ROW_COUNTER                      A2
#define NCHW_REG_TILE_COUNTER                     A3
#define NCHW_REG_NEXT_IS_LAST                     A5
#define NCHW_REG_STORE_MASK_WIDTH                 A6
#define NCHW_REG_CHANNEL_BLOCK_COUNT              AL1
#define NCHW_REG_ROW_COUNT                        AL2
#define NCHW_REG_TILE_COUNT                       AL3
#define NCHW_REG_SCRATCH_BASE                     D0
#define NCHW_REG_SOURCE_CURSOR                    D1
#define NCHW_REG_DESTINATION_CURSOR0              D2
#define NCHW_REG_DESTINATION_CURSOR1              D3
#define NCHW_REG_DESTINATION_CURSOR2              D4
#define NCHW_REG_DESTINATION_CURSOR3              D5
#define NCHW_REG_SOURCE_TILE_ORIGIN               D6
#define NCHW_REG_DESTINATION_TILE_ORIGIN          D7
#define NCHW_REG_SOURCE_ROW_ORIGIN                D8
#define NCHW_REG_DESTINATION_ROW_ORIGIN           D9
#define NCHW_REG_SOURCE_CHANNEL_BLOCK_ORIGIN      D10
#define NCHW_REG_DESTINATION_CHANNEL_BLOCK_ORIGIN D11
#define NCHW_REG_STORE_MASK                       PREG0
#define NCHW_REG_PERMUTE_CONTROL                  CUCR0
#define NCHW_REG_SLOT0                            VB0
#define NCHW_REG_SLOT1                            VB1
#define NCHW_REG_SLOT2                            VB2
#define NCHW_REG_SLOT3                            VB3
#define NCHW_REG_SLOT4                            VB4
#define NCHW_REG_SLOT5                            VB5
#define NCHW_REG_SLOT6                            VB6
#define NCHW_REG_SLOT7                            VB7
#define NCHW_REG_OPERAND0                         VBM0
#define NCHW_REG_OPERAND1                         VBM1
#define NCHW_REG_OPERAND2                         VBM2
#define NCHW_REG_OPERAND3                         VBM3

struct nchw_constants {
   uint8_t identity_index[NCHW_EDGE];

   uint32_t pad;
   uint32_t nchw;

   uint32_t scratch;
};

#define NCHW_DESTINATION_CURSORS \
   (NCHW_D_BIT(2) | NCHW_D_BIT(3) | NCHW_D_BIT(4) | NCHW_D_BIT(5))

#define NCHW_CONSTANTS_OFFSET(emitter, field) \
   ((uint32_t)((emitter)->constants_slot + offsetof(struct nchw_constants, field)))

#define NCHW_PERMUTE(emitter, op, source0, source1, destination)                                      \
   do {                                                                                               \
      EMIT(op(C2, NCHW_REG_OPERAND##source0, NCHW_REG_OPERAND##source1, NCHW_REG_SLOT##destination)); \
   } while (0)

#define NCHW_MOVE(emitter, src, dst)                            \
   do {                                                         \
      EMIT(VMV(L2, NCHW_REG_SLOT##src, NCHW_REG_OPERAND##dst)); \
   } while (0)

#define NCHW_SWAP(emitter, y0, x0, y1, x1)         \
   do {                                            \
      NCHW_MOVE((emitter), y0, 0);                 \
      NCHW_MOVE((emitter), x0, 1);                 \
      NCHW_MOVE((emitter), y1, 2);                 \
      NCHW_MOVE((emitter), x1, 3);                 \
      NCHW_PERMUTE((emitter), VPERMEEB, 1, 0, y0); \
      NCHW_PERMUTE((emitter), VPERMOOB, 1, 0, x0); \
      NCHW_PERMUTE((emitter), VPERMEEB, 3, 2, y1); \
      NCHW_PERMUTE((emitter), VPERMOOB, 3, 2, x1); \
   } while (0)

static void
emit_source_load(struct thames_emitter *emitter, unsigned dst)
{
   switch (dst) {
   case 0:
      EMIT(VLD32B(D1, NCHW_REG_SOURCE_CURSOR, 0x0u, NCHW_REG_OPERAND0));
      break;
   case 1:
      EMIT(VLD32B(D1, NCHW_REG_SOURCE_CURSOR, 0x0u, NCHW_REG_OPERAND1));
      break;
   case 2:
      EMIT(VLD32B(D1, NCHW_REG_SOURCE_CURSOR, 0x0u, NCHW_REG_OPERAND2));
      break;
   default:
      EMIT(VLD32B(D1, NCHW_REG_SOURCE_CURSOR, 0x0u, NCHW_REG_OPERAND3));
      break;
   }

}

static void
emit_scratch_load(struct thames_emitter *emitter, unsigned dst, unsigned vector)
{
   const uint32_t offset = NCHW_EDGE * vector;

   switch (dst) {
   case 0:
      EMIT(VLD32B(D1, NCHW_REG_SCRATCH_BASE, offset, NCHW_REG_OPERAND0));
      break;
   case 1:
      EMIT(VLD32B(D1, NCHW_REG_SCRATCH_BASE, offset, NCHW_REG_OPERAND1));
      break;
   case 2:
      EMIT(VLD32B(D1, NCHW_REG_SCRATCH_BASE, offset, NCHW_REG_OPERAND2));
      break;
   default:
      EMIT(VLD32B(D1, NCHW_REG_SCRATCH_BASE, offset, NCHW_REG_OPERAND3));
      break;
   }

}

static void
emit_scratch_store(struct thames_emitter *emitter, unsigned vector)
{
   const uint32_t offset = NCHW_EDGE * vector;


   switch (vector % 8u) {
   case 0:
      EMIT(VST32B(D2, NCHW_REG_SLOT0, NCHW_REG_SCRATCH_BASE, offset));
      break;
   case 1:
      EMIT(VST32B(D2, NCHW_REG_SLOT1, NCHW_REG_SCRATCH_BASE, offset));
      break;
   case 2:
      EMIT(VST32B(D2, NCHW_REG_SLOT2, NCHW_REG_SCRATCH_BASE, offset));
      break;
   case 3:
      EMIT(VST32B(D2, NCHW_REG_SLOT3, NCHW_REG_SCRATCH_BASE, offset));
      break;
   case 4:
      EMIT(VST32B(D2, NCHW_REG_SLOT4, NCHW_REG_SCRATCH_BASE, offset));
      break;
   case 5:
      EMIT(VST32B(D2, NCHW_REG_SLOT5, NCHW_REG_SCRATCH_BASE, offset));
      break;
   case 6:
      EMIT(VST32B(D2, NCHW_REG_SLOT6, NCHW_REG_SCRATCH_BASE, offset));
      break;
   default:
      EMIT(VST32B(D2, NCHW_REG_SLOT7, NCHW_REG_SCRATCH_BASE, offset));
      break;
   }
}

static void
emit_result_store(struct thames_emitter *emitter, unsigned member, bool masked)
{
   if (masked) {
      switch (member) {
      case 0:
         EMIT(VSTP32B(D2, NCHW_REG_STORE_MASK, NCHW_REG_SLOT4, NCHW_REG_DESTINATION_CURSOR0, 0x0u));
         break;
      case 1:
         EMIT(VSTP32B(D2, NCHW_REG_STORE_MASK, NCHW_REG_SLOT6, NCHW_REG_DESTINATION_CURSOR1, 0x0u));
         break;
      case 2:
         EMIT(VSTP32B(D2, NCHW_REG_STORE_MASK, NCHW_REG_SLOT5, NCHW_REG_DESTINATION_CURSOR2, 0x0u));
         break;
      default:
         EMIT(VSTP32B(D2, NCHW_REG_STORE_MASK, NCHW_REG_SLOT7, NCHW_REG_DESTINATION_CURSOR3, 0x0u));
         break;
      }
   } else {
      switch (member) {
      case 0:
         EMIT(VST32B(D2, NCHW_REG_SLOT4, NCHW_REG_DESTINATION_CURSOR0, 0x0u));
         break;
      case 1:
         EMIT(VST32B(D2, NCHW_REG_SLOT6, NCHW_REG_DESTINATION_CURSOR1, 0x0u));
         break;
      case 2:
         EMIT(VST32B(D2, NCHW_REG_SLOT5, NCHW_REG_DESTINATION_CURSOR2, 0x0u));
         break;
      default:
         EMIT(VST32B(D2, NCHW_REG_SLOT7, NCHW_REG_DESTINATION_CURSOR3, 0x0u));
         break;
      }
   }
}

static void
emit_cursor_step(struct thames_emitter *emitter, unsigned member, uint32_t step)
{
   switch (member) {
   case 0:
      EMIT(ADDD_I(D1, NCHW_REG_DESTINATION_CURSOR0, step, NCHW_REG_DESTINATION_CURSOR0));
      break;
   case 1:
      EMIT(ADDD_I(D1, NCHW_REG_DESTINATION_CURSOR1, step, NCHW_REG_DESTINATION_CURSOR1));
      break;
   case 2:
      EMIT(ADDD_I(D1, NCHW_REG_DESTINATION_CURSOR2, step, NCHW_REG_DESTINATION_CURSOR2));
      break;
   default:
      EMIT(ADDD_I(D1, NCHW_REG_DESTINATION_CURSOR3, step, NCHW_REG_DESTINATION_CURSOR3));
      break;
   }

}

/*
 * Stages 0 to 2 over one group of eight vectors, whose loads come straight into
 * the permute operands four at a time because that is all the operands there
 * are.  A vector past the tile's data is not loaded and its cursor is not
 * stepped; what the stage reads there ends up in a lane the stores never
 * reach, because the lane a vector lands in is its own index.
 */
static void
emit_group(struct thames_emitter *emitter, const struct thames_nchw *nchw,
           unsigned group)
{
   for (unsigned half = 0; half < 2; half++) {
      for (unsigned i = 0; i < 4; i++) {
         const unsigned vector = 8u * group + 4u * half + i;

         if (vector >= nchw->source.vectors)
            continue;

         emit_source_load(emitter, i);
         EMIT(ADDD_I(D1, NCHW_REG_SOURCE_CURSOR, nchw->source.vector_step, NCHW_REG_SOURCE_CURSOR));
      }

      if (half == 0) {
         NCHW_PERMUTE(emitter, VPERMEEB, 1, 0, 0);
         NCHW_PERMUTE(emitter, VPERMOOB, 1, 0, 1);
         NCHW_PERMUTE(emitter, VPERMEEB, 3, 2, 2);
         NCHW_PERMUTE(emitter, VPERMOOB, 3, 2, 3);
      } else {
         NCHW_PERMUTE(emitter, VPERMEEB, 1, 0, 4);
         NCHW_PERMUTE(emitter, VPERMOOB, 1, 0, 5);
         NCHW_PERMUTE(emitter, VPERMEEB, 3, 2, 6);
         NCHW_PERMUTE(emitter, VPERMOOB, 3, 2, 7);
      }
   }

   NCHW_SWAP(emitter, 0, 2, 1, 3);
   NCHW_SWAP(emitter, 4, 6, 5, 7);

   NCHW_SWAP(emitter, 0, 4, 1, 5);
   NCHW_SWAP(emitter, 2, 6, 3, 7);

   for (unsigned i = 0; i < 8; i++)
      emit_scratch_store(emitter, 8u * group + i);
}

static void
emit_quad_stores(struct thames_emitter *emitter, const struct thames_nchw *nchw,
                 unsigned quad)
{
   for (unsigned member = 0; member < 4; member++) {
      const unsigned vector = quad + 8u * member;

      if (vector >= nchw->destination.vectors)
         continue;

      emit_result_store(emitter, member, nchw->masked);
      emit_cursor_step(emitter, member, nchw->destination.vector_step);
   }
}

/*
 * Stages 3 and 4 over one quad, with the previous quad's stores between this
 * quad's loads and its first permute: that is what covers the load latency,
 * and it is why the stores lag by a quad rather than following the permutes
 * that produced them.  The first quad has none to issue there.
 */
static void
emit_quad(struct thames_emitter *emitter, const struct thames_nchw *nchw,
          unsigned quad)
{
   for (unsigned member = 0; member < 4; member++)
      emit_scratch_load(emitter, member, quad + 8u * member);

   if (quad > 0)
      emit_quad_stores(emitter, nchw, quad - 1u);

   NCHW_PERMUTE(emitter, VPERMEEB, 1, 0, 0);
   NCHW_PERMUTE(emitter, VPERMOOB, 1, 0, 1);
   NCHW_PERMUTE(emitter, VPERMEEB, 3, 2, 2);
   NCHW_PERMUTE(emitter, VPERMOOB, 3, 2, 3);

   NCHW_MOVE(emitter, 0, 0);
   NCHW_MOVE(emitter, 2, 1);
   NCHW_MOVE(emitter, 1, 2);
   NCHW_MOVE(emitter, 3, 3);

   NCHW_PERMUTE(emitter, VPERMEEB, 1, 0, 4);
   NCHW_PERMUTE(emitter, VPERMOOB, 1, 0, 5);
   NCHW_PERMUTE(emitter, VPERMEEB, 3, 2, 6);
   NCHW_PERMUTE(emitter, VPERMOOB, 3, 2, 7);
}

static void
emit_tile(struct thames_emitter *emitter, const struct thames_nchw *nchw)
{
   const unsigned quad_step = 8u * nchw->destination.vector_step;

   EMIT(MV(D1, NCHW_REG_SOURCE_TILE_ORIGIN, NCHW_REG_SOURCE_CURSOR));
   EMIT(ADDD_I(D1, NCHW_REG_DESTINATION_TILE_ORIGIN, 0u * quad_step, NCHW_REG_DESTINATION_CURSOR0));
   EMIT(ADDD_I(D1, NCHW_REG_DESTINATION_TILE_ORIGIN, 1u * quad_step, NCHW_REG_DESTINATION_CURSOR1));
   EMIT(ADDD_I(D1, NCHW_REG_DESTINATION_TILE_ORIGIN, 2u * quad_step, NCHW_REG_DESTINATION_CURSOR2));
   EMIT(ADDD_I(D1, NCHW_REG_DESTINATION_TILE_ORIGIN, 3u * quad_step, NCHW_REG_DESTINATION_CURSOR3));

   for (unsigned group = 0; 8u * group < nchw->source.vectors; group++)
      emit_group(emitter, nchw, group);

   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);

   for (unsigned quad = 0; quad < 8; quad++)
      emit_quad(emitter, nchw, quad);

   emit_quad_stores(emitter, nchw, 7);
}

static void
emit_tile_setup(struct thames_emitter *emitter, const struct thames_address_range *scratch)
{
   THAMES_EMIT_SLOT_ORIGIN(NCHW_CONSTANTS_OFFSET(emitter, scratch), scratch,
                           NCHW_REG_SCRATCH_BASE);
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);

   EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, NCHW_CONSTANTS_OFFSET(emitter, identity_index), NCHW_REG_OPERAND0));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);
   EMIT(MVC(C2, NCHW_REG_OPERAND0, NCHW_REG_PERMUTE_CONTROL));
   thames_emit_nop(emitter, NCHW_DELAY_PERMUTE);
}

static void
emit_nest(struct thames_emitter *emitter, const struct thames_operation *operation)
{
   const struct thames_nchw *nchw = &operation->nchw;
   const struct nchw_side *source = &nchw->source;
   const struct nchw_side *destination = &nchw->destination;
   unsigned channel_block_loop = 0;
   unsigned row_loop = 0;
   unsigned tile_loop = 0;

   EMIT(MVKU32(L1, nchw->channel_blocks, NCHW_REG_CHANNEL_BLOCK_COUNT));
   EMIT(MVKU32(L1, nchw->row_groups, NCHW_REG_ROW_COUNT));
   EMIT(MVKU32(L1, nchw->tiles, NCHW_REG_TILE_COUNT));

   if (nchw->masked) {
      EMIT(MVKU32(L1, source->vectors, NCHW_REG_STORE_MASK_WIDTH));
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);
      EMIT(MASKB_S(S2X, NCHW_REG_STORE_MASK_WIDTH, NCHW_REG_STORE_MASK));
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);
   }

   if (nchw->channel_blocks > 1) {
      EMIT(MVKU32(L1, 0x0u, NCHW_REG_CHANNEL_BLOCK_COUNTER));
      channel_block_loop = thames_emit_position(emitter);
   }

   EMIT(MV(D1, NCHW_REG_SOURCE_CHANNEL_BLOCK_ORIGIN, NCHW_REG_SOURCE_ROW_ORIGIN));
   EMIT(MV(D1, NCHW_REG_DESTINATION_CHANNEL_BLOCK_ORIGIN, NCHW_REG_DESTINATION_ROW_ORIGIN));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);

   if (nchw->row_groups > 1) {
      EMIT(MVKU32(L1, 0x0u, NCHW_REG_ROW_COUNTER));
      row_loop = thames_emit_position(emitter);
   }

   EMIT(MV(D1, NCHW_REG_SOURCE_ROW_ORIGIN, NCHW_REG_SOURCE_TILE_ORIGIN));
   EMIT(MV(D1, NCHW_REG_DESTINATION_ROW_ORIGIN, NCHW_REG_DESTINATION_TILE_ORIGIN));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);

   if (nchw->tiles > 1) {
      EMIT(MVKU32(L1, 0x0u, NCHW_REG_TILE_COUNTER));
      tile_loop = thames_emit_position(emitter);
   }

   emit_tile(emitter, nchw);

   if (nchw->tiles > 1) {
      const unsigned final = nchw_calc_final_step(operation->ifm.width, nchw->tiles);
      const unsigned source_step = NCHW_EDGE * source->pixel_step;
      const unsigned source_final = final * source->pixel_step;
      const unsigned destination_step = NCHW_EDGE * destination->pixel_step;
      const unsigned destination_final = final * destination->pixel_step;

      if (nchw->tile_clamped) {
         EMIT(CMPEQW_I(L1, NCHW_REG_TILE_COUNTER, nchw->tiles - 2u, NCHW_REG_NEXT_IS_LAST));
         thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);
      }

      NCHW_STEP(NCHW_REG_SOURCE_TILE_ORIGIN, 0u, nchw->tile_clamped, source_step, source_final);
      NCHW_STEP(NCHW_REG_DESTINATION_TILE_ORIGIN, 0u, nchw->tile_clamped, destination_step,
                destination_final);
      EMIT(ADDW_I(D1, NCHW_REG_TILE_COUNTER, 0x1u, NCHW_REG_TILE_COUNTER));
      EMIT(CMPGTW(L1, NCHW_REG_TILE_COUNT, NCHW_REG_TILE_COUNTER, NCHW_REG_BRANCH_PREDICATE));
      thames_emit_loop_end(emitter, tile_loop);
   }

   if (nchw->row_groups > 1) {
      EMIT(ADDD_I(D1, NCHW_REG_SOURCE_ROW_ORIGIN, nchw->tile_rows * source->row_step, NCHW_REG_SOURCE_ROW_ORIGIN));
      EMIT(ADDD_I(D1, NCHW_REG_DESTINATION_ROW_ORIGIN, nchw->tile_rows * destination->row_step, NCHW_REG_DESTINATION_ROW_ORIGIN));
      EMIT(ADDW_I(D1, NCHW_REG_ROW_COUNTER, 0x1u, NCHW_REG_ROW_COUNTER));
      EMIT(CMPGTW(L1, NCHW_REG_ROW_COUNT, NCHW_REG_ROW_COUNTER, NCHW_REG_BRANCH_PREDICATE));
      thames_emit_loop_end(emitter, row_loop);
   }

   if (nchw->channel_blocks > 1) {
      const unsigned final =
         nchw_calc_final_step(operation->ifm.channels, nchw->channel_blocks);
      const unsigned source_step = NCHW_EDGE * source->channel_step;
      const unsigned source_final = final * source->channel_step;
      const unsigned destination_step = NCHW_EDGE * destination->channel_step;
      const unsigned destination_final = final * destination->channel_step;

      if (nchw->channel_block_clamped) {
         EMIT(CMPEQW_I(L1, NCHW_REG_CHANNEL_BLOCK_COUNTER, nchw->channel_blocks - 2u, NCHW_REG_NEXT_IS_LAST));
         thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);
      }

      NCHW_STEP(NCHW_REG_SOURCE_CHANNEL_BLOCK_ORIGIN, 0u, nchw->channel_block_clamped, source_step,
                source_final);
      NCHW_STEP(NCHW_REG_DESTINATION_CHANNEL_BLOCK_ORIGIN, 0u, nchw->channel_block_clamped, destination_step,
                destination_final);
      EMIT(ADDW_I(D1, NCHW_REG_CHANNEL_BLOCK_COUNTER, 0x1u, NCHW_REG_CHANNEL_BLOCK_COUNTER));
      EMIT(CMPGTW(L1, NCHW_REG_CHANNEL_BLOCK_COUNT, NCHW_REG_CHANNEL_BLOCK_COUNTER, NCHW_REG_BRANCH_PREDICATE));
      thames_emit_loop_end(emitter, channel_block_loop);
   }
}

static void
emit_nchw(struct thames_emitter *emitter, const struct thames_subgraph *subgraph,
          const struct thames_operation *operation, bool to_nchw,
          const struct thames_tensor *nhwc_tensor,
          const struct thames_tensor *nchw_tensor)
{
   if (to_nchw) {
      THAMES_EMIT_ADDRESS_RANGE_BASE(NCHW_REG_SOURCE_CHANNEL_BLOCK_ORIGIN, &nhwc_tensor->address_range);
      THAMES_EMIT_SLOT_ORIGIN(NCHW_CONSTANTS_OFFSET(emitter, nchw),
                              &nchw_tensor->address_range, NCHW_REG_DESTINATION_CHANNEL_BLOCK_ORIGIN);
   } else {
      THAMES_EMIT_SLOT_ORIGIN(NCHW_CONSTANTS_OFFSET(emitter, nchw),
                              &nchw_tensor->address_range, NCHW_REG_SOURCE_CHANNEL_BLOCK_ORIGIN);
      THAMES_EMIT_ADDRESS_RANGE_BASE(NCHW_REG_DESTINATION_CHANNEL_BLOCK_ORIGIN, &nhwc_tensor->address_range);
   }

   emit_tile_setup(emitter, &subgraph->scratch);
   emit_nest(emitter, operation);
}

static void
build_constants(struct thames_subgraph *subgraph,
                struct thames_operation *operation,
                const struct thames_tensor *nchw_tensor)
{
   struct nchw_constants *constants;
   uint8_t *data;

   operation->constants_size = sizeof(*constants);
   operation->constants_slot = thames_allocate_constants(subgraph, operation->constants_size,
                                                         NCHW_CONSTANTS_ALIGN);

   data = subgraph->constants_data + operation->constants_slot;
   constants = (struct nchw_constants *)data;

   constants->nchw = nchw_tensor->address_range.offset;
   constants->scratch = subgraph->scratch.offset;
   for (unsigned i = 0; i < ARRAY_SIZE(constants->identity_index); i++)
      constants->identity_index[i] = (uint8_t)i;
}

static void
compile_nchw(struct thames_emitter *emitter, struct thames_subgraph *subgraph,
             struct thames_operation *operation, bool to_nchw,
             const struct thames_tensor *nhwc_tensor,
             const struct thames_tensor *nchw_tensor)
{
   build_constants(subgraph, operation, nchw_tensor);

   emitter->constants_slot = operation->constants_slot;
   emit_nchw(emitter, subgraph, operation, to_nchw, nhwc_tensor, nchw_tensor);
}

void
thames_compile_nchw(struct thames_subgraph *subgraph,
                    struct thames_operation *operation,
                    struct thames_kernel_buffer *kernel)
{
   const bool to_nchw = operation->type == THAMES_OPERATION_TYPE_TO_NCHW;
   const struct thames_tensor *nhwc_tensor;
   const struct thames_tensor *nchw_tensor;
   struct thames_emitter emitter = {0};
   unsigned nhwc_idx;
   unsigned nchw_idx;

   if (to_nchw) {
      nhwc_idx = operation->input_idx[0];
      nchw_idx = operation->output_idx;
   } else {
      nhwc_idx = operation->output_idx;
      nchw_idx = operation->input_idx[0];
   }

   nhwc_tensor = thames_find_tensor(subgraph, nhwc_idx);
   nchw_tensor = thames_find_tensor(subgraph, nchw_idx);

   assert(nhwc_tensor && nchw_tensor);
   assert(nchw_tensor->layout == THAMES_LAYOUT_NCHW);
   assert(!thames_tensor_is_host_edge(subgraph, nchw_tensor));
   assert(thames_tensor_is_host_edge(subgraph, nhwc_tensor));

   emitter.buf = kernel;

   if (thames_nchw_is_rgb(operation))
      thames_compile_nchw_rgb(&emitter, subgraph, operation, nhwc_tensor,
                              nchw_tensor);
   else
      compile_nchw(&emitter, subgraph, operation, to_nchw, nhwc_tensor,
                   nchw_tensor);
}
