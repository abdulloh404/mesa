/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "thames_ml.h"

struct thames_tensor *
thames_find_tensor(struct thames_subgraph *subgraph, unsigned index)
{
   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor) {
      if (tensor->index == index)
         return tensor;
   }

   return NULL;
}

bool
thames_ml_operation_supported(struct pipe_ml_device *pdevice,
                              const struct pipe_ml_operation *operation)
{
   DBG("operation type %d is not supported\n", operation->type);

   return false;
}

struct pipe_ml_subgraph *
thames_ml_subgraph_create(struct pipe_ml_device *pdevice,
                          const struct pipe_ml_operation *poperations,
                          unsigned count)
{
   DBG("no operation is supported, refusing to compile %u of them\n", count);

   return NULL;
}

void
thames_ml_subgraph_destroy(struct pipe_ml_device *pdevice,
                           struct pipe_ml_subgraph *psubgraph)
{
   UNREACHABLE("no subgraph can have been compiled");
}

void
thames_ml_subgraph_invoke(struct pipe_context *pcontext,
                          struct pipe_ml_subgraph *psubgraph,
                          unsigned inputs_count, unsigned input_idxs[],
                          void *inputs[], bool is_signed[])
{
   UNREACHABLE("no subgraph can have been compiled");
}

void
thames_ml_subgraph_read_outputs(struct pipe_context *pcontext,
                                struct pipe_ml_subgraph *psubgraph,
                                unsigned outputs_count, unsigned output_idxs[],
                                void *outputs[], bool is_signed[])
{
   UNREACHABLE("no subgraph can have been compiled");
}
