/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "thames_l2.h"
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

unsigned
thames_calc_channel_pitch(unsigned footprint)
{
   unsigned lines;

   if (footprint <= THAMES_L2_LINE)
      return footprint;

   lines = (footprint + THAMES_L2_LINE - 1u) / THAMES_L2_LINE;
   if (lines % 2u == 0u)
      lines++;

   return THAMES_L2_LINE * lines;
}

unsigned
thames_tensor_get_row_pitch(const struct thames_tensor *tensor)
{
   if (tensor->layout == THAMES_LAYOUT_NCHW)
      return tensor->shape.width;

   return tensor->shape.width * tensor->shape.channels;
}

unsigned
thames_tensor_get_plane_stride(const struct thames_tensor *tensor)
{
   if (tensor->layout == THAMES_LAYOUT_NCHW) {
      const unsigned plane_area = tensor->shape.height * tensor->shape.width;

      return thames_calc_channel_pitch(plane_area);
   }

   return 0;
}

unsigned
thames_tensor_get_image_size(const struct thames_tensor *tensor)
{
   if (tensor->layout == THAMES_LAYOUT_NCHW)
      return tensor->shape.channels * thames_tensor_get_plane_stride(tensor);

   return tensor->shape.height * thames_tensor_get_row_pitch(tensor);
}

static bool
tensor_is_produced(const struct thames_subgraph *subgraph, unsigned index)
{
   util_dynarray_foreach (&subgraph->operations, struct thames_operation,
                          operation)
      if (operation->output_idx == index)
         return true;

   return false;
}

bool
thames_tensor_is_host_edge(const struct thames_subgraph *subgraph,
                           const struct thames_tensor *tensor)
{
   const bool produced = tensor_is_produced(subgraph, tensor->index);

   return tensor->is_external_output || !produced;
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
