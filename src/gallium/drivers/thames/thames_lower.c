/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>

#include "util/macros.h"

#include "pipe/p_state.h"

#include "thames_lower.h"

#define THAMES_TRANSPOSE_BLOCK (THAMES_VECTOR_SIZE * THAMES_VECTOR_SIZE)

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
   const bool is_nhwc = layout == THAMES_LAYOUT_NHWC;
   struct thames_tensor tensor = {0};

   assert(!thames_find_tensor(subgraph, index));

   tensor.index = index;
   copy_tensor_shape(&tensor, ptensor, layout);
   tensor.zero_point = ptensor->zero_point;
   tensor.scale = ptensor->scale;

   /* Only the NHWC tensor at a subgraph edge is external: an NCHW tensor is
    * internal to the subgraph and the host never reads it. */
   tensor.is_external_output = is_nhwc && ptensor->is_external_output;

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

static unsigned
allocate_tensor_index(struct thames_subgraph *subgraph)
{
   return subgraph->tensor_index_count++;
}

static void
lower_conversion(struct thames_subgraph *subgraph,
                 enum thames_operation_type type, unsigned input,
                 unsigned output)
{
   struct thames_operation conversion = {0};

   conversion.type = type;
   conversion.input_idx[0] = input;
   conversion.input_count = 1;
   conversion.output_idx = output;
   conversion.scratch_size = THAMES_TRANSPOSE_BLOCK;

   util_dynarray_append(&subgraph->operations, conversion);
}

unsigned
thames_lower_ensure_nchw_input(struct thames_subgraph *subgraph,
                               const struct pipe_tensor *ptensor)
{
   const struct thames_tensor *tensor =
      thames_find_tensor(subgraph, ptensor->index);
   unsigned nchw;

   assert(tensor);

   if (tensor->layout != THAMES_LAYOUT_NHWC)
      return ptensor->index;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, op) {
      bool is_to_nchw = op->type == THAMES_OPERATION_TYPE_TO_NCHW;

      if (is_to_nchw && op->input_idx[0] == ptensor->index)
         return op->output_idx;
   }

   nchw = allocate_tensor_index(subgraph);
   register_tensor(subgraph, nchw, ptensor, THAMES_LAYOUT_NCHW);

   lower_conversion(subgraph, THAMES_OPERATION_TYPE_TO_NCHW, ptensor->index,
                    nchw);

   return nchw;
}

static unsigned
count_tensors(const struct pipe_ml_operation *poperations, unsigned count)
{
   unsigned tensor_count = 0;

   for (unsigned i = 0; i < count; i++) {
      const struct pipe_ml_operation *poperation = &poperations[i];
      const unsigned output_index = poperation->output_tensors[0]->index;

      for (unsigned j = 0; j < poperation->input_count; j++) {
         const unsigned input_index = poperation->input_tensors[j]->index;

         tensor_count = MAX2(tensor_count, input_index + 1u);
      }
      tensor_count = MAX2(tensor_count, output_index + 1u);
   }

   return tensor_count;
}

static unsigned
calc_scratch_size(const struct thames_subgraph *subgraph)
{
   unsigned size = 0;

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, op)
      size = MAX2(size, op->scratch_size);

   return size;
}

void
thames_lower_graph(struct thames_subgraph *subgraph,
                   const struct pipe_ml_operation *poperations, unsigned count)
{
   subgraph->tensor_index_count = count_tensors(poperations, count);

   register_edges(subgraph, poperations, count);

   for (unsigned i = 0; i < count; i++) {
      const struct pipe_ml_operation *poperation = &poperations[i];
      const struct pipe_tensor *pout = poperation->output_tensors[0];
      unsigned out;

      if (pout->is_external_output)
         out = allocate_tensor_index(subgraph);
      else
         out = pout->index;

      register_tensor(subgraph, out, pout, THAMES_LAYOUT_NCHW);

      switch (poperation->type) {
      default:
         UNREACHABLE("Unsupported operation type");
      }

      if (pout->is_external_output)
         lower_conversion(subgraph, THAMES_OPERATION_TYPE_FROM_NCHW, out,
                          pout->index);
   }

   subgraph->scratch.size = calc_scratch_size(subgraph);
}
