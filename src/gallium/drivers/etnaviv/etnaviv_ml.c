/*
 * Copyright (c) 2023-2024 Tomeu Vizoso <tomeu@tomeuvizoso.net>
 * SPDX-License-Identifier: MIT
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include "pipe/p_state.h"
#include <sys/time.h>

#include "util/u_inlines.h"

#include "etnaviv_context.h"
#include "etnaviv_debug.h"
#include "etnaviv_emit.h"
#include "etnaviv_ml_nn.h"
#include "etnaviv_ml_tp.h"
#include "etnaviv_ml.h"
#include "etnaviv_screen.h"

struct etna_ml_tensor *
etna_ml_get_tensor(struct etna_ml_subgraph *subgraph, unsigned idx)
{
   struct etna_ml_tensor **tensor = util_dynarray_element(&subgraph->tensors, struct etna_ml_tensor*, idx);
   if (*tensor == NULL)
      *tensor = calloc(1, sizeof(**tensor));
   return *tensor;
}

struct pipe_resource *
etna_ml_get_resource(struct etna_ml_subgraph *subgraph, unsigned idx)
{
   return etna_ml_get_tensor(subgraph, idx)->resource;
}

unsigned
etna_ml_get_offset(struct etna_ml_subgraph *subgraph, unsigned idx)
{
   return etna_ml_get_tensor(subgraph, idx)->offset;
}

unsigned
etna_ml_get_size(struct etna_ml_subgraph *subgraph, unsigned idx)
{
   return etna_ml_get_tensor(subgraph, idx)->size;
}

static void
etna_ml_copy_layout(struct etna_ml_subgraph *subgraph, unsigned idx, unsigned src_idx)
{
   struct etna_ml_tensor *dst = etna_ml_get_tensor(subgraph, idx);
   struct etna_ml_tensor *src = etna_ml_get_tensor(subgraph, src_idx);
   dst->exp_layout = src->exp_layout;
   dst->act_layout = src->act_layout;
}

unsigned
etna_ml_allocate_tensor(struct etna_ml_subgraph *subgraph)
{
   struct etna_ml_tensor **tensors = util_dynarray_grow(&subgraph->tensors, struct etna_ml_tensor *, 1);
   tensors[0] = calloc(1, sizeof(*tensors[0]));
   tensors[0]->resource = NULL;
   tensors[0]->offset = 0;
   tensors[0]->size = 0;

   return util_dynarray_num_elements(&subgraph->tensors, struct etna_ml_tensor *) - 1;
}

void
etna_ml_create_tensor(struct etna_ml_subgraph *subgraph, unsigned idx, unsigned size)
{
   struct etna_ml_tensor *tensor = etna_ml_get_tensor(subgraph, idx);

   assert(idx < util_dynarray_num_elements(&subgraph->tensors, struct etna_ml_tensor *));
   assert(size > 0);

   struct pipe_resource *res = tensor->resource;

   if (res != NULL) {
      assert(size == tensor->size);
      return;
   }

   res = etna_ml_create_resource(&subgraph->screen->base, size);
   tensor->resource = res;
   tensor->size = size;

   ML_DBG("created resource %p for tensor %d with size %d\n", res, idx, size);
}

static void
etna_ml_destroy_tensor(struct etna_ml_subgraph *subgraph, unsigned idx)
{
   struct etna_ml_tensor *tensor = etna_ml_get_tensor(subgraph, idx);

   pipe_resource_reference(&tensor->resource, NULL);
   tensor->offset = 0;
   tensor->size = 0;
}

struct etna_bo *
etna_ml_create_bo(struct etna_screen *screen, size_t size)
{
   struct etna_bo *bo = etna_bo_new(screen->dev,
                                    size,
                                    DRM_ETNA_GEM_CACHE_WC);

   etna_bo_cpu_prep(bo, DRM_ETNA_PREP_WRITE);
   struct etna_nn_params *map = etna_bo_map(bo);
   memset(map, 0, size);
   etna_bo_cpu_fini(bo);

   return bo;
}

struct pipe_resource *
etna_ml_create_resource(struct pipe_screen *pscreen, size_t size)
{
   struct pipe_resource *res = pipe_buffer_create(pscreen, 0, PIPE_USAGE_DEFAULT, size);
   void *ptr = etna_bo_map(etna_buffer_resource(res)->bo);
   memset(ptr, 0, pipe_buffer_size(res));

   return res;
}

struct etna_core_npu_info *
etna_ml_get_core_info(struct etna_screen *screen)
{
   struct etna_core_info *info = etna_gpu_get_core_info(screen->npu);
   return &info->npu;
}

static bool
is_depthwise_convolution(const struct pipe_ml_operation *operation)
{
   if (operation->conv.depthwise)
      return true;

   const struct pipe_tensor *input = operation->input_tensors[0];
   const struct pipe_tensor *weights = operation->conv.weight_tensor;
   const struct pipe_tensor *output = operation->output_tensors[0];

   return weights->dims[3] == 1 &&
          weights->dims[0] == input->dims[3] &&
          output->dims[3] == input->dims[3];
}

static bool
needs_reshuffle(struct etna_ml_subgraph *subgraph, const struct pipe_ml_operation *poperation)
{
   unsigned nn_core_version = subgraph->screen->specs.nn_core_version;
   bool has_stride = poperation->conv.stride_x > 1 || poperation->conv.stride_y > 1;
   bool pointwise = poperation->conv.pointwise;
   bool has_padding = poperation->conv.padding_top > 0 ||
                      poperation->conv.padding_bottom > 0 ||
                      poperation->conv.padding_left > 0 ||
                      poperation->conv.padding_right > 0;
   unsigned input_width = poperation->input_tensors[0]->dims[1];

   if (!has_stride)
      return false;

   if (nn_core_version < 8)
      return !(is_depthwise_convolution(poperation) &&
               (input_width > 5 || input_width < 3)) && !pointwise;
   else {
      unsigned input_channels = poperation->input_tensors[0]->dims[3];

      if (is_depthwise_convolution(poperation))
         return false;

      if (poperation->conv.pointwise && input_width >= 3 && input_channels > 1)
         return false;

      if (poperation->conv.pointwise && has_padding)
         return false;

      return true;
   }
}

static const struct pipe_ml_operation *
etna_ml_find_producer(const struct pipe_ml_operation *poperations,
                      unsigned count,
                      unsigned tensor_idx)
{
   for (unsigned i = 0; i < count; i++) {
      const struct pipe_ml_operation *poperation = &poperations[i];

      for (unsigned j = 0; j < poperation->output_count; j++)
         if (poperation->output_tensors[j]->index == tensor_idx)
            return poperation;
   }

   return NULL;
}

static const struct pipe_ml_operation *
etna_ml_find_consumer(const struct pipe_ml_operation *poperations,
                      unsigned count,
                      unsigned tensor_idx)
{
   for (unsigned i = 0; i < count; i++) {
      const struct pipe_ml_operation *poperation = &poperations[i];

      for (unsigned j = 0; j < poperation->input_count; j++)
         if (poperation->input_tensors[j]->index == tensor_idx)
            return poperation;
   }

   return NULL;
}

static unsigned
etna_ml_count_consumers(const struct pipe_ml_operation *poperations,
                        unsigned count, unsigned tensor_idx)
{
   unsigned consumers = 0;

   for (unsigned i = 0; i < count; i++) {
      for (unsigned j = 0; j < poperations[i].input_count; j++) {
         if (poperations[i].input_tensors[j]->index == tensor_idx)
            consumers++;
      }
   }

   return consumers;
}

static void
stage_binary_inputs(struct etna_ml_subgraph *subgraph,
                    const struct pipe_ml_operation *poperations,
                    unsigned operation_count,
                    const struct pipe_ml_operation *poperation,
                    const unsigned input_tensors[2],
                    struct etna_operation *operation,
                    struct list_head *etna_operations)
{
   bool shared_input =
      etna_ml_count_consumers(poperations, operation_count,
                              poperation->input_tensors[0]->index) > 1 ||
      etna_ml_count_consumers(poperations, operation_count,
                              poperation->input_tensors[1]->index) > 1;

   if (!shared_input) {
      operation->input_tensors[0] = input_tensors[0];
      operation->input_tensors[1] = input_tensors[1];
      return;
   }

   unsigned staging = etna_ml_allocate_tensor(subgraph);
   unsigned backing_size = operation->input_tensor_sizes[0] +
                           operation->input_tensor_sizes[1];
   unsigned output_offset = 0;

   for (unsigned input = 0; input < 2; input++) {
      unsigned copied = 0;
      while (copied < operation->input_tensor_sizes[input]) {
         unsigned copy_size =
            MIN2(operation->input_tensor_sizes[input] - copied,
                 (unsigned)UINT16_MAX);
         struct etna_operation *copy = calloc(1, sizeof(*copy));

         etna_ml_lower_copy(subgraph, copy_size, backing_size, copied,
                            output_offset + copied, copy);
         copy->input_tensor_sizes[0] =
            operation->input_tensor_sizes[input];
         copy->input_tensors[0] = input_tensors[input];
         copy->output_tensors[0] = staging;
         list_addtail(&copy->link, etna_operations);
         copied += copy_size;
      }
      output_offset += operation->input_tensor_sizes[input];
   }

   etna_ml_copy_layout(subgraph, staging, input_tensors[0]);
   operation->input_tensors[0] = staging;
   operation->input_tensors[1] = staging;
   operation->inputs_staged = true;
}

static void
reference_tensor_with_offset(struct etna_ml_subgraph *subgraph,
                             unsigned src_tensor,
                             unsigned dst_tensor,
                             unsigned offset,
                             unsigned size)
{
   struct etna_ml_tensor *src = etna_ml_get_tensor(subgraph, src_tensor);
   struct etna_ml_tensor *dst = etna_ml_get_tensor(subgraph, dst_tensor);
   struct pipe_resource *old_res = dst->resource;
   unsigned old_dst_offset = dst->offset;
   struct etna_ml_tensor **tensors = util_dynarray_begin(&subgraph->tensors);
   unsigned num_tensors = util_dynarray_num_elements(&subgraph->tensors, struct etna_ml_tensor *);
   ML_DBG("src_tensor %d (%x) dst_tensor %d offset %d size %d\n", src_tensor, etna_bo_gpu_va(etna_buffer_resource(src->resource)->bo), dst_tensor, offset, size);

   assert((uint64_t)offset + size <= pipe_buffer_size(src->resource));
   if (old_res == src->resource) {
      dst->offset = offset;
      dst->size = size;
      return;
   }

   pipe_resource_reference(&dst->resource, src->resource);
   dst->offset = offset;
   dst->size = size;

   if (old_res) {
      for (int i = 0; i < num_tensors; i++) {
         if (etna_ml_get_resource(subgraph, i) == old_res) {
            int64_t new_offset = (int64_t)tensors[i]->offset + offset -
                                 old_dst_offset;

            assert(new_offset >= 0);
            assert((uint64_t)new_offset + tensors[i]->size <=
                   pipe_buffer_size(src->resource));
            pipe_resource_reference(&tensors[i]->resource, src->resource);
            tensors[i]->offset = new_offset;
         }
      }
   }
}

static void
recreate_tensor(struct etna_ml_subgraph *subgraph, unsigned idx, unsigned size)
{
   struct pipe_resource *old_res = etna_ml_get_resource(subgraph, idx);
   struct etna_ml_tensor **tensors = util_dynarray_begin(&subgraph->tensors);
   unsigned num_tensors = util_dynarray_num_elements(&subgraph->tensors, struct etna_ml_tensor *);
   struct pipe_resource *new_res;

   etna_ml_destroy_tensor(subgraph, idx);
   etna_ml_create_tensor(subgraph, idx, size);
   new_res = etna_ml_get_resource(subgraph, idx);

   if (old_res) {
      for (int i = 0; i < num_tensors; i++) {
         if (etna_ml_get_resource(subgraph, i) == old_res) {
            pipe_resource_reference(&tensors[i]->resource, new_res);
         }
      }
   }
}

static void
dump_graph(struct list_head *etna_operations)
{
   ML_DBG("\n");
   ML_DBG("dumping intermediate graph: %d operations\n", list_length(etna_operations));

   ML_DBG("\n");
   ML_DBG("%3s %-4s %3s %3s  %s\n", "idx", "type", "in", "out", "operation type-specific");
   ML_DBG("================================================================================================\n");
   unsigned i = 0;
   list_for_each_entry(struct etna_operation, operation, etna_operations, link) {
      switch(operation->type) {
      case ETNA_JOB_TYPE_TP:
         ML_DBG("%3d %-4s %3d %3d",
                i, "TP", operation->input_tensors[0], operation->output_tensors[0]);
         break;
      case ETNA_JOB_TYPE_NN:
         ML_DBG("%3d %-4s %3d %3d in2: %3d",
                i, "NN", operation->input_tensors[0], operation->output_tensors[0], operation->input_tensors[1]);
         break;
      case ETNA_JOB_TYPE_CONCAT:
         ML_DBG("%3d %-4s %3d %3d in2: %3d",
                i, "CONC", operation->input_tensors[0], operation->output_tensors[0], operation->input_tensors[1]);
         break;
      case ETNA_JOB_TYPE_SPLIT:
         ML_DBG("%3d %-4s %3d %3d out2: %3d",
                i, "SPLIT", operation->input_tensors[0], operation->output_tensors[0], operation->output_tensors[1]);
         break;
      case ETNA_JOB_TYPE_BYPASS:
         ML_DBG("%3d %-4s %3d %3d",
                i, "BYPASS", operation->input_tensors[0], operation->output_tensors[0]);
         break;
      }
      ML_DBG("\n");
      i++;
   }
   ML_DBG("\n");
}

static void
add_bypass(const struct pipe_ml_operation *poperation, unsigned input_tensor,
           struct etna_operation *operation, struct list_head *etna_operations)
{
   operation->type = ETNA_JOB_TYPE_BYPASS;
   operation->input_count = 1;
   operation->input_tensors[0] = input_tensor;
   operation->input_tensor_sizes[0] = poperation->input_tensors[0]->dims[1] *
                                      poperation->input_tensors[0]->dims[2] *
                                      poperation->input_tensors[0]->dims[3];
   operation->output_count = 1;
   operation->output_tensors[0] = poperation->output_tensors[0]->index;
   operation->output_tensor_sizes[0] = poperation->output_tensors[0]->dims[1] *
                                       poperation->output_tensors[0]->dims[2] *
                                       poperation->output_tensors[0]->dims[3];

   list_addtail(&operation->link, etna_operations);
}

static void
add_channel_slice(const struct pipe_ml_operation *poperation,
                  unsigned input_tensor, struct etna_operation *operation,
                  struct list_head *etna_operations)
{
   add_bypass(poperation, input_tensor, operation, etna_operations);
   operation->view_offset = poperation->slice.begin[3] *
                            poperation->input_tensors[0]->dims[1] *
                            poperation->input_tensors[0]->dims[2];
}

static bool
is_3d(struct pipe_tensor *tensor)
{
   return tensor->dims[1] > 1 &&
          tensor->dims[2] > 1 &&
          tensor->dims[3] > 1;
}

static bool
is_silu_pair(const struct pipe_ml_operation *operations, unsigned count,
             unsigned index)
{
   if (index + 1 >= count ||
       operations[index].type != PIPE_ML_OPERATION_TYPE_LOGISTIC ||
       operations[index + 1].type != PIPE_ML_OPERATION_TYPE_MUL)
      return false;

   const struct pipe_ml_operation *logistic = &operations[index];
   const struct pipe_ml_operation *mul = &operations[index + 1];
   if (logistic->input_count != 1 || logistic->output_count != 1 ||
       mul->input_count != 2 || mul->output_count != 1)
      return false;

   unsigned input = logistic->input_tensors[0]->index;
   unsigned sigmoid = logistic->output_tensors[0]->index;

   return (mul->input_tensors[0]->index == input &&
           mul->input_tensors[1]->index == sigmoid) ||
          (mul->input_tensors[1]->index == input &&
           mul->input_tensors[0]->index == sigmoid);
}

/** Tensor layout inference:
  * - Graph inputs are in NHWC order.
  * - Graph outputs are expected in NHWC order.
  * - Element-wise operations don't care about the layout.
  * - Other operations expect the tensors in NCHW order (if input_channels > 1) and their outputs are in NCHW order.
  * - Implicit transposes and detransposes are the only operations that change channel order.
  * - Explicit transposes and detransposes are ignored.
  */

static void
lower_operations(struct etna_ml_subgraph *subgraph,
                 const struct pipe_ml_operation *poperations,
                 unsigned count,
                 struct list_head *etna_operations)
{
   unsigned tensor_count = util_dynarray_num_elements(
      &subgraph->tensors, struct etna_ml_tensor *);
   unsigned *internal_aliases = malloc(tensor_count *
                                       sizeof(*internal_aliases));
   for (unsigned i = 0; i < tensor_count; i++)
      internal_aliases[i] = UINT_MAX;

   for (unsigned i = 0; i < count; i++) {
      const struct pipe_ml_operation *poperation = &poperations[i];
      const struct pipe_ml_operation *output_operation = poperation;
      struct etna_operation *operation = calloc(1, sizeof(*operation));
      assert(poperation->input_count <= MAX_TENSORS);
      unsigned input_tensors[MAX_TENSORS] = {};

      for (int i = 0; i < poperation->input_count; i++) {
         unsigned logical_tensor = poperation->input_tensors[i]->index;
         unsigned physical_tensor = internal_aliases[logical_tensor] !=
                                       UINT_MAX ?
                                    internal_aliases[logical_tensor] :
                                    logical_tensor;
         struct etna_ml_tensor *tensor =
            etna_ml_get_tensor(subgraph, physical_tensor);
         enum etna_ml_tensor_layout operation_layout = ETNA_ML_LAYOUT_ANY;

         if (poperation->type == PIPE_ML_OPERATION_TYPE_CONVOLUTION ||
             poperation->type == PIPE_ML_OPERATION_TYPE_FULLY_CONNECTED ||
             poperation->type == PIPE_ML_OPERATION_TYPE_ADD ||
             poperation->type == PIPE_ML_OPERATION_TYPE_SUBTRACT ||
             poperation->type == PIPE_ML_OPERATION_TYPE_CONCATENATION ||
             poperation->type == PIPE_ML_OPERATION_TYPE_STRIDED_SLICE)
            operation_layout = ETNA_ML_LAYOUT_NCHW;

         if (!etna_ml_find_producer(poperations, count, poperation->input_tensors[i]->index)) {
            /* In TensorFlow Lite, graph inputs are in channel-last */
            tensor->act_layout = ETNA_ML_LAYOUT_NHWC;
            tensor->exp_layout = ETNA_ML_LAYOUT_NHWC;
         }

         input_tensors[i] = physical_tensor;

         if (poperation->input_tensors[i]->data != NULL)
            continue;

         if (operation_layout != ETNA_ML_LAYOUT_ANY &&
             tensor->act_layout != operation_layout) {
            ML_DBG("Adding transpose.\n");
            struct etna_operation *transpose = calloc(1, sizeof(*transpose));
            etna_ml_lower_transpose(subgraph, poperation->input_tensors[i], transpose);
            transpose->input_tensors[0] = input_tensors[i];
            transpose->output_tensors[0] = etna_ml_allocate_tensor(subgraph);
            input_tensors[i] = transpose->output_tensors[0];
            list_addtail(&transpose->link, etna_operations);

            struct etna_ml_tensor *transposed_tensor = etna_ml_get_tensor(subgraph, input_tensors[i]);
            transposed_tensor->exp_layout = tensor->exp_layout;
            transposed_tensor->act_layout = operation_layout;
         }

         struct etna_ml_tensor *tensor2 = etna_ml_get_tensor(subgraph, input_tensors[i]);
         ML_DBG("operation %d input tensor %d layouts %d %d.\n", poperation->type, input_tensors[i], tensor2->exp_layout, tensor2->act_layout);
      }

      switch(poperation->type) {
         case PIPE_ML_OPERATION_TYPE_CONVOLUTION: {
            if (needs_reshuffle(subgraph, poperation)) {
               ML_DBG("Adding reshuffle for convolution operation.\n");
               struct etna_operation *reshuffle = calloc(1, sizeof(*reshuffle));
               etna_ml_lower_reshuffle(subgraph, poperation, reshuffle);
               reshuffle->input_tensors[0] = input_tensors[0];
               reshuffle->output_tensors[0] = etna_ml_allocate_tensor(subgraph);
               input_tensors[0] = reshuffle->output_tensors[0];
               list_addtail(&reshuffle->link, etna_operations);
               etna_ml_copy_layout(subgraph, reshuffle->output_tensors[0], reshuffle->input_tensors[0]);
            }

            ML_DBG("Adding convolution.\n");
            etna_ml_lower_convolution(subgraph, poperation, operation);
            operation->input_tensors[0] = input_tensors[0];
            operation->output_tensors[0] = poperation->output_tensors[0]->index;
            input_tensors[0] = operation->output_tensors[0];
            list_addtail(&operation->link, etna_operations);
            etna_ml_copy_layout(subgraph, operation->output_tensors[0], operation->input_tensors[0]);

            break;
         }
         case PIPE_ML_OPERATION_TYPE_ADD: {
            etna_ml_lower_add(subgraph, poperation, operation);
            stage_binary_inputs(subgraph, poperations, count, poperation,
                                input_tensors, operation, etna_operations);
            operation->output_tensors[0] = poperation->output_tensors[0]->index;
            list_addtail(&operation->link, etna_operations);

            break;
         }
         case PIPE_ML_OPERATION_TYPE_CONCATENATION: {
            operation->type = ETNA_JOB_TYPE_CONCAT;
            assert(poperation->input_count <= MAX_TENSORS);
            for (int i = 0; i < poperation->input_count; i++) {
               operation->input_tensors[i] = input_tensors[i];
               operation->input_tensor_sizes[i] = poperation->input_tensors[i]->dims[1] *
                                                  poperation->input_tensors[i]->dims[2] *
                                                  poperation->input_tensors[i]->dims[3];
            }
            operation->input_count = poperation->input_count;

            operation->output_tensors[0] = poperation->output_tensors[0]->index;
            operation->output_width = poperation->output_tensors[0]->dims[1];
            operation->output_height = poperation->output_tensors[0]->dims[2];
            operation->output_channels = poperation->output_tensors[0]->dims[3];
            operation->output_tensor_sizes[0] = operation->output_width *
                                                operation->output_height *
                                                operation->output_channels;

            list_addtail(&operation->link, etna_operations);

            break;
         }
         case PIPE_ML_OPERATION_TYPE_SPLIT: {
            operation->type = ETNA_JOB_TYPE_SPLIT;

            operation->input_tensors[0] = poperation->input_tensors[1]->index;
            operation->input_tensor_sizes[0] = poperation->input_tensors[1]->dims[1] *
                                               poperation->input_tensors[1]->dims[2] *
                                               poperation->input_tensors[1]->dims[3];

            assert(poperation->output_count <= MAX_TENSORS);
            for (int i = 0; i < poperation->output_count; i++) {
               operation->output_tensors[i] = poperation->output_tensors[i]->index;
               operation->output_tensor_sizes[i] = poperation->output_tensors[i]->dims[1] *
                                                   poperation->output_tensors[i]->dims[2] *
                                                   poperation->output_tensors[i]->dims[3];
            }
            operation->output_count = poperation->output_count;

            list_addtail(&operation->link, etna_operations);

            break;
         }
         case PIPE_ML_OPERATION_TYPE_PAD: {
            ML_DBG("Adding pad operation.\n");
            etna_ml_lower_pad(subgraph, poperation, operation);
            operation->input_tensors[0] = input_tensors[0];
            operation->output_tensors[0] = poperation->output_tensors[0]->index;
            list_addtail(&operation->link, etna_operations);
            break;
         }
         case PIPE_ML_OPERATION_TYPE_FULLY_CONNECTED: {
            etna_ml_lower_fully_connected(subgraph, poperation, operation);
            operation->input_tensors[0] = input_tensors[0];
            operation->output_tensors[0] = poperation->output_tensors[0]->index;
            list_addtail(&operation->link, etna_operations);
            break;
         }
         case PIPE_ML_OPERATION_TYPE_RESHAPE: {
            add_bypass(poperation, input_tensors[0], operation, etna_operations);
            break;
         }
         case PIPE_ML_OPERATION_TYPE_STRIDED_SLICE: {
            add_channel_slice(poperation, input_tensors[0], operation,
                              etna_operations);
            break;
         }
         case PIPE_ML_OPERATION_TYPE_RELU: {
            etna_ml_lower_relu(subgraph, poperation, poperation->input_tensors[0], operation);
            operation->input_tensors[0] = input_tensors[0];
            operation->output_tensors[0] = poperation->output_tensors[0]->index;
            list_addtail(&operation->link, etna_operations);
            break;
         }
         case PIPE_ML_OPERATION_TYPE_ABSOLUTE: {
            etna_ml_lower_absolute(subgraph, poperation, operation);
            operation->input_tensors[0] = input_tensors[0];
            operation->output_tensors[0] = poperation->output_tensors[0]->index;
            list_addtail(&operation->link, etna_operations);
            break;
         }
         case PIPE_ML_OPERATION_TYPE_LOGISTIC: {
            if (is_silu_pair(poperations, count, i)) {
               const struct pipe_ml_operation *mul = &poperations[i + 1];
               etna_ml_lower_silu(subgraph, poperation, mul, operation);
               operation->input_tensors[0] = input_tensors[0];
               operation->output_tensors[0] =
                  mul->output_tensors[0]->index;
               output_operation = mul;
               i++;
            } else {
               etna_ml_lower_logistic(subgraph, poperation, operation);
               operation->input_tensors[0] = input_tensors[0];
               operation->output_tensors[0] =
                  poperation->output_tensors[0]->index;
            }
            list_addtail(&operation->link, etna_operations);
            break;
         }
         case PIPE_ML_OPERATION_TYPE_MUL:
            UNREACHABLE("MUL must be paired with a preceding Logistic");
         case PIPE_ML_OPERATION_TYPE_SUBTRACT: {
            etna_ml_lower_add(subgraph, poperation, operation);
            stage_binary_inputs(subgraph, poperations, count, poperation,
                                input_tensors, operation, etna_operations);
            operation->output_tensors[0] = poperation->output_tensors[0]->index;
            list_addtail(&operation->link, etna_operations);
            break;
         }
         case PIPE_ML_OPERATION_TYPE_TRANSPOSE: {
            bool to_channels_first =
               poperation->transpose.perm[0] == 0 &&
               poperation->transpose.perm[1] == 3 &&
               poperation->transpose.perm[2] == 1 &&
               poperation->transpose.perm[3] == 2;
            bool matrix_transpose =
               poperation->transpose.perm[0] == 0 &&
               poperation->transpose.perm[1] == 1 &&
               poperation->transpose.perm[2] == 3 &&
               poperation->transpose.perm[3] == 2;
            struct etna_ml_tensor *input_tensor =
               etna_ml_get_tensor(subgraph, input_tensors[0]);

            if (to_channels_first &&
                input_tensor->act_layout == ETNA_ML_LAYOUT_NCHW) {
               add_bypass(poperation, input_tensors[0], operation,
                          etna_operations);
               struct etna_ml_tensor *output_tensor =
                  etna_ml_get_tensor(subgraph,
                                     operation->output_tensors[0]);
               output_tensor->exp_layout = ETNA_ML_LAYOUT_NCHW;
               output_tensor->act_layout = ETNA_ML_LAYOUT_NCHW;
               break;
            } else if (to_channels_first) {
               etna_ml_lower_transpose(subgraph,
                                       poperation->input_tensors[0],
                                       operation);
            } else if (matrix_transpose) {
               unsigned matrices = poperation->input_tensors[0]->dims[0] *
                                   poperation->input_tensors[0]->dims[1];
               unsigned matrix_size =
                  poperation->input_tensors[0]->dims[2] *
                  poperation->input_tensors[0]->dims[3];

               for (unsigned matrix = 0; matrix < matrices; matrix++) {
                  struct etna_operation *matrix_operation =
                     matrix == 0 ? operation :
                                   calloc(1, sizeof(*matrix_operation));
                  etna_ml_lower_matrix_transpose(
                     subgraph, poperation->input_tensors[0],
                     poperation->output_tensors[0], matrix_operation);
                  matrix_operation->input_tensors[0] = input_tensors[0];
                  matrix_operation->output_tensors[0] =
                     poperation->output_tensors[0]->index;
                  matrix_operation->view_offset = matrix * matrix_size;
                  list_addtail(&matrix_operation->link, etna_operations);
               }
               break;
            } else {
               etna_ml_lower_detranspose(
                  subgraph, poperation->output_tensors[0], operation);
            }

            operation->input_tensors[0] = input_tensors[0];
            operation->output_tensors[0] =
               poperation->output_tensors[0]->index;
            list_addtail(&operation->link, etna_operations);

            break;
         }
         default:
            UNREACHABLE("Unsupported ML operation type");
      }

      for (int i = 0; i < output_operation->output_count; i++) {
         unsigned logical_output =
            output_operation->output_tensors[i]->index;
         struct etna_ml_tensor *tensor =
            etna_ml_get_tensor(subgraph, logical_output);
         if (tensor->exp_layout == ETNA_ML_LAYOUT_ANY &&
             tensor->act_layout == ETNA_ML_LAYOUT_ANY) {
            ML_DBG("Copying layout to output tensor %d.\n",
                   logical_output);
            etna_ml_copy_layout(subgraph, logical_output,
                                operation->input_tensors[0]);
         }

         ML_DBG("type %d i %d tensor %d layout %d == %d\n",
                output_operation->type, i, logical_output,
                tensor->exp_layout,
                tensor->act_layout);
         bool has_internal_consumer =
            etna_ml_find_consumer(poperations, count, logical_output) != NULL;
         if ((!has_internal_consumer ||
              output_operation->output_tensors[i]->is_external_output) &&
             is_3d(output_operation->output_tensors[i]) &&
             tensor->exp_layout != tensor->act_layout) {
            ML_DBG("Adding detranspose.\n");
            struct etna_operation *detranspose =
               calloc(1, sizeof(*detranspose));
            etna_ml_lower_detranspose(
               subgraph, output_operation->output_tensors[i], detranspose);
            unsigned internal_output = etna_ml_allocate_tensor(subgraph);
            etna_ml_copy_layout(subgraph, internal_output, logical_output);
            operation->output_tensors[i] = internal_output;
            detranspose->input_tensors[0] = internal_output;
            detranspose->output_tensors[0] = logical_output;
            tensor->exp_layout = ETNA_ML_LAYOUT_NHWC;
            tensor->act_layout = ETNA_ML_LAYOUT_NHWC;
            if (has_internal_consumer)
               internal_aliases[logical_output] = internal_output;
            list_addtail(&detranspose->link, etna_operations);
         }
      }
   }

   free(internal_aliases);

   list_for_each_entry(struct etna_operation, operation, etna_operations, link) {
      if (operation->type == ETNA_JOB_TYPE_CONCAT) {
         etna_ml_create_tensor(subgraph, operation->output_tensors[0], operation->output_tensor_sizes[0]);

         unsigned offset = 0;
         for (int i = 0; i < operation->input_count; i++) {
            reference_tensor_with_offset(subgraph,
                                       operation->output_tensors[0],
                                       operation->input_tensors[i],
                                       offset,
                                       operation->input_tensor_sizes[i]);
            offset += operation->input_tensor_sizes[i];
         }
      } else if (operation->type == ETNA_JOB_TYPE_SPLIT) {
         etna_ml_create_tensor(subgraph, operation->input_tensors[0], operation->input_tensor_sizes[0]);

         unsigned offset = 0;
         for (int i = 0; i < operation->output_count; i++) {
            reference_tensor_with_offset(subgraph,
                                         operation->input_tensors[0],
                                         operation->output_tensors[i],
                                         offset,
                                         operation->output_tensor_sizes[i]);
            offset += operation->output_tensor_sizes[i];
         }
      } else if (operation->type == ETNA_JOB_TYPE_NN && operation->input_count > 1) { /* Add or Subtraction */
         if (operation->inputs_staged) {
            etna_ml_create_tensor(subgraph, operation->input_tensors[0],
                                  operation->input_tensor_sizes[0] +
                                     operation->input_tensor_sizes[1]);
            continue;
         }

         recreate_tensor(subgraph, operation->input_tensors[0], operation->input_tensor_sizes[0] +
                                                                        operation->input_tensor_sizes[1]);
         /* ADD consumes both operands from one contiguous allocation, but the
          * first tensor remains a view over only the first operand.
          */
         etna_ml_get_tensor(subgraph, operation->input_tensors[0])->size =
            operation->input_tensor_sizes[0];
         reference_tensor_with_offset(subgraph,
                                      operation->input_tensors[0],
                                      operation->input_tensors[1],
                                      operation->input_tensor_sizes[0],
                                      operation->input_tensor_sizes[1]);
      } else if (operation->type == ETNA_JOB_TYPE_BYPASS) {
         etna_ml_create_tensor(subgraph, operation->input_tensors[0], operation->input_tensor_sizes[0]);
         unsigned offset =
            etna_ml_get_offset(subgraph, operation->input_tensors[0]) +
            operation->view_offset;
         reference_tensor_with_offset(subgraph,
                                      operation->input_tensors[0],
                                      operation->output_tensors[0],
                                      offset,
                                      operation->output_tensor_sizes[0]);
      } else {
         for (int i = 0; i < operation->input_count; i++)
            etna_ml_create_tensor(subgraph, operation->input_tensors[i], operation->input_tensor_sizes[i]);
      }
   }

   /* Create any output tensors that aren't inputs to other operations, these
    * are the outputs of the graph.
    */
   ML_DBG("Ensuring all output tensors have their memory backing.\n");
   list_for_each_entry(struct etna_operation, operation, etna_operations, link) {
      struct pipe_resource *res = etna_ml_get_resource(subgraph, operation->output_tensors[0]);
      if (res != NULL)
         continue;

      etna_ml_create_tensor(subgraph, operation->output_tensors[0], operation->output_tensor_sizes[0]);
   }

   if (DBG_ENABLED(ETNA_DBG_ML_MSGS))
      dump_graph(etna_operations);
}

static unsigned
count_tensors(const struct pipe_ml_operation *poperations,
              unsigned count)
{
   unsigned tensor_count = 0;

   for (unsigned i = 0; i < count; i++) {
      const struct pipe_ml_operation *poperation = &poperations[i];

      for (unsigned j = 0; j < poperation->input_count; j++)
         tensor_count = MAX2(tensor_count, poperation->input_tensors[j]->index);

      for (unsigned j = 0; j < poperation->output_count; j++)
         tensor_count = MAX2(tensor_count, poperation->output_tensors[j]->index);

      switch (poperation->type) {
      case PIPE_ML_OPERATION_TYPE_CONVOLUTION:
         tensor_count = MAX2(tensor_count, poperation->conv.weight_tensor->index);
         tensor_count = MAX2(tensor_count, poperation->conv.bias_tensor->index);
         break;
      case PIPE_ML_OPERATION_TYPE_FULLY_CONNECTED:
         tensor_count = MAX2(tensor_count, poperation->fcon.weight_tensor->index);
         tensor_count = MAX2(tensor_count, poperation->fcon.bias_tensor->index);
         break;
      case PIPE_ML_OPERATION_TYPE_PAD:
      case PIPE_ML_OPERATION_TYPE_SUBTRACT:
      case PIPE_ML_OPERATION_TYPE_ADD:
      case PIPE_ML_OPERATION_TYPE_CONCATENATION:
      case PIPE_ML_OPERATION_TYPE_SPLIT:
      case PIPE_ML_OPERATION_TYPE_RESHAPE:
      case PIPE_ML_OPERATION_TYPE_RELU:
      case PIPE_ML_OPERATION_TYPE_ABSOLUTE:
      case PIPE_ML_OPERATION_TYPE_LOGISTIC:
      case PIPE_ML_OPERATION_TYPE_MUL:
      case PIPE_ML_OPERATION_TYPE_TRANSPOSE:
      case PIPE_ML_OPERATION_TYPE_STRIDED_SLICE:
         break;
      default:
         UNREACHABLE("Unsupported ML operation type");
      }
   }

   return tensor_count + 1;
}

static bool
tensor_quantization_supported(const struct pipe_tensor *tensor)
{
   /*
    * Per-axis quantization not supported, for details see:
    * https://ai.google.dev/edge/litert/models/quantization_spec#per-axis_vs_per-tensor
    */
   return tensor->scales == NULL && tensor->zero_points == NULL;
}

static bool
per_axis_zero_points_are_zero(const struct pipe_tensor *tensor)
{
   if (!tensor->zero_points ||
       tensor->zero_point_count != tensor->scale_count)
      return false;

   for (unsigned i = 0; i < tensor->zero_point_count; i++) {
      if (tensor->zero_points[i] != 0)
         return false;
   }

   return true;
}

static bool
convolution_quantization_supported(const struct pipe_ml_operation *operation)
{
   const struct pipe_tensor *input = operation->input_tensors[0];
   const struct pipe_tensor *weights = operation->conv.weight_tensor;
   const struct pipe_tensor *bias = operation->conv.bias_tensor;
   const struct pipe_tensor *output = operation->output_tensors[0];

   if (!tensor_quantization_supported(input) ||
       !tensor_quantization_supported(output))
      return false;

   bool weights_per_tensor = tensor_quantization_supported(weights);
   bool bias_per_tensor = tensor_quantization_supported(bias);
   if (weights_per_tensor || bias_per_tensor)
      return weights_per_tensor && bias_per_tensor;

   unsigned quantized_dimension = operation->conv.depthwise ? 3 : 0;
   unsigned output_channels = weights->dims[quantized_dimension];
   if (weights->quantized_dimension != quantized_dimension ||
       bias->quantized_dimension != 0 ||
       weights->scale_count != output_channels ||
       bias->scale_count != output_channels ||
       !per_axis_zero_points_are_zero(weights) ||
       !per_axis_zero_points_are_zero(bias))
      return false;

   for (unsigned channel = 0; channel < output_channels; channel++) {
      if (!isfinite(weights->scales[channel]) ||
          weights->scales[channel] <= 0.0f ||
          !isfinite(bias->scales[channel]) ||
          bias->scales[channel] <= 0.0f)
         return false;

      float expected_bias_scale = input->scale * weights->scales[channel];
      float tolerance = MAX2(fabsf(expected_bias_scale) * 1e-5f, 1e-12f);
      if (fabsf(bias->scales[channel] - expected_bias_scale) > tolerance)
         return false;
   }

   return true;
}

static bool
convolution_activation_supported(const struct pipe_ml_operation *operation)
{
   const struct pipe_tensor *output = operation->output_tensors[0];
   int max = output->is_signed ? INT8_MAX : UINT8_MAX;

   return operation->conv.activation_max >= max;
}

static bool
elementwise_operation_supported(const struct pipe_ml_operation *operation)
{
   if (operation->input_count != 2 || operation->output_count != 1 ||
       operation->input_tensors[0]->type_size != 1 ||
       operation->input_tensors[1]->type_size != 1 ||
       operation->output_tensors[0]->type_size != 1 ||
       operation->input_tensors[0]->data ||
       operation->input_tensors[1]->data)
      return false;

   for (unsigned d = 0; d < ARRAY_SIZE(operation->input_tensors[0]->dims);
        d++) {
      if (operation->input_tensors[0]->dims[d] !=
             operation->input_tensors[1]->dims[d] ||
          operation->input_tensors[0]->dims[d] !=
             operation->output_tensors[0]->dims[d])
         return false;
   }

   return true;
}

static bool
operation_tensors_are_byte_sized(const struct pipe_ml_operation *operation)
{
   for (unsigned i = 0; i < operation->input_count; i++)
      if (operation->input_tensors[i]->type_size != 1)
         return false;

   for (unsigned i = 0; i < operation->output_count; i++)
      if (operation->output_tensors[i]->type_size != 1)
         return false;

   return true;
}

static bool
operation_data_tensor_is_byte_sized(const struct pipe_ml_operation *operation,
                                    unsigned input)
{
   if (input >= operation->input_count ||
       operation->input_tensors[input]->type_size != 1)
      return false;

   for (unsigned i = 0; i < operation->output_count; i++)
      if (operation->output_tensors[i]->type_size != 1)
         return false;

   return true;
}

static bool
operation_tensors_have_rank(const struct pipe_ml_operation *operation,
                            unsigned rank)
{
   for (unsigned i = 0; i < operation->input_count; i++)
      if (operation->input_tensors[i]->rank != rank)
         return false;

   for (unsigned i = 0; i < operation->output_count; i++)
      if (operation->output_tensors[i]->rank != rank)
         return false;

   return true;
}

bool
etna_ml_operation_supported(struct pipe_ml_device *pdevice,
                            const struct pipe_ml_operation *operation)
{
   bool supported = false;

   switch (operation->type) {
      case PIPE_ML_OPERATION_TYPE_CONVOLUTION: {
         struct pipe_tensor *input_tensor = operation->input_tensors[0];
         struct pipe_tensor *weight_tensor = operation->conv.weight_tensor;
         struct pipe_tensor *output_tensor = operation->output_tensors[0];
         const unsigned max_image_dimension = (1u << 13) - 1;
         bool image_dimensions_supported =
            input_tensor->dims[1] <= max_image_dimension &&
            input_tensor->dims[2] <= max_image_dimension &&
            output_tensor->dims[1] <= max_image_dimension &&
            output_tensor->dims[2] <= max_image_dimension;
         bool channel_dimensions_supported =
            is_depthwise_convolution(operation) ||
            weight_tensor->dims[3] == input_tensor->dims[3];

         if (image_dimensions_supported &&
             tensor_quantization_supported(input_tensor) &&
             tensor_quantization_supported(output_tensor) &&
             convolution_quantization_supported(operation) &&
             channel_dimensions_supported &&
             operation->conv.dilation_width_factor == 1 &&
             operation->conv.dilation_height_factor == 1 &&
             convolution_activation_supported(operation)) {
            supported = true;
         }
         break;
      }
      case PIPE_ML_OPERATION_TYPE_ADD: {
         struct etna_screen *screen = etna_ml_device_screen(pdevice);
         supported = screen->specs.nn_core_version >= 7 &&
                     elementwise_operation_supported(operation);
         break;
      }
      case PIPE_ML_OPERATION_TYPE_SUBTRACT: {
         struct etna_screen *screen = etna_ml_device_screen(pdevice);
         supported = screen->specs.nn_core_version >= 8 &&
                     elementwise_operation_supported(operation);
         break;
      }
      case PIPE_ML_OPERATION_TYPE_CONCATENATION: {
         supported = operation_tensors_are_byte_sized(operation) &&
                     operation_tensors_have_rank(operation, 4);

         if (operation->conc.axis != 3 &&
             operation->conc.axis != -1)
            supported = false;

         break;
      }
      case PIPE_ML_OPERATION_TYPE_SPLIT: {
         supported = operation_data_tensor_is_byte_sized(operation, 1);

         if (operation->input_tensors[1]->rank != 4)
            supported = false;

         for (unsigned i = 0; i < operation->output_count; i++)
            if (operation->output_tensors[i]->rank != 4)
               supported = false;

         if (operation->conc.axis != 3 &&
             operation->conc.axis != -1)
            supported = false;

         unsigned output_channels = operation->output_tensors[0]->dims[3];
         for (unsigned i = 1; i < operation->output_count; i++)
            if (output_channels != operation->output_tensors[i]->dims[3])
               supported = false;

         break;
      }
      case PIPE_ML_OPERATION_TYPE_PAD: {
         supported = operation_data_tensor_is_byte_sized(operation, 0) &&
                     operation->pad.before_x <= 2 &&
                     operation->pad.after_x <= 2 &&
                     operation->pad.before_y <= 2 &&
                     operation->pad.after_y <= 2 &&
                     operation->pad.before_z <= 2 &&
                     operation->pad.after_z <= 2;
         break;
      }
      case PIPE_ML_OPERATION_TYPE_FULLY_CONNECTED: {
         supported = operation->input_tensors[0]->dims[3] < 1280;
         break;
      }
      case PIPE_ML_OPERATION_TYPE_TRANSPOSE: {
         if (!operation_data_tensor_is_byte_sized(operation, 0))
            break;

         if (operation->transpose.perm[0] == 0 &&
             operation->transpose.perm[1] == 3 &&
             operation->transpose.perm[2] == 1 &&
             operation->transpose.perm[3] == 2)
            supported = true;  /* Channels-last to channels-first */
         if (operation->transpose.perm[0] == 0 &&
             operation->transpose.perm[1] == 2 &&
             operation->transpose.perm[2] == 3 &&
             operation->transpose.perm[3] == 1)
            supported = true;  /* Channels-first to channels-last */
         if (operation->transpose.perm[0] == 0 &&
             operation->transpose.perm[1] == 1 &&
             operation->transpose.perm[2] == 3 &&
             operation->transpose.perm[3] == 2) {
            const struct pipe_tensor *input = operation->input_tensors[0];
            const struct pipe_tensor *output = operation->output_tensors[0];

            supported = input->type_size == 1 && output->type_size == 1 &&
                        input->dims[0] == output->dims[0] &&
                        input->dims[1] == output->dims[1] &&
                        input->dims[2] == output->dims[3] &&
                        input->dims[3] == output->dims[2] &&
                        input->scale == output->scale &&
                        input->zero_point == output->zero_point &&
                        input->is_signed == output->is_signed;
         }
         break;
      }
      case PIPE_ML_OPERATION_TYPE_RESHAPE:
         supported = operation_data_tensor_is_byte_sized(operation, 0);
         break;
      case PIPE_ML_OPERATION_TYPE_STRIDED_SLICE: {
         const struct pipe_tensor *input = operation->input_tensors[0];
         const struct pipe_tensor *output = operation->output_tensors[0];

         supported = input->rank == 4 && output->rank == 4 &&
                     input->type_size == 1 && output->type_size == 1 &&
                     input->dims[0] == output->dims[0] &&
                     input->dims[1] == output->dims[1] &&
                     input->dims[2] == output->dims[2] &&
                     operation->slice.begin[0] == 0 &&
                     operation->slice.begin[1] == 0 &&
                     operation->slice.begin[2] == 0 &&
                     operation->slice.begin[3] >= 0 &&
                     operation->slice.end[0] == (int)input->dims[0] &&
                     operation->slice.end[1] == (int)input->dims[1] &&
                     operation->slice.end[2] == (int)input->dims[2] &&
                     operation->slice.end[3] ==
                        operation->slice.begin[3] + (int)output->dims[3] &&
                     operation->slice.end[3] <= (int)input->dims[3] &&
                     operation->slice.strides[0] == 1 &&
                     operation->slice.strides[1] == 1 &&
                     operation->slice.strides[2] == 1 &&
                     operation->slice.strides[3] == 1 &&
                     input->scale == output->scale &&
                     input->zero_point == output->zero_point &&
                     input->is_signed == output->is_signed;
         break;
      }
      case PIPE_ML_OPERATION_TYPE_RELU:
      case PIPE_ML_OPERATION_TYPE_ABSOLUTE:
      case PIPE_ML_OPERATION_TYPE_LOGISTIC:
         supported = operation_data_tensor_is_byte_sized(operation, 0);
         break;
      case PIPE_ML_OPERATION_TYPE_MUL:
         supported = elementwise_operation_supported(operation);
         break;
      default:
         return false;
   }

   return supported;
}

struct pipe_ml_subgraph *
etna_ml_subgraph_create(struct pipe_ml_device *pdevice,
                        const struct pipe_ml_operation *poperations,
                        unsigned count)
{
   struct etna_screen *screen = etna_ml_device_screen(pdevice);
   unsigned nn_core_count = etna_ml_get_core_info(screen)->nn_core_count;
   struct etna_ml_subgraph *subgraph;
   struct list_head operations;
   unsigned tensor_count;

   if (nn_core_count < 1) {
      fprintf(stderr, "We need at least 1 NN core to do anything useful.\n");
      abort();
   }

   subgraph = calloc(1, sizeof(*subgraph));
   tensor_count = count_tensors(poperations, count);

   list_inithead(&operations);

   subgraph->base.device = pdevice;
   subgraph->screen = screen;
   subgraph->operations = UTIL_DYNARRAY_INIT;

   subgraph->tensors = UTIL_DYNARRAY_INIT;
   if (!util_dynarray_resize(&subgraph->tensors, struct etna_ml_tensor*, tensor_count))
      return NULL;
   memset(util_dynarray_begin(&subgraph->tensors), 0, subgraph->tensors.size);

   lower_operations(subgraph, poperations, count, &operations);

   list_for_each_entry(struct etna_operation, operation, &operations, link) {
      struct etna_vip_instruction instruction = {0};

      switch(operation->type) {
         case ETNA_JOB_TYPE_NN:
            etna_ml_compile_operation_nn(subgraph, operation, &instruction);
            break;
         case ETNA_JOB_TYPE_TP:
            etna_ml_compile_operation_tp(subgraph, operation, &instruction);
            break;
         case ETNA_JOB_TYPE_CONCAT:
         case ETNA_JOB_TYPE_SPLIT:
         case ETNA_JOB_TYPE_BYPASS:
            continue;
      }

      util_dynarray_append(&subgraph->operations, instruction);
   }

   list_for_each_entry_safe(struct etna_operation, operation, &operations, link) {
      free(operation->weight_tensor);
      free(operation->bias_tensor);
      free(operation);
   }

   return &subgraph->base;
}

static void
dump_buffer(const uint8_t *ptr, char *name, int operation_nr, int suboperation_nr, int offset, unsigned size)
{
   char buffer[255];

   snprintf(buffer, sizeof(buffer), "mesa-%s-%03u-%03u.bin", name, operation_nr, suboperation_nr);

   ML_DBG("Dumping buffer from 0x%lx at offset %d with size %d to %s\n", ptr, offset, size, buffer);

   FILE *f = fopen(buffer, "wb");
   assert(f);
   fwrite(ptr + offset, 1, size, f);
   if(ferror(f)) {
      ML_DBG("Error in writing to file: %s\n", strerror(errno));
   }
   fflush(f);
   fclose(f);
}

static void
dump_bo(struct etna_bo *bo, char *name, int operation_nr, int suboperation_nr, int offset, int size)
{
   const uint8_t *map = etna_bo_map(bo);
   if (size == 0)
      size = etna_bo_size(bo) - offset;
   dump_buffer(map, name, operation_nr, suboperation_nr, offset, size);
}

static void
init_npu(struct pipe_context *pctx)
{
   struct etna_context *ctx = etna_context(pctx);
   struct etna_cmd_stream *stream = ctx->stream;

   /* These zeroes match the blob's cmdstream. They are here to make diff'ing easier.*/
   etna_cmd_stream_emit(stream, 0x0);
   etna_cmd_stream_emit(stream, 0x0);
   etna_cmd_stream_emit(stream, 0x0);
   etna_cmd_stream_emit(stream, 0x0);
   etna_cmd_stream_emit(stream, 0x0);
   etna_cmd_stream_emit(stream, 0x0);
   etna_cmd_stream_emit(stream, 0x0);
   etna_cmd_stream_emit(stream, 0x0);

   etna_set_state(stream, VIVS_PA_SYSTEM_MODE, VIVS_PA_SYSTEM_MODE_PROVOKING_VERTEX_LAST |
                                               VIVS_PA_SYSTEM_MODE_HALF_PIXEL_CENTER);
   etna_set_state(stream, VIVS_GL_API_MODE, VIVS_GL_API_MODE_OPENCL);

   etna_cmd_stream_emit(stream, 0x0);
   etna_cmd_stream_emit(stream, 0x0);

   pctx->flush(pctx, NULL, 0);
}

static void
close_batch(struct pipe_context *pctx)
{
   struct etna_context *ctx = etna_context(pctx);
   struct etna_cmd_stream *stream = ctx->stream;

   unsigned cache = VIVS_GL_FLUSH_CACHE_DEPTH | VIVS_GL_FLUSH_CACHE_COLOR | VIVS_GL_FLUSH_CACHE_UNK10;
   if (!DBG_ENABLED(ETNA_DBG_NPU_PARALLEL))
      cache |= VIVS_GL_FLUSH_CACHE_UNK11 | VIVS_GL_FLUSH_CACHE_SHADER_L1;

   etna_set_state(stream, VIVS_GL_FLUSH_CACHE, cache);
   etna_set_state(stream, VIVS_GL_FLUSH_CACHE, cache);

   etna_cmd_stream_emit(stream, 0x0);
   etna_cmd_stream_emit(stream, 0x0);

   ctx->dirty = 0;
}

void
etna_ml_subgraph_invoke(struct pipe_context *pctx, struct pipe_ml_subgraph *psubgraph,
                        unsigned inputs_count, unsigned input_idxs[], void *inputs[],
                        bool is_signed[])
{
   struct etna_context *ctx = etna_context(pctx);
   unsigned tp_core_count = etna_ml_get_core_info(ctx->screen)->tp_core_count;
   struct etna_ml_subgraph *subgraph = (struct etna_ml_subgraph *)(psubgraph);
   struct etna_cmd_stream *stream = ctx->stream;
   static bool is_initialized = false;

   if (!is_initialized) {
      init_npu(pctx);
      is_initialized = true;
   }

   if (!DBG_ENABLED(ETNA_DBG_NPU_NO_BATCHING)) {
      /* These zeroes match the blob's cmdstream. They are here to make diff'ing easier.*/
      etna_cmd_stream_emit(stream, 0x0);
      etna_cmd_stream_emit(stream, 0x0);
      etna_cmd_stream_emit(stream, 0x0);
      etna_cmd_stream_emit(stream, 0x0);
      etna_cmd_stream_emit(stream, 0x0);
      etna_cmd_stream_emit(stream, 0x0);
      etna_cmd_stream_emit(stream, 0x0);
      etna_cmd_stream_emit(stream, 0x0);
   }

   for (int i = 0; i < inputs_count; i++) {
      struct etna_ml_tensor *tensor = etna_ml_get_tensor(subgraph, input_idxs[i]);
      if (is_signed[i]) {
         struct pipe_transfer *dst_transfer;
         const uint8_t *src = inputs[i];
         uint8_t *dst_map;
         dst_map = pipe_buffer_map_range(pctx, tensor->resource, tensor->offset, tensor->size, PIPE_MAP_WRITE, &dst_transfer);
         assert(dst_map);
         for (unsigned k = 0; k < tensor->size; k++) {
            dst_map[k] = src[k] + 128;
         }
         pipe_buffer_unmap(pctx, dst_transfer);
      } else {
         pipe_buffer_write(pctx, tensor->resource, tensor->offset, tensor->size, inputs[i]);
      }
   }

   static unsigned i = 0;
   util_dynarray_foreach(&subgraph->operations, struct etna_vip_instruction, operation) {

      if (DBG_ENABLED(ETNA_DBG_DUMP_SHADERS)) {
         struct pipe_transfer *transfer = NULL;
         pipe_buffer_map(pctx, operation->input, PIPE_MAP_READ, &transfer);
         dump_bo(etna_buffer_resource(operation->input)->bo, "input", i, 0, operation->input_offset, 0);
         pipe_buffer_unmap(pctx, transfer);

         switch (operation->type) {
            case ETNA_JOB_TYPE_TP:
               for (unsigned j = 0; j < tp_core_count && operation->configs[j]; j++) {
                  dump_bo(operation->configs[j], "tp", i, j, 0, 0);
                  if (operation->pwl_lut)
                     dump_bo(operation->pwl_lut, "lut", i, j, 0, 0);
               }
               break;
            case ETNA_JOB_TYPE_NN:
               dump_bo(operation->configs[0], "nn", i, 0, 0, 0);
               dump_bo(operation->coefficients, "compressed", i, 0, 0, 0);
               break;
            default:
               UNREACHABLE("Unsupported ML operation type");
         }
      }

      if (DBG_ENABLED(ETNA_DBG_NPU_NO_BATCHING)) {
         /* These zeroes match the blob's cmdstream. They are here to make diff'ing easier.*/
         etna_cmd_stream_emit(stream, 0x0);
         etna_cmd_stream_emit(stream, 0x0);
         etna_cmd_stream_emit(stream, 0x0);
         etna_cmd_stream_emit(stream, 0x0);
         etna_cmd_stream_emit(stream, 0x0);
         etna_cmd_stream_emit(stream, 0x0);
         etna_cmd_stream_emit(stream, 0x0);
         etna_cmd_stream_emit(stream, 0x0);
      }

      for (unsigned j = 0; j < tp_core_count && operation->configs[j]; j++)
         etna_cmd_stream_ref_bo(stream, operation->configs[j], ETNA_RELOC_READ);
      if (operation->coefficients)
         etna_cmd_stream_ref_bo(stream, operation->coefficients, ETNA_RELOC_READ);
      if (operation->pwl_lut)
         etna_cmd_stream_ref_bo(stream, operation->pwl_lut, ETNA_RELOC_READ);
      etna_cmd_stream_ref_bo(stream, etna_buffer_resource(operation->input)->bo, ETNA_RELOC_READ);
      etna_cmd_stream_ref_bo(stream, etna_buffer_resource(operation->output)->bo, ETNA_RELOC_WRITE);

      switch (operation->type) {
         case ETNA_JOB_TYPE_TP:
            etna_ml_emit_operation_tp(pctx, subgraph, operation, i);
            break;
         case ETNA_JOB_TYPE_NN:
            etna_ml_emit_operation_nn(pctx, subgraph, operation, i);
            break;
         default:
            UNREACHABLE("Unsupported ML operation type");
      }

      if (DBG_ENABLED(ETNA_DBG_NPU_NO_BATCHING)) {
         ML_DBG("Running operation %d - %d\n", i, operation->type);
         close_batch(pctx);

         if (DBG_ENABLED(ETNA_DBG_DUMP_SHADERS))
            dump_buffer((uint8_t *)ctx->stream->buffer, "cmd", i, 0, 0, ctx->stream->offset * 4);

         pctx->flush(pctx, NULL, 0);

         if (DBG_ENABLED(ETNA_DBG_DUMP_SHADERS)) {
            struct pipe_transfer *transfer = NULL;

            pipe_buffer_map(pctx, operation->output, PIPE_MAP_READ, &transfer);
            dump_bo(etna_buffer_resource(operation->output)->bo, "output", i, 0, operation->output_offset, 0);
            pipe_buffer_unmap(pctx, transfer);
         }

         stream = ctx->stream;
      }

      i++;
   }

   if (!DBG_ENABLED(ETNA_DBG_NPU_NO_BATCHING))
      close_batch(pctx);

   if (DBG_ENABLED(ETNA_DBG_FLUSH_ALL))
      pctx->flush(pctx, NULL, 0);
}

void
etna_ml_subgraph_read_outputs(struct pipe_context *context, struct pipe_ml_subgraph *psubgraph,
                              unsigned outputs_count, unsigned output_idxs[], void *outputs[],
                              bool is_signed[])
{
   struct etna_ml_subgraph *subgraph = (struct etna_ml_subgraph *)(psubgraph);
   unsigned operation_count = util_dynarray_num_elements(&subgraph->operations, struct etna_vip_instruction);
   struct etna_vip_instruction *last_operation;

   if (operation_count > 0) {
      last_operation = util_dynarray_element(&subgraph->operations,
                                             struct etna_vip_instruction,
                                             operation_count - 1);

      if (DBG_ENABLED(ETNA_DBG_ML_MSGS)) {
         long start, end;
         struct timespec time;

         clock_gettime(CLOCK_MONOTONIC, &time);
         start = (long)time.tv_sec * 1000 + (long)time.tv_nsec / 1000000;

         context->flush(context, NULL, 0);

         struct pipe_transfer *transfer = NULL;
         pipe_buffer_map(context, last_operation->output, PIPE_MAP_READ, &transfer);
         pipe_buffer_unmap(context, transfer);

         clock_gettime(CLOCK_MONOTONIC, &time);
         end = (long)time.tv_sec * 1000 + (long)time.tv_nsec / 1000000;
         ML_DBG("Running the NN job took %ld ms.\n", (end - start));
      } else
         context->flush(context, NULL, 0);
   }

   for (int i = 0; i < outputs_count; i++) {
      struct etna_ml_tensor *tensor =
         etna_ml_get_tensor(subgraph, output_idxs[i]);
      struct pipe_resource *res = tensor->resource;
      if (is_signed[i]) {
         struct pipe_transfer *src_transfer;
         uint8_t *src_map = pipe_buffer_map_range(context, res,
                                                  tensor->offset,
                                                  tensor->size,
                                                  PIPE_MAP_READ,
                                                  &src_transfer);
         assert(src_map);
         for (unsigned k = 0; k < tensor->size; k++)
            ((uint8_t *)outputs[i])[k] = src_map[k] - 128;
         pipe_buffer_unmap(context, src_transfer);
      } else {
         pipe_buffer_read(context, res, tensor->offset, tensor->size,
                          outputs[i]);
      }
   }
}

void
etna_ml_subgraph_destroy(struct pipe_ml_device *pdevice, struct pipe_ml_subgraph *psubgraph)
{
   struct etna_ml_subgraph *subgraph = (struct etna_ml_subgraph *)(psubgraph);

   util_dynarray_foreach(&subgraph->operations, struct etna_vip_instruction, operation) {
      for (unsigned j = 0; j < MAX_CONFIG_BOS && operation->configs[j]; j++)
         etna_bo_del(operation->configs[j]);
      etna_bo_del(operation->coefficients);
      etna_bo_del(operation->pwl_lut);
      pipe_resource_reference(&operation->input, NULL);
      pipe_resource_reference(&operation->output, NULL);
   }
   util_dynarray_fini(&subgraph->operations);

   util_dynarray_foreach(&subgraph->tensors, struct etna_ml_tensor*, tensor) {
      if (!*tensor)
         continue;
      pipe_resource_reference(&(*tensor)->resource, NULL);
      free(*tensor);
   }
   util_dynarray_fini(&subgraph->tensors);

   free(subgraph);
}
