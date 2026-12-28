/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <stdint.h>

#include "util/macros.h"

#include "pipe/p_state.h"

#include "codegen/thames_codegen.h"
#include "codegen/thames_coefs.h"
#include "thames_l2.h"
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
         bool is_constant = ptensor->data != NULL;

         if (!produced && !registered && !is_constant)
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

static unsigned
calc_tile_rows(unsigned height, unsigned width)
{
   unsigned rows = 1;

   for (unsigned candidate = 1; candidate <= height; candidate++)
      if (height % candidate == 0 && candidate * width <= NCHW_EDGE)
         rows = candidate;

   return rows;
}

static void
calc_shape(struct thames_operation *conversion, bool to_nchw,
           const struct thames_tensor *nhwc_tensor,
           const struct thames_tensor *nchw_tensor)
{
   const struct thames_shape *image = &conversion->ifm;
   const unsigned plane_stride = thames_tensor_get_plane_stride(nchw_tensor);
   struct thames_nchw *shape = &conversion->nchw;
   struct nchw_side nhwc = {0};
   struct nchw_side nchw = {0};
   unsigned block_channels;
   unsigned pixels;

   if (image->channels >= NCHW_EDGE) {
      shape->channel_blocks = DIV_ROUND_UP(image->channels, NCHW_EDGE);
      block_channels = NCHW_EDGE;
      shape->channel_block_clamped = image->channels % NCHW_EDGE != 0;
   } else {
      shape->channel_blocks = 1;
      block_channels = image->channels;
      shape->channel_block_clamped = false;
   }

   if (image->width >= NCHW_EDGE) {
      shape->tile_rows = 1;
      pixels = NCHW_EDGE;
      shape->tiles = DIV_ROUND_UP(image->width, NCHW_EDGE);
      shape->row_groups = image->height;
      shape->tile_clamped = image->width % NCHW_EDGE != 0;
   } else {
      shape->tile_rows = calc_tile_rows(image->height, image->width);
      pixels = shape->tile_rows * image->width;
      shape->tiles = 1;
      shape->row_groups = image->height / shape->tile_rows;
      shape->tile_clamped = false;
   }

   nhwc.channel_step = 1;
   nhwc.pixel_step = image->channels;
   nhwc.row_step = thames_tensor_get_row_pitch(nhwc_tensor);
   nhwc.vector_step = image->channels;
   nhwc.vectors = pixels;

   nchw.channel_step = plane_stride;
   nchw.pixel_step = 1;
   nchw.row_step = image->width;
   nchw.vector_step = plane_stride;
   nchw.vectors = block_channels;

   if (to_nchw) {
      shape->source = nhwc;
      shape->destination = nchw;
   } else {
      shape->source = nchw;
      shape->destination = nhwc;
   }

   shape->masked = shape->source.vectors < NCHW_EDGE;
}

static unsigned
calc_rgb_lane_start(unsigned channels, unsigned plane, unsigned vector)
{
   if (vector == 0)
      return 0;
   if (vector >= channels)
      return NCHW_EDGE;

   return DIV_ROUND_UP(NCHW_EDGE * vector - plane, channels);
}

static unsigned
find_or_add_mask_width(struct thames_nchw *shape, unsigned width)
{
   for (unsigned mask = 0; mask < shape->masks; mask++)
      if (shape->mask_width[mask] == width)
         return mask;

   assert(shape->masks < NCHW_RGB_MASKS);
   shape->mask_width[shape->masks] = width;

   return shape->masks++;
}

static void
calc_rgb_shape(struct thames_operation *conversion,
               const struct thames_tensor *nhwc_tensor,
               const struct thames_tensor *nchw_tensor)
{
   const struct thames_shape *image = &conversion->ifm;
   struct thames_nchw *shape = &conversion->nchw;

   shape->row_pitch = thames_tensor_get_row_pitch(nhwc_tensor);
   shape->plane_stride = thames_tensor_get_plane_stride(nchw_tensor);

   shape->tiles = DIV_ROUND_UP(image->width, NCHW_EDGE);
   shape->tile_clamped = image->width % NCHW_EDGE != 0;
   shape->final = nchw_calc_final_step(image->width, shape->tiles);

   shape->masks = 0;
   for (unsigned plane = 0; plane < image->channels; plane++) {
      for (unsigned vector = 0; vector + 1u < image->channels; vector++) {
         const unsigned next_vector = vector + 1u;
         const unsigned start =
            calc_rgb_lane_start(image->channels, plane, next_vector);

         shape->mask[plane][vector] = find_or_add_mask_width(shape, start);
      }
   }
}

static void
lower_conversion(struct thames_subgraph *subgraph,
                 enum thames_operation_type type, unsigned input,
                 unsigned output)
{
   const bool to_nchw = type == THAMES_OPERATION_TYPE_TO_NCHW;
   struct thames_operation conversion = {0};
   const struct thames_tensor *nhwc_tensor;
   const struct thames_tensor *nchw_tensor;
   unsigned nhwc_idx;
   unsigned nchw_idx;

   conversion.type = type;
   conversion.input_idx[0] = input;
   conversion.input_count = 1;
   conversion.output_idx = output;
   conversion.scratch_size = THAMES_TRANSPOSE_BLOCK;

   if (to_nchw) {
      nhwc_idx = input;
      nchw_idx = output;
   } else {
      nhwc_idx = output;
      nchw_idx = input;
   }

   nhwc_tensor = thames_find_tensor(subgraph, nhwc_idx);
   nchw_tensor = thames_find_tensor(subgraph, nchw_idx);

   conversion.ifm = thames_find_tensor(subgraph, input)->shape;
   conversion.ofm = thames_find_tensor(subgraph, output)->shape;

   if (thames_nchw_is_rgb(&conversion))
      calc_rgb_shape(&conversion, nhwc_tensor, nchw_tensor);
   else
      calc_shape(&conversion, to_nchw, nhwc_tensor, nchw_tensor);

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

static void
lower_add(struct thames_subgraph *subgraph,
          const struct pipe_ml_operation *poperation, unsigned out)
{
   const struct pipe_tensor *pinput0 = poperation->input_tensors[0];
   const struct pipe_tensor *pinput1 = poperation->input_tensors[1];
   ASSERTED const struct pipe_tensor *pout = poperation->output_tensors[0];
   struct thames_operation operation = {0};
   struct thames_add *add = &operation.add;
   const struct thames_tensor *input0;
   const struct thames_tensor *input1;
   const struct thames_tensor *output;
   unsigned plane_size;

   operation.type = THAMES_OPERATION_TYPE_ADD;
   operation.input_idx[0] = thames_lower_ensure_nchw_input(subgraph, pinput0);
   operation.input_idx[1] = thames_lower_ensure_nchw_input(subgraph, pinput1);
   operation.input_count = 2;
   operation.output_idx = out;

   input0 = thames_find_tensor(subgraph, operation.input_idx[0]);
   input1 = thames_find_tensor(subgraph, operation.input_idx[1]);
   output = thames_find_tensor(subgraph, out);

   assert(pinput0->data == NULL && pinput1->data == NULL);
   assert(pout->rank <= ARRAY_SIZE(pout->dims));
   assert(pout->dims[0] == 1);
   assert(input0->shape.height == output->shape.height);
   assert(input0->shape.width == output->shape.width);
   assert(input0->shape.channels == output->shape.channels);
   assert(input1->shape.height == output->shape.height);
   assert(input1->shape.width == output->shape.width);
   assert(input1->shape.channels == output->shape.channels);

   operation.ifm = input0->shape;
   operation.ofm = output->shape;

   plane_size = output->shape.height * output->shape.width;
   assert(plane_size != 0 && output->shape.channels != 0);

   add->plane_walk = ALIGN_POT(plane_size, ADD_ELEMENTS_PER_TRIP);
   add->plane_trips = add->plane_walk / ADD_ELEMENTS_PER_TRIP;
   add->plane_stride = thames_tensor_get_plane_stride(output);
   assert(add->plane_walk <= add->plane_stride);

   thames_add_calc_quant(add, input0, input1, output);

   util_dynarray_append(&subgraph->operations, operation);
}

static void
copy_conv_shape(struct thames_operation *operation,
                const struct pipe_ml_operation *poperation)
{
   const struct pipe_tensor *pweights = poperation->conv.weight_tensor;

   operation->conv.coefs.weights = pweights;
   operation->conv.coefs.bias = poperation->conv.bias_tensor;

   operation->conv.window.height = pweights->dims[1];
   operation->conv.window.width = pweights->dims[2];
   operation->conv.padding.top = poperation->conv.padding_top;
   operation->conv.padding.bottom = poperation->conv.padding_bottom;
   operation->conv.padding.left = poperation->conv.padding_left;
   operation->conv.padding.right = poperation->conv.padding_right;
   operation->conv.window.stride_height = poperation->conv.stride_y;
   operation->conv.window.stride_width = poperation->conv.stride_x;

   copy_shape(&operation->ifm, poperation->input_tensors[0]);
   copy_shape(&operation->ofm, poperation->output_tensors[0]);
}

static bool
conv_can_schedule(const struct thames_core_info *core_info,
                  const struct pipe_ml_operation *poperation)
{
   struct thames_operation operation = {0};
   struct thames_tensor input = {0};
   struct thames_tensor output = {0};

   copy_conv_shape(&operation, poperation);
   copy_tensor_shape(&input, poperation->input_tensors[0], THAMES_LAYOUT_NCHW);
   copy_tensor_shape(&output, poperation->output_tensors[0], THAMES_LAYOUT_NCHW);

   if (poperation->conv.depthwise)
      return thames_dw_schedule(core_info, &operation, &input, &output);

   return thames_conv_schedule(core_info, &operation, &input, &output);
}

static unsigned
calc_padded_input_width(const struct pipe_ml_operation *poperation)
{
   struct thames_operation operation = {0};

   copy_conv_shape(&operation, poperation);

   return dw_calc_padded_width(&operation);
}

static bool
conv_is_padded_by(const struct pipe_ml_operation *poperation, unsigned padding)
{
   const bool vertical = poperation->conv.padding_top == padding && poperation->conv.padding_bottom == padding;
   const bool horizontal = poperation->conv.padding_left == padding && poperation->conv.padding_right == padding;

   return vertical && horizontal;
}

static bool
conv_folded_bias_fits(const struct pipe_ml_operation *poperation)
{
   const struct pipe_tensor *input = poperation->input_tensors[0];
   const struct pipe_tensor *output = poperation->output_tensors[0];
   const struct pipe_tensor *weights = poperation->conv.weight_tensor;
   const struct pipe_tensor *bias = poperation->conv.bias_tensor;
   const int32_t *quantized_bias = bias ? (const int32_t *)bias->data : NULL;

   for (unsigned channel = 0; channel < output->dims[3]; channel++) {
      const float weight_scale = weights->scales ? weights->scales[channel] : weights->scale;
      const int32_t channel_bias = quantized_bias ? quantized_bias[channel] : 0;
      const double folded_bias =
         thames_calc_channel_folded_bias(channel_bias, input->zero_point,
                                         output->zero_point, input->scale,
                                         output->scale, weight_scale,
                                         thames_calc_weight_sum(weights,
                                                                poperation->conv.depthwise,
                                                                channel));

      if (!(folded_bias >= INT32_MIN && folded_bias <= INT32_MAX))
         return false;
   }

   return true;
}

bool
thames_conv_is_supported(const struct thames_core_info *core_info,
                         const struct pipe_ml_operation *poperation)
{
   const struct pipe_tensor *input = poperation->input_tensors[0];
   const struct pipe_tensor *output = poperation->output_tensors[0];
   const struct pipe_tensor *weights = poperation->conv.weight_tensor;
   const unsigned kernel_height = weights->dims[1];
   const unsigned kernel_width = weights->dims[2];
   const bool pointwise = kernel_height == 1u && kernel_width == 1u;
   const bool three_by_three = kernel_height == 3u && kernel_width == 3u;
   const unsigned strided_height = DIV_ROUND_UP(input->dims[1], poperation->conv.stride_y);
   const unsigned strided_width = DIV_ROUND_UP(input->dims[2], poperation->conv.stride_x);

   if (output->dims[1] != strided_height || output->dims[2] != strided_width) {
      DBG("convolution: output %ux%u is not the input %ux%u over the stride\n", output->dims[1],
          output->dims[2], input->dims[1], input->dims[2]);
      return false;
   }

   if (poperation->conv.depthwise) {
      const bool depth_multiplier_one = input->dims[3] == output->dims[3];
      const unsigned stride = poperation->conv.stride_x;

      if (!three_by_three) {
         DBG("convolution: depthwise %ux%u kernel is not 3x3\n", kernel_height, kernel_width);
         return false;
      }

      if (stride != 1u && stride != 2u) {
         DBG("convolution: depthwise stride %u is neither 1 nor 2\n", stride);
         return false;
      }

      if (!depth_multiplier_one) {
         DBG("convolution: depthwise depth multiplier is not 1\n");
         return false;
      }

      if (stride != 1u && calc_padded_input_width(poperation) > THAMES_DW_MMA_VECTOR) {
         DBG("convolution: depthwise stride %u on %u columns is not supported\n", stride,
             input->dims[2]);
         return false;
      }

      if (poperation->conv.padding_top > 1u || poperation->conv.padding_left > 1u) {
         DBG("convolution: depthwise padding top %u left %u is over one\n",
             poperation->conv.padding_top, poperation->conv.padding_left);
         return false;
      }

      if (!conv_can_schedule(core_info, poperation)) {
         DBG("convolution: depthwise plane is not under the tile budget of %u\n",
             core_info->dw_tile_budget);
         return false;
      }
   }

   if (!pointwise && !three_by_three) {
      DBG("convolution: %ux%u kernel is neither 1x1 nor 3x3\n", kernel_height, kernel_width);
      return false;
   }

   if (poperation->conv.stride_x != poperation->conv.stride_y) {
      DBG("convolution: horizontal stride %u differs from vertical stride %u\n",
          poperation->conv.stride_x, poperation->conv.stride_y);
      return false;
   }

   if (pointwise && poperation->conv.stride_x != 1u) {
      DBG("convolution: 1x1 stride %u is not supported\n", poperation->conv.stride_x);
      return false;
   }

   if (pointwise) {
      const unsigned plane_pixels = output->dims[1] * output->dims[2];

      if (plane_pixels > THAMES_CONV_BLOCK_PIXELS && plane_pixels < 2u * THAMES_CONV_BLOCK_PIXELS) {
         DBG("convolution: 1x1 output plane of %u pixels is not supported\n", plane_pixels);
         return false;
      }
   }

   if (three_by_three && poperation->conv.stride_x != 1u && poperation->conv.stride_x != 2u) {
      DBG("convolution: 3x3 stride %u is neither 1 nor 2\n", poperation->conv.stride_x);
      return false;
   }

   if (!poperation->conv.depthwise && poperation->conv.stride_x != 1u) {
      if (output->dims[3] % THAMES_CONV_MMA_VECTOR != 0u) {
         DBG("convolution: strided output channels %u are not a multiple of %u\n",
             output->dims[3], THAMES_CONV_MMA_VECTOR);
         return false;
      }

      if (poperation->conv.padding_top != 0u || poperation->conv.padding_left != 0u) {
         DBG("convolution: strided padding top %u left %u is not zero\n",
             poperation->conv.padding_top, poperation->conv.padding_left);
         return false;
      }
   }

   if (!poperation->conv.depthwise && poperation->conv.stride_x == 1u) {
      if (pointwise && !conv_is_padded_by(poperation, 0u)) {
         DBG("convolution: 1x1 padding is not zero\n");
         return false;
      }

      if (three_by_three && !conv_is_padded_by(poperation, 1u)) {
         DBG("convolution: 3x3 stride 1 padding is not one on every side\n");
         return false;
      }
   }

   if (poperation->conv.dilation_width_factor != 1u) {
      DBG("convolution: horizontal dilation %u is not 1\n", poperation->conv.dilation_width_factor);
      return false;
   }

   if (poperation->conv.dilation_height_factor != 1u) {
      DBG("convolution: vertical dilation %u is not 1\n", poperation->conv.dilation_height_factor);
      return false;
   }

   if (!thames_tensor_is_per_tensor_int8(input)) {
      DBG("convolution: input is not per-tensor int8\n");
      return false;
   }

   if (!thames_tensor_is_per_tensor_int8(output)) {
      DBG("convolution: output is not per-tensor int8\n");
      return false;
   }

   if (!weights->is_signed || weights->type_size != sizeof(int8_t)) {
      DBG("convolution: weights are not signed int8\n");
      return false;
   }

   if (poperation->conv.activation_min > INT8_MIN || poperation->conv.activation_max < INT8_MAX) {
      DBG("convolution: fused activation [%d, %d] is tighter than int8\n",
          poperation->conv.activation_min, poperation->conv.activation_max);
      return false;
   }

   if (!conv_folded_bias_fits(poperation)) {
      DBG("convolution: a channel's folded bias does not fit in 32 bits\n");
      return false;
   }

   if (!poperation->conv.depthwise && !conv_can_schedule(core_info, poperation)) {
      DBG("convolution: tile is not under the budget of %u\n", core_info->conv_tile_budget);
      return false;
   }

   return true;
}

static bool
conv_can_read_nhwc(struct thames_subgraph *subgraph,
                   const struct pipe_tensor *pinput,
                   const struct thames_operation *operation)
{
   const struct thames_tensor *tensor = thames_find_tensor(subgraph, pinput->index);
   const unsigned window_row_size = operation->conv.window.width * pinput->dims[3];

   if (tensor->layout != THAMES_LAYOUT_NHWC || tensor->is_external_output)
      return false;

   if (operation->conv.window.stride_height == 1u && operation->conv.window.stride_width == 1u)
      return false;

   return window_row_size <= THAMES_CONV_MMA_VECTOR;
}

static unsigned
calc_tile_scratch_size(const struct thames_subgraph *subgraph,
                       unsigned tile_demand)
{
   if (tile_demand <= thames_subgraph_get_core_info(subgraph)->l2_aux_size)
      return 0;

   return tile_demand;
}

static void
lower_conv(struct thames_subgraph *subgraph,
           const struct pipe_ml_operation *poperation, unsigned out)
{
   const struct pipe_tensor *pinput = poperation->input_tensors[0];
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   struct thames_operation operation = {0};
   struct thames_conv *conv = &operation.conv;
   const struct thames_tensor *input;
   const struct thames_tensor *output;
   ASSERTED bool tile_fits;

   operation.type = THAMES_OPERATION_TYPE_CONV;
   operation.input_count = 1;
   operation.output_idx = out;

   copy_conv_shape(&operation, poperation);

   conv->input_is_nhwc = conv_can_read_nhwc(subgraph, pinput, &operation);

   if (conv->input_is_nhwc)
      operation.input_idx[0] = pinput->index;
   else
      operation.input_idx[0] = thames_lower_ensure_nchw_input(subgraph, pinput);

   input = thames_find_tensor(subgraph, operation.input_idx[0]);
   output = thames_find_tensor(subgraph, out);

   assert(poperation->conv.activation_min <= INT8_MIN);
   assert(poperation->conv.activation_max >= INT8_MAX);

   if (conv->window.stride_height == 1u && conv->window.stride_width == 1u) {
      assert(output->shape.height == input->shape.height);
      assert(output->shape.width == input->shape.width);
   } else {
      ASSERTED const unsigned strided_height =
         DIV_ROUND_UP(input->shape.height, conv->window.stride_height);
      ASSERTED const unsigned strided_width =
         DIV_ROUND_UP(input->shape.width, conv->window.stride_width);

      assert(output->shape.height == strided_height);
      assert(output->shape.width == strided_width);
   }

   tile_fits = thames_conv_schedule(core_info, &operation, input, output);
   assert(tile_fits);

   operation.scratch_size = calc_tile_scratch_size(subgraph, conv->tile.range.size);
   conv->panel.range.size = conv->panel_size;
   conv->panel_slices = 1;

   thames_conv_build_coefs(subgraph, &operation, input, output);
   conv->panel.range.region = THAMES_REGION_CONSTANTS;
   conv->panel.range.offset = conv->coefs.weights_offset;

   util_dynarray_append(&subgraph->operations, operation);
}

static void
lower_dw(struct thames_subgraph *subgraph,
         const struct pipe_ml_operation *poperation, unsigned out)
{
   const struct pipe_tensor *pinput = poperation->input_tensors[0];
   const struct pipe_tensor *pweights = poperation->conv.weight_tensor;
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   struct thames_operation operation = {0};
   struct thames_conv *conv = &operation.conv;
   const struct thames_tensor *input;
   const struct thames_tensor *output;
   ASSERTED bool tile_fits;

   operation.type = THAMES_OPERATION_TYPE_CONV;
   conv->depthwise = true;
   operation.input_idx[0] = thames_lower_ensure_nchw_input(subgraph, pinput);
   operation.input_count = 1;
   operation.output_idx = out;

   copy_conv_shape(&operation, poperation);

   input = thames_find_tensor(subgraph, operation.input_idx[0]);
   output = thames_find_tensor(subgraph, out);

   assert(conv->window.height == 3u && conv->window.width == 3u);
   assert(poperation->conv.stride_x == poperation->conv.stride_y);
   assert(conv->window.stride_width == 1u || conv->window.stride_width == 2u);
   assert(pweights->dims[0] == 1u);
   assert(input->shape.channels == operation.ofm.channels);
   assert(poperation->conv.activation_min <= INT8_MIN);
   assert(poperation->conv.activation_max >= INT8_MAX);
   assert(output->shape.height == DIV_ROUND_UP(input->shape.height, conv->window.stride_height));
   assert(output->shape.width == DIV_ROUND_UP(input->shape.width, conv->window.stride_width));
   assert(conv->padding.top <= 1u && conv->padding.left <= 1u);

   tile_fits = thames_dw_schedule(core_info, &operation, input, output);
   assert(tile_fits);
   assert(operation.ofm.channels % conv->chunk_channels == 0u);

   operation.scratch_size = calc_tile_scratch_size(subgraph, conv->tile.range.size);

   thames_dw_build_coefs(subgraph, &operation, input, output);
   conv->panel.range.size =
      ALIGN_POT(conv->coefs_size, THAMES_L2_SLOT_ALIGN);
   conv->panel.range.region = THAMES_REGION_CONSTANTS;
   conv->panel.range.offset = conv->coefs.weights_offset;

   util_dynarray_append(&subgraph->operations, operation);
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
      case PIPE_ML_OPERATION_TYPE_ADD:
         lower_add(subgraph, poperation, out);
         break;

      case PIPE_ML_OPERATION_TYPE_CONVOLUTION:
         if (poperation->conv.depthwise)
            lower_dw(subgraph, poperation, out);
         else
            lower_conv(subgraph, poperation, out);
         break;

      default:
         UNREACHABLE("Unsupported operation type");
      }

      if (pout->is_external_output)
         lower_conversion(subgraph, THAMES_OPERATION_TYPE_FROM_NCHW, out,
                          pout->index);
   }

   subgraph->scratch.size = calc_scratch_size(subgraph);
}
