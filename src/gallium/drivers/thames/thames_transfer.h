/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_TRANSFER_H
#define THAMES_TRANSFER_H

#include <stdbool.h>
#include <stdint.h>

#include "drm-uapi/thames_accel.h"

#include "thames_ml.h"

struct thames_core_info;

#define THAMES_TRANSFER_TYPE_BLOCK_MOVE 8u

struct thames_transfer_side {
   enum thames_region region;
   unsigned offset;
   unsigned row_pitch;
   unsigned tile_step;
};

struct thames_transfer {
   struct thames_transfer_side source;
   struct thames_transfer_side destination;
   unsigned row_size;
   unsigned rows;
   unsigned tiles;
   unsigned channel;
   bool triggered;
   bool group_start;
};

bool thames_transfer_can_carry(const struct drm_thames_caps *caps);

unsigned thames_transfer_calc_channel(const struct thames_core_info *core_info,
                                      unsigned planned);

void thames_transfer_add_panel(struct thames_subgraph *subgraph,
                               const struct thames_conv *conv, unsigned size);

void thames_transfer_build_record(const struct thames_transfer *transfer,
                                  const uint64_t *region_addresses,
                                  struct drm_thames_transfer *record);

uint64_t thames_transfer_get_trigger_address(const struct thames_subgraph *subgraph,
                                             unsigned channel);

uint64_t thames_transfer_get_status_address(const struct thames_subgraph *subgraph,
                                            unsigned channel);

void thames_transfer_dump(const struct drm_thames_transfer *record);

void thames_transfer_plan_groups(struct thames_subgraph *subgraph);

#endif /* THAMES_TRANSFER_H */
