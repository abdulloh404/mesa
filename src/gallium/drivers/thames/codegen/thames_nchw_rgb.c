/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>

#include "thames_codegen.h"
#include "thames_emit.h"
#include "thames_nchw_priv.h"

#include "asm/assembler.h"

/*
 * Alternative kernel for layout conversion, taken when the NHWC tensor has
 * few enough channels that the tile would fill that many of the block's
 * thirty-two destination vectors and pay for all thirty-two.
 *
 * NCHW_EDGE pixels of C channels are exactly C vectors, so a tile -- one
 * vector of every plane -- is C loads in and C stores out with nothing ragged
 * in the channel direction.  Destination lane j of plane p wants source byte
 * C*j + p, which lies in source vector k = (C*j + p) / NCHW_EDGE, so one
 * three-operand VPERM per (plane, source vector) pair produces every lane of a
 * plane that that vector owns; that form takes its control from a register, so
 * all C*C controls stay live at once.
 *
 * The merge uses only control bytes that name a real lane; the lanes a vector
 * does not own hold a don't-care that a select discards.  The runs are
 * contiguous and ascend with k, so the merge folds from the last vector down
 * to the first under one prefix mask per boundary, C-1 selects a plane.
 *
 * A select reads its two sources in one instruction, so a plane's accumulator
 * and the permute result being folded into it are two registers.  The result
 * sits in VBL so the select's source field does not silently name the
 * accumulator twice.
 */

#define NCHW_RGB_REG_BRANCH_PREDICATE       A0
#define NCHW_RGB_REG_ROW_COUNTER            A1
#define NCHW_RGB_REG_TILE_COUNTER           A2
#define NCHW_RGB_REG_NEXT_IS_LAST           A5
#define NCHW_RGB_REG_ROW_COUNT              AL1
#define NCHW_RGB_REG_TILE_COUNT             AL2
#define NCHW_RGB_REG_SOURCE_CURSOR          D1
#define NCHW_RGB_REG_PLANE_CURSOR0          D2
#define NCHW_RGB_REG_PLANE_CURSOR1          D3
#define NCHW_RGB_REG_PLANE_CURSOR2          D4
#define NCHW_RGB_REG_SOURCE_ROW_ORIGIN      D6
#define NCHW_RGB_REG_DESTINATION_ROW_ORIGIN D7
#define NCHW_RGB_REG_SOURCE_ORIGIN          D10
#define NCHW_RGB_REG_DESTINATION_ORIGIN     D11
#define NCHW_RGB_REG_PREFIX_MASK0           P0
#define NCHW_RGB_REG_PREFIX_MASK1           P1
#define NCHW_RGB_REG_PREFIX_MASK2           P2
#define NCHW_RGB_REG_PREFIX_MASK3           P3
#define NCHW_RGB_REG_PERMUTE_CONTROL0       VB0
#define NCHW_RGB_REG_PERMUTE_CONTROL1       VB1
#define NCHW_RGB_REG_PERMUTE_CONTROL2       VB2
#define NCHW_RGB_REG_PERMUTE_CONTROL3       VB3
#define NCHW_RGB_REG_PERMUTE_CONTROL4       VB4
#define NCHW_RGB_REG_PERMUTE_CONTROL5       VB5
#define NCHW_RGB_REG_PERMUTE_CONTROL6       VB6
#define NCHW_RGB_REG_PERMUTE_CONTROL7       VB7
#define NCHW_RGB_REG_PERMUTE_CONTROL8       VB8
#define NCHW_RGB_REG_PLANE_ACCUMULATOR0     VB9
#define NCHW_RGB_REG_PLANE_ACCUMULATOR1     VB10
#define NCHW_RGB_REG_PLANE_ACCUMULATOR2     VB11
#define NCHW_RGB_REG_PERMUTE_RESULT0        VBL0
#define NCHW_RGB_REG_PERMUTE_RESULT1        VBL1
#define NCHW_RGB_REG_PERMUTE_RESULT2        VBL2
#define NCHW_RGB_REG_SOURCE_VECTOR0         VBM0
#define NCHW_RGB_REG_SOURCE_VECTOR1         VBM1
#define NCHW_RGB_REG_SOURCE_VECTOR2         VBM2

struct nchw_rgb_constants {
   uint8_t index[NCHW_RGB_CHANNELS][NCHW_RGB_CHANNELS][NCHW_EDGE];

   uint32_t pad;
   uint32_t nchw;
};

#define NCHW_RGB_CONSTANTS_OFFSET(emitter, field) \
   ((uint32_t)((emitter)->constants_slot +        \
               offsetof(struct nchw_rgb_constants, field)))

static void
build_gather_index(struct nchw_rgb_constants *constants, unsigned channels)
{
   assert(channels <= NCHW_RGB_CHANNELS);

   for (unsigned plane = 0; plane < channels; plane++) {
      for (unsigned lane = 0; lane < NCHW_EDGE; lane++) {
         const unsigned byte = channels * lane + plane;

         constants->index[plane][byte / NCHW_EDGE][lane] = byte % NCHW_EDGE;
      }
   }
}

static void
emit_rgb_control_load(struct thames_emitter *emitter, unsigned control)
{
   const uint32_t index_offset = NCHW_RGB_CONSTANTS_OFFSET(emitter, index);
   const uint32_t offset = index_offset + NCHW_EDGE * control;

   switch (control) {
   case 0:
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, offset, NCHW_RGB_REG_PERMUTE_CONTROL0));
      break;
   case 1:
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, offset, NCHW_RGB_REG_PERMUTE_CONTROL1));
      break;
   case 2:
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, offset, NCHW_RGB_REG_PERMUTE_CONTROL2));
      break;
   case 3:
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, offset, NCHW_RGB_REG_PERMUTE_CONTROL3));
      break;
   case 4:
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, offset, NCHW_RGB_REG_PERMUTE_CONTROL4));
      break;
   case 5:
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, offset, NCHW_RGB_REG_PERMUTE_CONTROL5));
      break;
   case 6:
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, offset, NCHW_RGB_REG_PERMUTE_CONTROL6));
      break;
   case 7:
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, offset, NCHW_RGB_REG_PERMUTE_CONTROL7));
      break;
   default:
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE, offset, NCHW_RGB_REG_PERMUTE_CONTROL8));
      break;
   }

}

static void
emit_rgb_setup(struct thames_emitter *emitter,
               const struct thames_operation *operation)
{
   const struct thames_nchw *nchw = &operation->nchw;

   for (unsigned plane = 0; plane < operation->ifm.channels; plane++)
      for (unsigned vector = 0; vector < operation->ifm.channels; vector++)
         emit_rgb_control_load(emitter, NCHW_RGB_CHANNELS * plane + vector);

   for (unsigned mask = 0; mask < nchw->masks; mask++) {
      assert(nchw->mask_width[mask] <= NCHW_EDGE);
      EMIT(MASKB_IMM(nchw->mask_width[mask], mask));
   }

   thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);
}

static void
emit_rgb_source_load(struct thames_emitter *emitter, unsigned vector)
{
   const uint32_t offset = NCHW_EDGE * vector;


   switch (vector) {
   case 0:
      EMIT(VLD32B(D1, NCHW_RGB_REG_SOURCE_CURSOR, offset, NCHW_RGB_REG_SOURCE_VECTOR0));
      break;
   case 1:
      EMIT(VLD32B(D1, NCHW_RGB_REG_SOURCE_CURSOR, offset, NCHW_RGB_REG_SOURCE_VECTOR1));
      break;
   default:
      EMIT(VLD32B(D1, NCHW_RGB_REG_SOURCE_CURSOR, offset, NCHW_RGB_REG_SOURCE_VECTOR2));
      break;
   }

}

static void
emit_rgb_permute_acc(struct thames_emitter *emitter, unsigned plane,
                     unsigned vector)
{
   const unsigned control = NCHW_RGB_CHANNELS * plane + vector;


   switch (control) {
   case 0:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL0, NCHW_RGB_REG_SOURCE_VECTOR0, NCHW_RGB_REG_PLANE_ACCUMULATOR0));
      break;
   case 1:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL1, NCHW_RGB_REG_SOURCE_VECTOR1, NCHW_RGB_REG_PLANE_ACCUMULATOR0));
      break;
   case 2:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL2, NCHW_RGB_REG_SOURCE_VECTOR2, NCHW_RGB_REG_PLANE_ACCUMULATOR0));
      break;
   case 3:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL3, NCHW_RGB_REG_SOURCE_VECTOR0, NCHW_RGB_REG_PLANE_ACCUMULATOR1));
      break;
   case 4:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL4, NCHW_RGB_REG_SOURCE_VECTOR1, NCHW_RGB_REG_PLANE_ACCUMULATOR1));
      break;
   case 5:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL5, NCHW_RGB_REG_SOURCE_VECTOR2, NCHW_RGB_REG_PLANE_ACCUMULATOR1));
      break;
   case 6:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL6, NCHW_RGB_REG_SOURCE_VECTOR0, NCHW_RGB_REG_PLANE_ACCUMULATOR2));
      break;
   case 7:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL7, NCHW_RGB_REG_SOURCE_VECTOR1, NCHW_RGB_REG_PLANE_ACCUMULATOR2));
      break;
   default:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL8, NCHW_RGB_REG_SOURCE_VECTOR2, NCHW_RGB_REG_PLANE_ACCUMULATOR2));
      break;
   }

}

static void
emit_rgb_permute_fresh(struct thames_emitter *emitter, unsigned plane,
                       unsigned vector)
{
   const unsigned control = NCHW_RGB_CHANNELS * plane + vector;


   switch (control) {
   case 0:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL0, NCHW_RGB_REG_SOURCE_VECTOR0, NCHW_RGB_REG_PERMUTE_RESULT0));
      break;
   case 1:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL1, NCHW_RGB_REG_SOURCE_VECTOR1, NCHW_RGB_REG_PERMUTE_RESULT0));
      break;
   case 2:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL2, NCHW_RGB_REG_SOURCE_VECTOR2, NCHW_RGB_REG_PERMUTE_RESULT0));
      break;
   case 3:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL3, NCHW_RGB_REG_SOURCE_VECTOR0, NCHW_RGB_REG_PERMUTE_RESULT1));
      break;
   case 4:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL4, NCHW_RGB_REG_SOURCE_VECTOR1, NCHW_RGB_REG_PERMUTE_RESULT1));
      break;
   case 5:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL5, NCHW_RGB_REG_SOURCE_VECTOR2, NCHW_RGB_REG_PERMUTE_RESULT1));
      break;
   case 6:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL6, NCHW_RGB_REG_SOURCE_VECTOR0, NCHW_RGB_REG_PERMUTE_RESULT2));
      break;
   case 7:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL7, NCHW_RGB_REG_SOURCE_VECTOR1, NCHW_RGB_REG_PERMUTE_RESULT2));
      break;
   default:
      EMIT(VPERM(C2, NCHW_RGB_REG_PERMUTE_CONTROL8, NCHW_RGB_REG_SOURCE_VECTOR2, NCHW_RGB_REG_PERMUTE_RESULT2));
      break;
   }

}

static void
emit_rgb_select(struct thames_emitter *emitter, unsigned plane,
                unsigned mask)
{
   switch (NCHW_RGB_MASKS * plane + mask) {
   case 0:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK0, NCHW_RGB_REG_PERMUTE_RESULT0, NCHW_RGB_REG_PLANE_ACCUMULATOR0, NCHW_RGB_REG_PLANE_ACCUMULATOR0));
      break;
   case 1:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK1, NCHW_RGB_REG_PERMUTE_RESULT0, NCHW_RGB_REG_PLANE_ACCUMULATOR0, NCHW_RGB_REG_PLANE_ACCUMULATOR0));
      break;
   case 2:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK2, NCHW_RGB_REG_PERMUTE_RESULT0, NCHW_RGB_REG_PLANE_ACCUMULATOR0, NCHW_RGB_REG_PLANE_ACCUMULATOR0));
      break;
   case 3:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK3, NCHW_RGB_REG_PERMUTE_RESULT0, NCHW_RGB_REG_PLANE_ACCUMULATOR0, NCHW_RGB_REG_PLANE_ACCUMULATOR0));
      break;
   case 4:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK0, NCHW_RGB_REG_PERMUTE_RESULT1, NCHW_RGB_REG_PLANE_ACCUMULATOR1, NCHW_RGB_REG_PLANE_ACCUMULATOR1));
      break;
   case 5:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK1, NCHW_RGB_REG_PERMUTE_RESULT1, NCHW_RGB_REG_PLANE_ACCUMULATOR1, NCHW_RGB_REG_PLANE_ACCUMULATOR1));
      break;
   case 6:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK2, NCHW_RGB_REG_PERMUTE_RESULT1, NCHW_RGB_REG_PLANE_ACCUMULATOR1, NCHW_RGB_REG_PLANE_ACCUMULATOR1));
      break;
   case 7:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK3, NCHW_RGB_REG_PERMUTE_RESULT1, NCHW_RGB_REG_PLANE_ACCUMULATOR1, NCHW_RGB_REG_PLANE_ACCUMULATOR1));
      break;
   case 8:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK0, NCHW_RGB_REG_PERMUTE_RESULT2, NCHW_RGB_REG_PLANE_ACCUMULATOR2, NCHW_RGB_REG_PLANE_ACCUMULATOR2));
      break;
   case 9:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK1, NCHW_RGB_REG_PERMUTE_RESULT2, NCHW_RGB_REG_PLANE_ACCUMULATOR2, NCHW_RGB_REG_PLANE_ACCUMULATOR2));
      break;
   case 10:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK2, NCHW_RGB_REG_PERMUTE_RESULT2, NCHW_RGB_REG_PLANE_ACCUMULATOR2, NCHW_RGB_REG_PLANE_ACCUMULATOR2));
      break;
   default:
      EMIT(VSEL(NCHW_RGB_REG_PREFIX_MASK3, NCHW_RGB_REG_PERMUTE_RESULT2, NCHW_RGB_REG_PLANE_ACCUMULATOR2, NCHW_RGB_REG_PLANE_ACCUMULATOR2));
      break;
   }

}

static void
emit_rgb_store(struct thames_emitter *emitter, unsigned plane)
{
   switch (plane) {
   case 0:
      EMIT(VST32B(D2, NCHW_RGB_REG_PLANE_ACCUMULATOR0, NCHW_RGB_REG_PLANE_CURSOR0, 0x0u));
      break;
   case 1:
      EMIT(VST32B(D2, NCHW_RGB_REG_PLANE_ACCUMULATOR1, NCHW_RGB_REG_PLANE_CURSOR1, 0x0u));
      break;
   default:
      EMIT(VST32B(D2, NCHW_RGB_REG_PLANE_ACCUMULATOR2, NCHW_RGB_REG_PLANE_CURSOR2, 0x0u));
      break;
   }
}

static void
emit_rgb_cursors(struct thames_emitter *emitter,
                 const struct thames_operation *operation)
{
   const struct thames_nchw *nchw = &operation->nchw;
   const unsigned source_step = NCHW_EDGE * operation->ifm.channels;
   const unsigned source_final = nchw->final * operation->ifm.channels;

   if (nchw->tile_clamped) {
      EMIT(CMPEQW_I(L1, NCHW_RGB_REG_TILE_COUNTER, nchw->tiles - 2u, NCHW_RGB_REG_NEXT_IS_LAST));
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);
   }

   NCHW_STEP(NCHW_RGB_REG_SOURCE_CURSOR, NCHW_D_BIT(1), nchw->tile_clamped, source_step,
             source_final);

   for (unsigned plane = 0; plane < operation->ifm.channels; plane++) {
      switch (plane) {
      case 0:
         NCHW_STEP(NCHW_RGB_REG_PLANE_CURSOR0, NCHW_D_BIT(2), nchw->tile_clamped, NCHW_EDGE,
                   nchw->final);
         break;
      case 1:
         NCHW_STEP(NCHW_RGB_REG_PLANE_CURSOR1, NCHW_D_BIT(3), nchw->tile_clamped, NCHW_EDGE,
                   nchw->final);
         break;
      default:
         NCHW_STEP(NCHW_RGB_REG_PLANE_CURSOR2, NCHW_D_BIT(4), nchw->tile_clamped, NCHW_EDGE,
                   nchw->final);
         break;
      }
   }
}

static void
emit_rgb_tile(struct thames_emitter *emitter, const struct thames_operation *operation)
{
   const struct thames_nchw *nchw = &operation->nchw;
   const unsigned last = operation->ifm.channels - 1u;

   for (unsigned i = 0; i < operation->ifm.channels; i++) {
      const unsigned vector = last - i;

      emit_rgb_source_load(emitter, vector);
   }

   for (unsigned plane = 0; plane < operation->ifm.channels; plane++)
      emit_rgb_permute_acc(emitter, plane, last);

   for (unsigned i = 1; i < operation->ifm.channels; i++) {
      const unsigned vector = last - i;

      for (unsigned plane = 0; plane < operation->ifm.channels; plane++)
         emit_rgb_permute_fresh(emitter, plane, vector);

      for (unsigned plane = 0; plane < operation->ifm.channels; plane++)
         emit_rgb_select(emitter, plane, nchw->mask[plane][vector]);
   }

   for (unsigned plane = 0; plane < operation->ifm.channels; plane++)
      emit_rgb_store(emitter, plane);
}

static void
emit_rgb_nest(struct thames_emitter *emitter,
              const struct thames_operation *operation)
{
   const struct thames_nchw *nchw = &operation->nchw;
   unsigned row_loop = 0;
   unsigned tile_loop = 0;

   if (operation->ifm.height > 1) {
      EMIT(MVKU32(L1, operation->ifm.height, NCHW_RGB_REG_ROW_COUNT));
   }
   if (nchw->tiles > 1) {
      EMIT(MVKU32(L1, nchw->tiles, NCHW_RGB_REG_TILE_COUNT));
   }

   EMIT(MV(D1, NCHW_RGB_REG_SOURCE_ORIGIN, NCHW_RGB_REG_SOURCE_ROW_ORIGIN));
   EMIT(MV(D1, NCHW_RGB_REG_DESTINATION_ORIGIN, NCHW_RGB_REG_DESTINATION_ROW_ORIGIN));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);

   if (operation->ifm.height > 1) {
      EMIT(MVKU32(L1, 0x0u, NCHW_RGB_REG_ROW_COUNTER));
      row_loop = thames_emit_position(emitter);
   }

   EMIT(MV(D1, NCHW_RGB_REG_SOURCE_ROW_ORIGIN, NCHW_RGB_REG_SOURCE_CURSOR));

   for (unsigned plane = 0; plane < operation->ifm.channels; plane++) {
      const uint32_t origin = plane * nchw->plane_stride;

      switch (plane) {
      case 0:
         EMIT(ADDD_I(D1, NCHW_RGB_REG_DESTINATION_ROW_ORIGIN, origin, NCHW_RGB_REG_PLANE_CURSOR0));
         break;
      case 1:
         EMIT(ADDD_I(D1, NCHW_RGB_REG_DESTINATION_ROW_ORIGIN, origin, NCHW_RGB_REG_PLANE_CURSOR1));
         break;
      default:
         EMIT(ADDD_I(D1, NCHW_RGB_REG_DESTINATION_ROW_ORIGIN, origin, NCHW_RGB_REG_PLANE_CURSOR2));
         break;
      }
   }

   if (nchw->tiles > 1) {
      EMIT(MVKU32(L1, 0x0u, NCHW_RGB_REG_TILE_COUNTER));
      tile_loop = thames_emit_position(emitter);
   }

   emit_rgb_tile(emitter, operation);

   if (nchw->tiles > 1) {
      emit_rgb_cursors(emitter, operation);
      EMIT(ADDW_I(D1, NCHW_RGB_REG_TILE_COUNTER, 0x1u, NCHW_RGB_REG_TILE_COUNTER));
      EMIT(CMPGTW(L1, NCHW_RGB_REG_TILE_COUNT, NCHW_RGB_REG_TILE_COUNTER, NCHW_RGB_REG_BRANCH_PREDICATE));
      thames_emit_loop_end(emitter, tile_loop);
   }

   if (operation->ifm.height > 1) {
      EMIT(ADDD_I(D1, NCHW_RGB_REG_SOURCE_ROW_ORIGIN, nchw->row_pitch, NCHW_RGB_REG_SOURCE_ROW_ORIGIN));
      EMIT(ADDD_I(D1, NCHW_RGB_REG_DESTINATION_ROW_ORIGIN, operation->ifm.width, NCHW_RGB_REG_DESTINATION_ROW_ORIGIN));
      EMIT(ADDW_I(D1, NCHW_RGB_REG_ROW_COUNTER, 0x1u, NCHW_RGB_REG_ROW_COUNTER));
      EMIT(CMPGTW(L1, NCHW_RGB_REG_ROW_COUNT, NCHW_RGB_REG_ROW_COUNTER, NCHW_RGB_REG_BRANCH_PREDICATE));
      thames_emit_loop_end(emitter, row_loop);
   }
}

static void
emit_rgb(struct thames_emitter *emitter, const struct thames_subgraph *subgraph,
         const struct thames_operation *operation,
         const struct thames_tensor *nhwc_tensor,
         const struct thames_tensor *nchw_tensor)
{
   THAMES_EMIT_ADDRESS_RANGE_BASE(NCHW_RGB_REG_SOURCE_ORIGIN, &nhwc_tensor->address_range);
   THAMES_EMIT_SLOT_ORIGIN(NCHW_RGB_CONSTANTS_OFFSET(emitter, nchw),
                           &nchw_tensor->address_range, NCHW_RGB_REG_DESTINATION_ORIGIN);
   emit_rgb_setup(emitter, operation);
   emit_rgb_nest(emitter, operation);
}

static void
build_rgb_constants(struct thames_subgraph *subgraph,
                    struct thames_operation *operation,
                    const struct thames_tensor *nhwc_tensor,
                    const struct thames_tensor *nchw_tensor)
{
   struct nchw_rgb_constants *constants;
   uint8_t *data;

   operation->constants_size = sizeof(*constants);
   operation->constants_slot = thames_allocate_constants(subgraph, operation->constants_size,
                                                         NCHW_CONSTANTS_ALIGN);

   data = subgraph->constants_data + operation->constants_slot;
   constants = (struct nchw_rgb_constants *)data;

   constants->nchw = nchw_tensor->address_range.offset;
   build_gather_index(constants, nhwc_tensor->shape.channels);
}

void
thames_compile_nchw_rgb(struct thames_emitter *emitter,
                        struct thames_subgraph *subgraph,
                        struct thames_operation *operation,
                        const struct thames_tensor *nhwc_tensor,
                        const struct thames_tensor *nchw_tensor)
{
   build_rgb_constants(subgraph, operation, nhwc_tensor, nchw_tensor);

   emitter->constants_slot = operation->constants_slot;
   emit_rgb(emitter, subgraph, operation, nhwc_tensor, nchw_tensor);
}

bool
thames_nchw_is_rgb(const struct thames_operation *operation)
{
   const unsigned channels = operation->ifm.channels;
   const unsigned width = operation->ifm.width;

   if (operation->type != THAMES_OPERATION_TYPE_TO_NCHW)
      return false;

   return channels <= NCHW_RGB_CHANNELS && width >= NCHW_EDGE;
}
