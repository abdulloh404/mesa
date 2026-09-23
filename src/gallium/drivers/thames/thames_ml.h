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
   struct util_dynarray tensors;
};

struct thames_tensor *thames_find_tensor(struct thames_subgraph *subgraph,
                                         unsigned index);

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
