/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>

#include "util/macros.h"

#include "pipe/p_state.h"

#include "thames_lower.h"

static bool
frontend_produces(const struct pipe_ml_operation *poperations, unsigned count,
                  unsigned index)
{
   for (unsigned i = 0; i < count; i++)
      if (poperations[i].output_tensors[0]->index == index)
         return true;

   return false;
}

static void
copy_shape(struct thames_shape *shape, const struct pipe_tensor *ptensor)
{
   shape->height = ptensor->dims[1];
   shape->width = ptensor->dims[2];
   shape->channels = ptensor->dims[3];
}

static void
copy_tensor_shape(struct thames_tensor *tensor, const struct pipe_tensor *ptensor,
                  enum thames_layout layout)
{
   tensor->layout = layout;
   copy_shape(&tensor->shape, ptensor);
}

static void
register_tensor(struct thames_subgraph *subgraph, unsigned index,
                const struct pipe_tensor *ptensor,
                enum thames_layout layout)
{
   struct thames_tensor tensor = {0};

   assert(!thames_find_tensor(subgraph, index));

   tensor.index = index;
   copy_tensor_shape(&tensor, ptensor, layout);
   tensor.zero_point = ptensor->zero_point;
   tensor.scale = ptensor->scale;

   tensor.is_external_output = ptensor->is_external_output;

   util_dynarray_append(&subgraph->tensors, tensor);
}

static void
register_edges(struct thames_subgraph *subgraph,
               const struct pipe_ml_operation *poperations, unsigned count)
{
   for (unsigned i = 0; i < count; i++) {
      const struct pipe_ml_operation *poperation = &poperations[i];

      for (unsigned j = 0; j < poperation->input_count; j++) {
         const struct pipe_tensor *ptensor = poperation->input_tensors[j];
         const unsigned index = ptensor->index;
         bool produced = frontend_produces(poperations, count, index);
         bool registered = thames_find_tensor(subgraph, index) != NULL;

         if (!produced && !registered)
            register_tensor(subgraph, index, ptensor, THAMES_LAYOUT_NHWC);
      }

      if (poperation->output_tensors[0]->is_external_output)
         register_tensor(subgraph, poperation->output_tensors[0]->index,
                         poperation->output_tensors[0], THAMES_LAYOUT_NHWC);
   }
}

void
thames_lower_graph(struct thames_subgraph *subgraph,
                   const struct pipe_ml_operation *poperations, unsigned count)
{
   register_edges(subgraph, poperations, count);
}
