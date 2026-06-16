/*
 * Copyright 2026 NXP
 * SPDX-License-Identifier: MIT
 */

#ifndef NEUTRON_ML_H
#define NEUTRON_ML_H

#include <util/u_dynarray.h>
#include <util/u_math.h>

#include "neutron_device.h"

#define NEUTRON_ALIGN(value) align(value, 64)

enum neutron_tensor_type {
   NEUTRON_WEIGHTS = 0,
   NEUTRON_MICROCODE,
   NEUTRON_KERNELS,
   NEUTRON_CUSTOM_INPUT_MAX,
   NEUTRON_SCRATCH = NEUTRON_CUSTOM_INPUT_MAX,
   NEUTRON_PROFILE,
   NEUTRON_DEBUG,
   NEUTRON_CUSTOM_MAX,
   NEUTRON_DATA_INPUT = NEUTRON_CUSTOM_MAX,
   NEUTRON_DATA_OUTPUT,
};

struct neutron_tensor {
   struct pipe_tensor *tensor;
   enum neutron_tensor_type type;
   unsigned size;
   unsigned offset;
   unsigned id; /* For NEUTRON_DATA_INPUT and NEUTRON_DATA_OUTPUT */
};

struct neutron_subgraph {
   struct pipe_ml_subgraph base;
   struct pipe_resource *bo;
   struct util_dynarray tensors; /* struct neutron_tensor */
   struct util_dynarray header;
   unsigned microcode_offset;
   unsigned data_inputs;  /* number of non-custom input tensors */
   unsigned data_outputs; /* number of non-custom output tensors */
};

bool
neutron_ml_operation_supported(struct pipe_ml_device *pdevice,
                               const struct pipe_ml_operation *operation);

struct pipe_ml_subgraph *
neutron_ml_subgraph_create(struct pipe_ml_device *pdevice,
                           const struct pipe_ml_operation *poperations,
                           unsigned count);

void
neutron_ml_subgraph_invoke(struct pipe_context *pcontext,
                           struct pipe_ml_subgraph *psubgraph,
                           unsigned inputs_count, unsigned input_idxs[],
                           void *inputs[], bool is_signed[]);

void
neutron_ml_subgraph_read_outputs(struct pipe_context *pcontext,
                                 struct pipe_ml_subgraph *psubgraph,
                                 unsigned outputs_count,
                                 unsigned output_idxs[], void *outputs[],
                                 bool is_signed[]);

void
neutron_ml_subgraph_destroy(struct pipe_ml_device *pdevice,
                            struct pipe_ml_subgraph *psubgraph);

#endif /* NEUTRON_ML_H */
