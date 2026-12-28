/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "util/log.h"
#include "util/macros.h"

#include "codegen/thames_codegen.h"
#include "thames_arena.h"
#include "thames_device.h"
#include "thames_l2.h"
#include "thames_transfer.h"

static unsigned
calc_slot_reserved(const struct thames_tensor *tensor, unsigned overread)
{
   const unsigned image_size = thames_tensor_get_image_size(tensor);

   return ALIGN_POT(image_size + overread, THAMES_L2_SLOT_ALIGN) + THAMES_LOAD_OVERREAD;
}

static unsigned
calc_walk_overread(const struct thames_subgraph *subgraph,
                   const struct thames_tensor *tensor)
{
   unsigned overread = 0;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      if (operation->type != THAMES_OPERATION_TYPE_CONV)
         continue;

      if (!operation->conv.tile.triggered || operation->input_idx[0] != tensor->index)
         continue;

      overread = MAX2(overread, thames_conv_calc_walk_overread(operation, tensor));
   }

   return overread;
}

struct slot_interval {
   struct thames_tensor *tensor;
   struct thames_address_range *address_range;
   unsigned first_use;
   unsigned last_use;
   unsigned reserved;
};

static struct slot_interval *
find_interval(struct slot_interval *slots, unsigned count, unsigned index)
{
   for (unsigned i = 0; i < count; i++)
      if (slots[i].tensor && slots[i].tensor->index == index)
         return &slots[i];

   return NULL;
}

static void
extend_interval(struct slot_interval *slots, unsigned count, unsigned index,
                unsigned at)
{
   struct slot_interval *slot = find_interval(slots, count, index);

   if (!slot)
      return;

   slot->first_use = MIN2(slot->first_use, at);
   slot->last_use = MAX2(slot->last_use, at);
}

static void
gather_intervals(const struct thames_subgraph *subgraph,
                 struct slot_interval *slots, unsigned count)
{
   unsigned at = 0;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation,
                          operation) {
      for (unsigned i = 0; i < operation->input_count; i++)
         extend_interval(slots, count, operation->input_idx[i], at);
      extend_interval(slots, count, operation->output_idx, at);
      at++;
   }
}

static void
build_slot_intervals(const struct thames_subgraph *subgraph,
                     struct slot_interval *slots, unsigned count)
{
   const unsigned operations =
      util_dynarray_num_elements(&subgraph->operations, struct thames_operation);

   for (unsigned i = 0; i < count; i++) {
      slots[i].first_use = operations;
      slots[i].last_use = 0;
   }

   gather_intervals(subgraph, slots, count);

   for (unsigned i = 0; i < count; i++) {
      if (slots[i].first_use > slots[i].last_use) {
         slots[i].first_use = 0;
         slots[i].last_use = 0;
         if (operations)
            slots[i].last_use = operations - 1;
      }
   }
}

static bool
intervals_overlap(const struct slot_interval *one,
                  const struct slot_interval *other)
{
   const bool one_before_other_ends = one->first_use <= other->last_use;
   const bool other_before_one_ends = other->first_use <= one->last_use;

   return one_before_other_ends && other_before_one_ends;
}

static void
place_shared_slots(struct thames_subgraph *subgraph)
{
   unsigned count =
      util_dynarray_num_elements(&subgraph->tensors, struct thames_tensor);
   struct slot_interval *slots;
   bool *placed;
   unsigned i = 0;

   slots = calloc(count, sizeof(*slots));
   placed = calloc(count, sizeof(*placed));

   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor) {
      if (tensor->address_range.region != THAMES_REGION_IO)
         continue;

      if (thames_tensor_is_host_edge(subgraph, tensor))
         continue;

      slots[i].tensor = tensor;
      slots[i].reserved = calc_slot_reserved(tensor, calc_walk_overread(subgraph, tensor));
      i++;
   }

   count = i;
   build_slot_intervals(subgraph, slots, count);

   for (unsigned round = 0; round < count; round++) {
      unsigned pick = count;
      unsigned offset = 0;
      bool moved = true;

      for (i = 0; i < count; i++)
         if (!placed[i] && (pick == count || slots[i].first_use < slots[pick].first_use))
            pick = i;

      while (moved) {
         moved = false;

         for (i = 0; i < count; i++) {
            unsigned base;
            unsigned slot_end;
            unsigned pick_end;

            if (!placed[i])
               continue;

            base = slots[i].tensor->address_range.offset;
            slot_end = base + slots[i].reserved;
            pick_end = offset + slots[pick].reserved;
            if (offset >= slot_end || base >= pick_end)
               continue;

            if (!intervals_overlap(&slots[pick], &slots[i]))
               continue;

            offset = base + slots[i].reserved;
            moved = true;
         }
      }

      assert(offset % THAMES_L2_SLOT_ALIGN == 0);
      slots[pick].tensor->address_range.offset = offset;
      subgraph->io_size = MAX2(subgraph->io_size, offset + slots[pick].reserved);
      placed[pick] = true;
   }

   free(slots);
   free(placed);
}

static void
place_host_edge_slots(struct thames_subgraph *subgraph)
{
   assert(subgraph->io_size % THAMES_L2_SLOT_ALIGN == 0);

   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor) {
      if (!thames_tensor_is_host_edge(subgraph, tensor))
         continue;

      tensor->address_range.offset = subgraph->io_size;
      subgraph->io_size += calc_slot_reserved(tensor, 0);
   }
}

static unsigned
calc_arena_size(const struct thames_subgraph *subgraph)
{
   return thames_subgraph_get_core_info(subgraph)->l2_size - THAMES_LOAD_OVERREAD;
}

static bool
slot_fits_in_arena(unsigned arena_size, unsigned offset, unsigned reserved)
{
   return offset + reserved <= THAMES_L2_ARENA + arena_size;
}

static unsigned
calc_two_largest_slots(const struct thames_subgraph *subgraph)
{
   unsigned largest = 0;
   unsigned second = 0;

   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor) {
      unsigned reserved = calc_slot_reserved(tensor, 0);

      if (reserved > largest) {
         second = largest;
         largest = reserved;
      } else if (reserved > second) {
         second = reserved;
      }
   }

   return largest + second;
}

static unsigned
place_scratch_in_l2(struct thames_subgraph *subgraph)
{
   const unsigned two_largest = calc_two_largest_slots(subgraph);
   const unsigned l2_needed = subgraph->scratch.size + two_largest;

   if (subgraph->scratch.size && l2_needed <= calc_arena_size(subgraph)) {
      unsigned scratch_end;

      subgraph->scratch.region = THAMES_REGION_L2;
      subgraph->scratch.offset = THAMES_L2_ARENA;
      scratch_end = thames_address_range_get_end(&subgraph->scratch);
      return ALIGN_POT(scratch_end, THAMES_L2_SLOT_ALIGN);
   }

   return THAMES_L2_ARENA;
}

static struct thames_operation *
find_first_conv(struct thames_subgraph *subgraph)
{
   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      if (operation->type == THAMES_OPERATION_TYPE_CONV && !operation->conv.depthwise)
         return operation;
   }

   return NULL;
}

static bool
block_follows_tile(const struct thames_operation *operation)
{
   return operation->conv.depthwise;
}

static unsigned
append_block_intervals(struct thames_subgraph *subgraph,
                       struct slot_interval *slots, unsigned count,
                       bool after_tiles)
{
   unsigned at = 0;

   if (!thames_transfer_can_carry(thames_subgraph_get_caps(subgraph)))
      return count;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      const bool block_placed_now = operation->type == THAMES_OPERATION_TYPE_CONV && operation->conv.panel.range.size && block_follows_tile(operation) == after_tiles;

      if (block_placed_now) {
         slots[count].address_range = &operation->conv.panel.range;
         slots[count].first_use = at;
         slots[count].last_use = at;
         slots[count].reserved = operation->conv.panel.range.size;
         count++;
      }
      at++;
   }

   return count;
}

static bool
tile_fits_scratch(const struct thames_subgraph *subgraph,
                  const struct thames_operation *operation)
{
   if (!thames_address_range_is_in_l2(&subgraph->scratch))
      return false;

   return operation->conv.tile.range.size <= subgraph->scratch.size;
}

static bool
tile_fits_aux(const struct thames_subgraph *subgraph,
              const struct thames_operation *operation)
{
   return operation->conv.tile.range.size <= thames_subgraph_get_core_info(subgraph)->l2_aux_size;
}

static unsigned
append_tile_intervals(struct thames_subgraph *subgraph,
                      struct slot_interval *slots, unsigned count)
{
   unsigned at = 0;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      if (operation->type != THAMES_OPERATION_TYPE_CONV || !operation->conv.tile.range.size) {
         at++;
         continue;
      }

      if (tile_fits_scratch(subgraph, operation)) {
         operation->conv.tile.range.region = subgraph->scratch.region;
         operation->conv.tile.range.offset = subgraph->scratch.offset;
      } else {
         slots[count].address_range = &operation->conv.tile.range;
         slots[count].first_use = at;
         slots[count].last_use = at;
         slots[count].reserved =
            ALIGN_POT(operation->conv.tile.range.size, THAMES_L2_SLOT_ALIGN);
         count++;
      }
      at++;
   }

   return count;
}

static void
place_slot_rounds(struct slot_interval *slots, bool *considered,
                  unsigned count, unsigned base, unsigned arena_size)
{
   unsigned i;

   for (unsigned round = 0; round < count; round++) {
      unsigned pick = count;
      unsigned offset = base;
      bool moved = true;

      for (i = 0; i < count; i++) {
         const unsigned first_use = slots[i].first_use;
         const bool take = pick == count || first_use < slots[pick].first_use;

         if (!considered[i] && take)
            pick = i;
      }

      if (pick == count)
         break;

      considered[pick] = true;

      while (moved) {
         moved = false;

         for (i = 0; i < count; i++) {
            const unsigned other = slots[i].address_range->offset;
            const unsigned other_end = other + slots[i].reserved;
            const unsigned pick_end = offset + slots[pick].reserved;

            if (!thames_address_range_is_in_l2(slots[i].address_range))
               continue;

            if (offset >= other_end || other >= pick_end)
               continue;

            if (!intervals_overlap(&slots[pick], &slots[i]))
               continue;

            offset = other_end;
            moved = true;
         }
      }

      if (!slot_fits_in_arena(arena_size, offset, slots[pick].reserved)) {
         DBG("a %u-byte slot first used by operation %u does not fit the arena; "
             "spilling to DDR\n",
             slots[pick].reserved, slots[pick].first_use);
         continue;
      }

      assert(offset % THAMES_L2_SLOT_ALIGN == 0);
      slots[pick].address_range->region = THAMES_REGION_L2;
      slots[pick].address_range->offset = offset;
   }
}

static bool
panel_can_be_sliced(const struct thames_operation *operation)
{
   const struct thames_conv *conv = &operation->conv;

   if (operation->type != THAMES_OPERATION_TYPE_CONV || conv->depthwise)
      return false;

   if (conv->walk != CONV_WALK_POINTWISE || conv->tile.transferred)
      return false;

   return !thames_address_range_is_in_l2(&conv->panel.range);
}

static unsigned
find_panel_slot(const struct slot_interval *slots, unsigned count,
                const struct thames_conv *conv)
{
   for (unsigned i = 0; i < count; i++) {
      if (slots[i].address_range == &conv->panel.range)
         return i;
   }

   UNREACHABLE("a panel without a slot");
}

static void
slice_spilled_panels(struct thames_subgraph *subgraph,
                     struct slot_interval *slots, bool *considered,
                     unsigned count, unsigned base, unsigned arena_size)
{
   if (!thames_transfer_can_carry(thames_subgraph_get_caps(subgraph)))
      return;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      struct thames_conv *conv = &operation->conv;
      unsigned groups;
      unsigned slot;

      if (!panel_can_be_sliced(operation))
         continue;

      groups = conv->channel_groups;
      slot = find_panel_slot(slots, count, conv);

      for (unsigned slices = 2; slices <= groups; slices++) {
         if (groups % slices)
            continue;

         slots[slot].reserved = thames_conv_calc_panel_slice_size(conv, slices);
         considered[slot] = false;
         place_slot_rounds(slots, considered, count, base, arena_size);

         if (thames_address_range_is_in_l2(&conv->panel.range)) {
            conv->panel_slices = slices;
            conv->panel.range.size = slots[slot].reserved;
            break;
         }
      }
   }
}

static void
init_tensor_address_ranges(struct thames_subgraph *subgraph)
{
   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor) {
      tensor->address_range.region = THAMES_REGION_IO;
      tensor->address_range.size = thames_tensor_get_image_size(tensor);
   }
}

static void
place_resident_slots(struct thames_subgraph *subgraph)
{
   const unsigned tensors =
      util_dynarray_num_elements(&subgraph->tensors, struct thames_tensor);
   const unsigned operations =
      util_dynarray_num_elements(&subgraph->operations, struct thames_operation);
   const unsigned capacity = tensors + 2u * operations;
   const unsigned arena_size = calc_arena_size(subgraph);
   struct slot_interval *slots;
   bool *considered;
   unsigned count = tensors;
   unsigned i = 0;
   unsigned base;

   init_tensor_address_ranges(subgraph);
   base = place_scratch_in_l2(subgraph);

   slots = calloc(capacity, sizeof(*slots));
   considered = calloc(capacity, sizeof(*considered));

   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor) {
      slots[i].tensor = tensor;
      slots[i].address_range = &tensor->address_range;
      slots[i].reserved = calc_slot_reserved(tensor, 0);
      i++;
   }

   build_slot_intervals(subgraph, slots, tensors);

   for (i = 0; i < tensors; i++)
      considered[i] =
         thames_tensor_is_host_edge(subgraph, slots[i].tensor);

   count = append_block_intervals(subgraph, slots, count, false);
   place_slot_rounds(slots, considered, count, base, arena_size);
   slice_spilled_panels(subgraph, slots, considered, count, base, arena_size);

   count = append_tile_intervals(subgraph, slots, count);
   place_slot_rounds(slots, considered, count, base, arena_size);

   count = append_block_intervals(subgraph, slots, count, true);
   place_slot_rounds(slots, considered, count, base, arena_size);

   free(slots);
   free(considered);
}

static bool
can_transfer_tile(const struct thames_conv *conv)
{
   if (conv->walk == CONV_WALK_STRIDED)
      return false;

   return conv->full_chunks == 1u && !conv->remainder_pixels;
}

static void
choose_tile_transfer(struct thames_subgraph *subgraph)
{
   const struct drm_thames_caps *caps = thames_subgraph_get_caps(subgraph);
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   struct thames_operation *first_conv = find_first_conv(subgraph);

   if (!first_conv || !thames_transfer_can_carry(caps))
      return;

   if (!can_transfer_tile(&first_conv->conv))
      return;

   first_conv->conv.tile.transferred = true;
   first_conv->conv.tile.channel = core_info->dru_channel_count - 1u;
}

static bool
can_walk_tile(const struct thames_subgraph *subgraph,
              const struct thames_operation *operation, unsigned panel)
{
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   const struct thames_conv *conv = &operation->conv;
   const unsigned channel = thames_transfer_calc_channel(core_info, panel);
   const unsigned next_channel = thames_transfer_calc_channel(core_info, panel + 1u);

   if (channel == next_channel)
      return false;

   if (!conv->panel.triggered || !thames_conv_can_walk_tiles(conv))
      return false;

   if (conv->panel_slices > 1u)
      return false;

   if (thames_address_range_is_in_l2(&conv->tile.range))
      return true;

   return tile_fits_aux(subgraph, operation);
}

static void
choose_triggered_transfers(struct thames_subgraph *subgraph)
{
   const struct drm_thames_caps *caps = thames_subgraph_get_caps(subgraph);
   struct thames_operation *first_conv = find_first_conv(subgraph);
   unsigned transfers = 0;
   unsigned triggered = 0;

   if (first_conv && first_conv->conv.tile.transferred)
      transfers++;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      if (operation->type != THAMES_OPERATION_TYPE_CONV || !thames_address_range_is_in_l2(&operation->conv.panel.range))
         continue;

      assert(transfers < caps->max_transfers);

      operation->conv.panel.transferred = true;
      operation->conv.panel.triggered = true;
      transfers++;

      const unsigned panel = triggered++;

      if (operation->conv.depthwise)
         continue;

      if (transfers < caps->max_transfers &&
          can_walk_tile(subgraph, operation, panel)) {
         operation->conv.tile.transferred = true;
         operation->conv.tile.triggered = true;
         transfers++;
         triggered++;
      }
   }
}

static void
place_tile_blocks_in_aux_or_ddr(struct thames_subgraph *subgraph)
{
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      if (operation->type != THAMES_OPERATION_TYPE_CONV || !operation->conv.tile.range.size || thames_address_range_is_in_l2(&operation->conv.tile.range))
         continue;

      if (tile_fits_aux(subgraph, operation)) {
         operation->conv.tile.range.region = THAMES_REGION_AUX;
         operation->conv.tile.range.offset = 0;
      } else {
         DBG("a %u-byte tile does not fit AUX (%u bytes); filling it in DDR\n", operation->conv.tile.range.size, core_info->l2_aux_size);
         operation->conv.tile.range.region = subgraph->scratch.region;
         operation->conv.tile.range.offset = subgraph->scratch.offset;
      }
   }
}

static const char *
get_region_name(const struct thames_address_range *address_range)
{
   switch (address_range->region) {
   case THAMES_REGION_CONSTANTS:
      return "constants";
   case THAMES_REGION_IO:
      return "DDR";
   case THAMES_REGION_L2:
      return "L2";
   case THAMES_REGION_AUX:
      return "AUX";
   }

   UNREACHABLE("an address range in no region");
}

static void
debug_dump_address_range(const struct thames_subgraph *subgraph)
{
   const unsigned count =
      util_dynarray_num_elements(&subgraph->tensors, struct thames_tensor);
   struct slot_interval *slots = calloc(count, sizeof(*slots));
   unsigned i = 0;

   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor)
      slots[i++].tensor = tensor;

   build_slot_intervals(subgraph, slots, count);

   for (i = 0; i < count; i++) {
      const struct thames_tensor *tensor = slots[i].tensor;
      const char *memory_name = get_region_name(&tensor->address_range);

      DBG("tensor %u io_size %u ops %u-%u offset %u %s\n", tensor->index,
          tensor->address_range.size, slots[i].first_use, slots[i].last_use, tensor->address_range.offset,
          memory_name);
   }

   if (subgraph->scratch.size) {
      const char *memory_name = get_region_name(&subgraph->scratch);

      DBG("scratch %u bytes offset %u %s\n", subgraph->scratch.size,
          subgraph->scratch.offset, memory_name);
   }

   i = 0;
   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      if (operation->type == THAMES_OPERATION_TYPE_CONV && operation->conv.tile.range.size) {
         const char *memory = get_region_name(&operation->conv.tile.range);

         DBG("tile %u bytes op %u offset %u %s\n", operation->conv.tile.range.size,
             i, operation->conv.tile.range.offset, memory);
      }
      i++;
   }

   free(slots);
}

void
thames_arena_place_tensors(struct thames_subgraph *subgraph)
{
   if (!util_dynarray_num_elements(&subgraph->tensors, struct thames_tensor))
      return;

   choose_tile_transfer(subgraph);
   place_resident_slots(subgraph);
   choose_triggered_transfers(subgraph);
   thames_transfer_plan_groups(subgraph);

   place_shared_slots(subgraph);
   place_host_edge_slots(subgraph);

   DBG("io: activations %u bytes\n", subgraph->io_size);

   subgraph->io_size += THAMES_LOAD_OVERREAD;

   if (subgraph->scratch.size && !thames_address_range_is_in_l2(&subgraph->scratch)) {
      subgraph->scratch.region = THAMES_REGION_IO;
      subgraph->scratch.offset = ALIGN_POT(subgraph->io_size, THAMES_L2_LINE);
      subgraph->io_size = thames_address_range_get_end(&subgraph->scratch);
   }

   place_tile_blocks_in_aux_or_ddr(subgraph);

   if (DBG_ENABLED(THAMES_DBG_MSGS))
      debug_dump_address_range(subgraph);
}
