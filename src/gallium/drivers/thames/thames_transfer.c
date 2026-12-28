/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <string.h>

#include "util/macros.h"

#include "thames_device.h"
#include "thames_ml.h"
#include "thames_transfer.h"

enum transfer_word {
   TRANSFER_WORD_FLAGS = 0,
   TRANSFER_WORD_ICNT01 = 1,
   TRANSFER_WORD_SOURCE_LOW = 2,
   TRANSFER_WORD_DIM1 = 4,
   TRANSFER_WORD_ICNT23 = 5,
   TRANSFER_WORD_DIM2 = 6,
   TRANSFER_WORD_DDIM1 = 9,
   TRANSFER_WORD_DESTINATION_LOW = 10,
   TRANSFER_WORD_DDIM2 = 12,
};

#define TRANSFER_TRIGGER0_GLOBAL0 (1u << 8)
#define TRANSFER_TRIGGER0_ICNT2 (1u << 10)
#define TRANSFER_TRIGGER0_WHOLE (3u << 10)
#define TRANSFER_EVENT_ICNT2 (2u << 6)
#define TRANSFER_SUPPRESS_EVENT (1u << 26)

static uint32_t
pack_counts(unsigned low, unsigned high)
{
   assert(low && low <= UINT16_MAX);
   assert(high && high <= UINT16_MAX);

   return low | high << 16;
}

static void
set_address(struct drm_thames_transfer *record, enum transfer_word low,
            uint64_t address)
{
   record->words[low] = (uint32_t)address;
   record->words[low + 1] = (uint32_t)(address >> 32);
}

static unsigned
calc_run_count(unsigned size)
{
   unsigned runs = DIV_ROUND_UP(size, UINT16_MAX);

   while (size % runs)
      runs++;

   return runs;
}

bool
thames_transfer_can_carry(const struct drm_thames_caps *caps)
{
   if (!caps->max_transfers)
      return false;

   return caps->transfer_types & BITFIELD_BIT(THAMES_TRANSFER_TYPE_BLOCK_MOVE);
}

unsigned
thames_transfer_calc_channel(const struct thames_core_info *core_info,
                             unsigned planned)
{
   const unsigned half = core_info->dru_channel_count / 2u;
   const unsigned group = planned / (half * core_info->dru_queue_depth);

   return (group % 2u) * half + planned % half;
}

void
thames_transfer_add_panel(struct thames_subgraph *subgraph,
                          const struct thames_conv *conv, unsigned size)
{
   struct thames_transfer transfer = {
      .source.region = THAMES_REGION_CONSTANTS,
      .source.offset = conv->coefs.weights_offset,
      .destination.region = conv->panel.range.region,
      .destination.offset = conv->panel.range.offset,
      .row_size = size,
      .rows = 1,
      .channel = conv->panel.channel,
      .triggered = conv->panel.triggered,
      .group_start = conv->panel.group_start,
   };

   if (conv->panel_slices > 1u) {
      transfer.tiles = conv->panel_slices;
      transfer.source.tile_step =
         thames_conv_calc_panel_slice_step(conv, conv->panel_slices);
   }

   util_dynarray_append(&subgraph->transfers, transfer);
}

void
thames_transfer_build_record(const struct thames_transfer *transfer,
                             const uint64_t *region_addresses,
                             struct drm_thames_transfer *record)
{
   const struct thames_transfer_side *source = &transfer->source;
   const struct thames_transfer_side *destination = &transfer->destination;
   const uint64_t source_address = region_addresses[source->region] + source->offset;
   const uint64_t destination_address = region_addresses[destination->region] + destination->offset;
   const unsigned runs = calc_run_count(transfer->row_size);
   const unsigned run_size = transfer->row_size / runs;

   memset(record, 0, sizeof(*record));

   record->channel = transfer->channel;

   record->words[TRANSFER_WORD_FLAGS] = THAMES_TRANSFER_TYPE_BLOCK_MOVE;
   if (transfer->triggered && transfer->tiles > 1u)
      record->words[TRANSFER_WORD_FLAGS] |=
         TRANSFER_TRIGGER0_GLOBAL0 | TRANSFER_TRIGGER0_ICNT2 |
         TRANSFER_EVENT_ICNT2;
   else if (transfer->triggered)
      record->words[TRANSFER_WORD_FLAGS] |=
         TRANSFER_TRIGGER0_GLOBAL0 | TRANSFER_TRIGGER0_WHOLE;

   if (transfer->tiles <= 1u)
      record->words[TRANSFER_WORD_FLAGS] |= TRANSFER_SUPPRESS_EVENT;

   if (transfer->tiles > 1u && runs > 1u) {
      assert(transfer->rows == 1u);
      record->words[TRANSFER_WORD_ICNT01] = pack_counts(run_size, runs);
      record->words[TRANSFER_WORD_ICNT23] = pack_counts(transfer->tiles, 1);
      record->words[TRANSFER_WORD_DIM1] = run_size;
      record->words[TRANSFER_WORD_DDIM1] = run_size;
      record->words[TRANSFER_WORD_DIM2] = source->tile_step;
      record->words[TRANSFER_WORD_DDIM2] = destination->tile_step;
   } else if (transfer->tiles > 1u) {
      record->words[TRANSFER_WORD_ICNT01] =
         pack_counts(transfer->row_size, transfer->rows);
      record->words[TRANSFER_WORD_ICNT23] = pack_counts(transfer->tiles, 1);
      record->words[TRANSFER_WORD_DIM1] = source->row_pitch;
      record->words[TRANSFER_WORD_DDIM1] = destination->row_pitch;
      record->words[TRANSFER_WORD_DIM2] = source->tile_step;
      record->words[TRANSFER_WORD_DDIM2] = destination->tile_step;
   } else if (runs == 1u) {
      record->words[TRANSFER_WORD_ICNT01] =
         pack_counts(transfer->row_size, transfer->rows);
      record->words[TRANSFER_WORD_ICNT23] = pack_counts(1, 1);
      record->words[TRANSFER_WORD_DIM1] = source->row_pitch;
      record->words[TRANSFER_WORD_DDIM1] = destination->row_pitch;
   } else {
      record->words[TRANSFER_WORD_ICNT01] = pack_counts(run_size, runs);
      record->words[TRANSFER_WORD_ICNT23] = pack_counts(transfer->rows, 1);
      record->words[TRANSFER_WORD_DIM1] = run_size;
      record->words[TRANSFER_WORD_DDIM1] = run_size;
      record->words[TRANSFER_WORD_DIM2] = source->row_pitch;
      record->words[TRANSFER_WORD_DDIM2] = destination->row_pitch;
   }

   set_address(record, TRANSFER_WORD_SOURCE_LOW, source_address);
   set_address(record, TRANSFER_WORD_DESTINATION_LOW, destination_address);

   if (transfer->group_start)
      record->flags |= DRM_THAMES_TRANSFER_GROUP;
}

uint64_t
thames_transfer_get_trigger_address(const struct thames_subgraph *subgraph,
                                    unsigned channel)
{
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   const unsigned channel_offset = channel * core_info->dru_channel_stride;

   return core_info->dru_realtime_dsp_va + channel_offset + core_info->dru_trigger_offset;
}

uint64_t
thames_transfer_get_status_address(const struct thames_subgraph *subgraph,
                                   unsigned channel)
{
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   const unsigned channel_offset = channel * core_info->dru_channel_stride;

   return core_info->dru_realtime_dsp_va + channel_offset + core_info->dru_status_offset;
}

void
thames_transfer_dump(const struct drm_thames_transfer *record)
{
   const uint32_t *words = record->words;

   DBG("transfer channel %u flags 0x%x words %08x %08x %08x %08x %08x %08x "
       "%08x %08x %08x %08x %08x %08x %08x %08x %08x %08x\n",
       record->channel, record->flags, words[0], words[1], words[2],
       words[3], words[4], words[5], words[6], words[7], words[8], words[9],
       words[10], words[11], words[12], words[13], words[14], words[15]);
}

struct planned_record {
   unsigned operation;
   unsigned group;
   unsigned channel;
   unsigned queued_behind;
   bool group_start;
};

static unsigned
count_triggered_records(const struct thames_subgraph *subgraph)
{
   unsigned count = 0;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      if (operation->type != THAMES_OPERATION_TYPE_CONV)
         continue;

      if (operation->conv.panel.triggered)
         count++;

      if (operation->conv.tile.triggered)
         count++;
   }

   return count;
}

static struct planned_record
plan_record(const struct thames_subgraph *subgraph, unsigned count,
            unsigned operation, struct util_dynarray *records,
            unsigned planned)
{
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   const unsigned half = core_info->dru_channel_count / 2u;
   const unsigned group_size = half * core_info->dru_queue_depth;
   const unsigned group = planned / group_size;
   const unsigned slot = planned % group_size;
   const unsigned group_count = MIN2(group_size, count - group * group_size);
   struct planned_record record = {
      .operation = operation,
      .group = group,
      .channel = thames_transfer_calc_channel(core_info, planned),
      .queued_behind = (group_count - 1u - slot) / half,
      .group_start = group > 0u && slot == 0u,
   };

   util_dynarray_append(records, record);

   return record;
}

static void
gather_records(struct thames_subgraph *subgraph, unsigned count,
               struct util_dynarray *records)
{
   unsigned planned = 0;
   unsigned at = 0;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      if (operation->type != THAMES_OPERATION_TYPE_CONV) {
         at++;
         continue;
      }

      if (operation->conv.tile.transferred && !operation->conv.tile.triggered) {
         struct planned_record record = {
            .operation = at,
            .channel = operation->conv.tile.channel,
         };

         util_dynarray_append(records, record);
      }

      if (operation->conv.panel.triggered) {
         const struct planned_record record =
            plan_record(subgraph, count, at, records, planned++);

         operation->conv.panel.channel = record.channel;
         operation->conv.panel.queued_behind = record.queued_behind;
         operation->conv.panel.group_start = record.group_start;
      }

      if (operation->conv.tile.triggered) {
         const struct planned_record record =
            plan_record(subgraph, count, at, records, planned++);

         operation->conv.tile.channel = record.channel;
         operation->conv.tile.queued_behind = record.queued_behind;
         operation->conv.tile.group_start = record.group_start;
      }

      at++;
   }
}

static uint32_t
calc_group_channels(const struct util_dynarray *records, unsigned group)
{
   uint32_t channels = 0;

   util_dynarray_foreach (records, struct planned_record, record) {
      if (record->group == group)
         channels |= BITFIELD_BIT(record->channel);
   }

   return channels;
}

static unsigned
find_group_start(const struct util_dynarray *records, unsigned group)
{
   util_dynarray_foreach (records, struct planned_record, record) {
      if (record->group == group)
         return record->operation;
   }

   UNREACHABLE("a transfer group without records");
}

static unsigned
find_group_call(const struct util_dynarray *records, unsigned group)
{
   const uint32_t channels = calc_group_channels(records, group);
   unsigned call = 0;

   util_dynarray_foreach (records, struct planned_record, record) {
      if (record->group < group && (channels & BITFIELD_BIT(record->channel)))
         call = MAX2(call, record->operation + 1u);
   }

   return call;
}

void
thames_transfer_plan_groups(struct thames_subgraph *subgraph)
{
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   const unsigned group_size = core_info->dru_channel_count / 2u * core_info->dru_queue_depth;
   const unsigned count = count_triggered_records(subgraph);
   const unsigned groups = DIV_ROUND_UP(count, group_size);
   struct thames_operation *operations = util_dynarray_begin(&subgraph->operations);
   struct util_dynarray records;

   util_dynarray_init(&records, NULL);
   gather_records(subgraph, count, &records);

   for (unsigned group = 1; group < groups; group++) {
      const unsigned call = find_group_call(&records, group);
      ASSERTED const unsigned start = find_group_start(&records, group);

      assert(call <= start);
      operations[call].group_calls++;
   }

   util_dynarray_fini(&records);
}
