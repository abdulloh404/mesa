/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_ML_H
#define THAMES_ML_H

#include "util/u_dynarray.h"

#include "thames_device.h"
#include "thames_operation.h"

struct thames_subgraph {
   struct pipe_ml_subgraph base;

   struct util_dynarray operations;

   struct util_dynarray tensors;

   unsigned io_size;

   struct thames_address_range scratch;
};

static inline const struct thames_core_info *
thames_subgraph_get_core_info(const struct thames_subgraph *subgraph)
{
   return thames_ml_device(subgraph->base.device)->core_info;
}

struct thames_tensor *thames_find_tensor(struct thames_subgraph *subgraph,
                                         unsigned index);

unsigned thames_calc_channel_pitch(unsigned footprint);

unsigned thames_tensor_get_row_pitch(const struct thames_tensor *tensor);

unsigned thames_tensor_get_plane_stride(const struct thames_tensor *tensor);

unsigned thames_tensor_get_image_size(const struct thames_tensor *tensor);

bool thames_tensor_is_host_edge(const struct thames_subgraph *subgraph,
                                const struct thames_tensor *tensor);

bool thames_ml_operation_supported(struct pipe_ml_device *pdevice,
                                   const struct pipe_ml_operation *operation);

struct pipe_ml_subgraph *
thames_ml_subgraph_create(struct pipe_ml_device *pdevice,
                          const struct pipe_ml_operation *poperations,
                          unsigned count);

void thames_ml_subgraph_destroy(struct pipe_ml_device *pdevice,
                                struct pipe_ml_subgraph *psubgraph);

void thames_ml_subgraph_invoke(struct pipe_context *pcontext,
                               struct pipe_ml_subgraph *psubgraph,
                               unsigned inputs_count, unsigned input_idxs[],
                               void *inputs[], bool is_signed[]);

void thames_ml_subgraph_read_outputs(struct pipe_context *pcontext,
                                     struct pipe_ml_subgraph *psubgraph,
                                     unsigned outputs_count,
                                     unsigned output_idxs[], void *outputs[],
                                     bool is_signed[]);

#endif /* THAMES_ML_H */
