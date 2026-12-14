/*
 * Copyright (c) 2024 Tomeu Vizoso <tomeu@tomeuvizoso.net>
 * SPDX-License-Identifier: MIT
 */

#include "util/macros.h"

#include "rkt_task.h"
#include "rkt_ml.h"

static unsigned
calc_entries_per_slice(struct rkt_operation *operation)
{
   unsigned bpe = sizeof(uint8_t);
   unsigned atomics_per_entry = CBUF_ENTRY_SIZE / FEATURE_ATOMIC_SIZE;
   unsigned total_c_atomics =
      DIV_ROUND_UP(operation->input.channels * bpe, FEATURE_ATOMIC_SIZE);
   unsigned last_c_atomics = total_c_atomics % atomics_per_entry;
   unsigned int_c_entries =
      (total_c_atomics / atomics_per_entry) * operation->input.width;
   unsigned frac_c_entries =
      (last_c_atomics == 3)
         ? operation->input.width
         : DIV_ROUND_UP(last_c_atomics * operation->input.width,
                        atomics_per_entry);

   return int_c_entries + frac_c_entries;
}

static unsigned
calc_input_banks(struct rkt_operation *operation)
{
   unsigned entries_per_slice = calc_entries_per_slice(operation);
   return DIV_ROUND_UP(entries_per_slice * operation->input.height,
                       CBUF_ENTRIES_PER_BANK);
}

static unsigned
calc_weights_banks(struct rkt_operation *operation)
{
   unsigned bpe = sizeof(uint8_t);
   unsigned bytes = operation->conv.weights_width *
                    operation->conv.weights_height *
                    operation->input.channels * bpe;
   unsigned entries;
   unsigned banks;

   if (!operation->conv.depthwise)
      bytes *= operation->output.channels;
   entries = DIV_ROUND_UP(bytes, CBUF_ENTRY_SIZE);
   banks = DIV_ROUND_UP(entries, CBUF_ENTRIES_PER_BANK);

   /* Why do we need an extra bank? The calc above might be wrong on this HW */
   banks++;

   return banks;
}

static unsigned
calc_line_stride(unsigned width)
{
   return width * ATOMIC_K_SIZE * sizeof(uint8_t);
}

static void
fill_task(struct rkt_ml_subgraph *subgraph,
          struct rkt_operation *operation,
          struct split_task *task)
{
   task->stride_x = operation->conv.stride;
   task->stride_y = operation->conv.stride;

   task->input_width = operation->input.width;
   if (task->input_width == 8 &&
       (operation->conv.addition_input || operation->input2.index != -1))
      task->input_width *= 2;

   task->input_height = operation->input.height;
   task->input_channels =
      align(MAX2(operation->input.channels, FEATURE_ATOMIC_SIZE),
            FEATURE_ATOMIC_SIZE);
   task->input_channels_real = operation->input.channels;
   task->input_zero_point = operation->input.zero_point;
   task->input_scale = operation->input.scale;

   task->output_width = operation->output.width;
   task->output_height = operation->output.height;

   task->output_channels_real = operation->output.channels;
   task->output_channels = align(MAX2(operation->output.channels, 32), 32);
   /*
    * RK356x pads the output channels to 16, not 32: the vendor rk3566
    * compiler writes CORE DATAOUT_SIZE_1 and DPU DATA_CUBE_CHANNEL 0xf for
    * 16 output channels. With 32 the DPU waits for kernels the CORE never
    * produces and the job never raises its interrupt.
    */
   if (rkt_is_rk356x(subgraph) && !operation->conv.depthwise)
      task->output_channels = align(MAX2(operation->output.channels, 16), 16);
   if (operation->conv.depthwise && !rkt_is_rk356x(subgraph)) {
      if (task->output_channels_real <= 32)
         task->output_channels *= 2;
      task->output_channels = align(task->output_channels, 64);
   }
   /*
    * RK356x depthwise: the vendor writes the channel count itself (0x1f
    * for 32 channels); padding 32 to 64 left the DPU waiting and the job
    * timed out.
    */
   if (operation->conv.depthwise && rkt_is_rk356x(subgraph))
      task->output_channels = align(MAX2(operation->output.channels, 16), 16);

   task->output_zero_point = operation->output.zero_point;
   task->output_scale = operation->output.scale;

   if (task->input_channels_real == 1 &&
       (task->output_channels_real > 1 ||
        (operation->conv.addition_input || operation->input2.index != -1))) {
      task->input_width = MAX2(task->input_width, FEATURE_ATOMIC_SIZE);
      task->input_line_stride =
         MAX2(calc_line_stride(operation->input.width) / FEATURE_ATOMIC_SIZE,
              FEATURE_ATOMIC_SIZE);

      if (operation->input.channels == 32 && operation->input.width == 80) {
         task->input_line_stride *= 4;
         task->input_surface_stride = (float)task->input_line_stride *
                                      (((float)task->input_height / 4) - 1);
      } else
         task->input_surface_stride =
            (float)task->input_line_stride * (((float)task->input_height) - 1);
   } else {
      task->input_line_stride = calc_line_stride(operation->input.width) / 4;
      task->input_surface_stride =
         (float)task->input_line_stride * (((float)task->input_height / 4) - 1);
   }

   if (task->input_width == 8 &&
       (operation->conv.addition_input || operation->input2.index != -1)) {
      task->input_line_stride /= 2;
      task->input_surface_stride = 112;
   }

   /*
    * RK356x CNA strides count 16-byte atoms (one pixel of a 16-channel
    * surface): a line is the input width, a surface is width * height.
    * That is what the vendor rk3566 compiler writes for every shape
    * checked (8x8, 16x16 and 12x20 inputs, 16 to 64 channels, 1x1 and
    * 3x3) and what the RK3568 BSP capture holds for 80x80x16. The
    * single-channel (image input) path keeps its RK3588 values: no
    * vendor stream for it has been checked.
    */
   if (rkt_is_rk356x(subgraph) && task->input_channels_real > 1) {
      task->input_line_stride = operation->input.width;
      task->input_surface_stride = rkt_surface_px(
         subgraph, operation->input.width, operation->input.height);
   }

   int output_line_stride = calc_line_stride(operation->output.width);
   task->output_surface_stride = output_line_stride * task->output_height;
   task->output_surface_stride /= FEATURE_ATOMIC_SIZE;

   if (task->input_channels_real == 1)
      task->input_data_entries = task->input_width * task->input_height;
   else if (task->input_width == 40 && task->input_channels_real == 40)
      task->input_data_entries = 40;
   else
      task->input_data_entries = DIV_ROUND_UP(
         task->input_width * 2 *
            DIV_ROUND_UP(task->input_channels_real, FEATURE_ATOMIC_SIZE),
         8);

   /*
    * The RK356x CBUF_CON1 entry count is width * channels / 32 (channels
    * padded to 16), twice the RK3588 value: 8 for 8x8x32 and 16x16x16, 16
    * for 8x8x64, 6 for 12-wide x16 in the vendor rk3566 streams, 40 for
    * 80-wide x16 in the RK3568 BSP capture. An odd width with 16 channels
    * has not been checked.
    */
   if (rkt_is_rk356x(subgraph) && task->input_channels_real > 1)
      task->input_data_entries =
         DIV_ROUND_UP(task->input_width * task->input_channels, 32);

   task->weights_width = operation->conv.weights_width;
   task->weights_height = operation->conv.weights_height;
   task->weights_zero_point = operation->conv.weights_zero_point;
   task->weights_scale = operation->conv.weights_scale;

   if (operation->conv.depthwise)
      task->weights_kernels = 1;
   else
      task->weights_kernels = align(operation->output.channels, 2);

   task->surfaces_per_row = task->output_width * task->output_height * 2;
   if (operation->conv.depthwise)
      task->surfaces_per_row *= 2;

   /*
    * The RK356x DPU counts its surface strides (DST_SURF_STRIDE and
    * SURFACE_ADD) in 32-byte units, half the RK3588 values: the vendor
    * rk3566 compiler writes out_w * out_h / 2 and out_w * out_h for 8x8,
    * 16x16 and 6x10 outputs, and the RK3568 BSP capture agrees for 40x40.
    * Surfaces are padded to a multiple of 4 pixels (rkt_surface_px): the
    * vendor writes 0x1a0/0x340 (52 pixels) for 7x7 outputs and reads
    * the map back in the next layer with a 52-pixel CNA surface stride.
    */
   if (rkt_is_rk356x(subgraph)) {
      unsigned px = rkt_surface_px(subgraph, operation->output.width,
                                   operation->output.height);
      task->output_surface_stride = px / 2;
      task->surfaces_per_row = operation->conv.depthwise ? px * 2 : px;
   }
}

static void
split_convolution(struct rkt_ml_subgraph *subgraph,
                  struct rkt_operation *operation)
{
   /* Function mostly taken from NVDLA */
   const unsigned cbuf_banks = rkt_cbuf_banks(subgraph);
   unsigned entries_per_slice = calc_entries_per_slice(operation);
   unsigned input_banks_required = calc_input_banks(operation);
   unsigned weights_banks_required = calc_weights_banks(operation);
   unsigned available_weights_banks = weights_banks_required;
   unsigned available_input_banks = cbuf_banks - weights_banks_required;
   unsigned pad_top;
   unsigned pad_bottom;
   unsigned pad_left;
   unsigned pad_right;

   pad_top = operation->conv.padding_top;
   pad_bottom = operation->conv.padding_bottom;
   pad_left = operation->conv.padding_left;
   pad_right = operation->conv.padding_right;

   if (weights_banks_required + 1 < cbuf_banks) {
      /* Full weights, partial input */
      operation->reuse_weights_cbuf = true;
   } else {
      /* Partial weights, partial input */
      operation->reuse_weights_cbuf = false;
      available_input_banks = 7;
      available_weights_banks = cbuf_banks - available_input_banks;
   }

   if (input_banks_required <= available_input_banks) {
      /* Full weights, full input */

      struct split_task task = {0};

      task.num = 0;
      fill_task(subgraph, operation, &task);
      task.input_banks = input_banks_required;
      task.weights_banks = cbuf_banks - task.input_banks;
      task.input_height = operation->input.height;

      task.pad_top = pad_top;
      task.pad_bottom = pad_bottom;
      task.pad_left = pad_left;
      task.pad_right = pad_right;

      task.atomic_count = task.output_width * task.output_height;

      util_dynarray_append(&operation->tasks, task);

      return;
   }

   struct split_task task = {0};
   unsigned available_slices =
      (CBUF_ENTRIES_PER_BANK * available_input_banks) / entries_per_slice;

   task.num = 0;
   fill_task(subgraph, operation, &task);
   task.input_banks = available_input_banks;
   task.weights_banks = available_weights_banks;

   task.top_slice = 0;
   task.bottom_slice = available_slices - 1;

   task.pad_top = pad_top;
   task.pad_left = pad_left;
   task.pad_right = pad_right;

   util_dynarray_append(&operation->tasks, task);

   for (unsigned slice = operation->conv.weights_height - pad_top - 1;
        slice < operation->input.height;) {
      memset(&task, 0, sizeof(task));

      struct split_task *prev_task = util_dynarray_element(
         &operation->tasks, struct split_task,
         util_dynarray_num_elements(&operation->tasks, struct split_task) - 1);

      while (slice <= prev_task->bottom_slice) {
         slice += operation->conv.stride;
      }
      if (slice > prev_task->bottom_slice) {
         slice -= operation->conv.stride;
      }

      task.num = util_dynarray_num_elements(&operation->tasks, struct split_task);
      fill_task(subgraph, operation, &task);
      task.top_slice = MIN2(slice, prev_task->bottom_slice) -
                       (operation->conv.weights_height - 1) +
                       operation->conv.stride;
      task.bottom_slice = task.top_slice + available_slices - 1;
      task.pad_left = pad_left;
      task.pad_right = pad_right;

      // check if current task is the last one
      if (task.bottom_slice >= operation->input.height - 1) {
         task.bottom_slice = operation->input.height - 1;
         task.pad_bottom = pad_bottom;
         util_dynarray_append(&operation->tasks, task);
         break;
      }

      slice = task.top_slice + operation->conv.weights_height - 1;
      util_dynarray_append(&operation->tasks, task);
   }

   struct split_task *last_task = util_dynarray_element(
      &operation->tasks, struct split_task,
      util_dynarray_num_elements(&operation->tasks, struct split_task) - 1);
   if (last_task->top_slice >= operation->input.height ||
       last_task->bottom_slice >= (operation->input.height + pad_bottom)) {
      (void)util_dynarray_pop_ptr(&operation->tasks, struct split_task);
   }

   // determine overlap slices between 2 split chunks
   for (int i = 1;
        i < util_dynarray_num_elements(&operation->tasks, struct split_task);
        i++) {
      struct split_task *prev_task =
         util_dynarray_element(&operation->tasks, struct split_task, i - 1);
      struct split_task *cur_task =
         util_dynarray_element(&operation->tasks, struct split_task, i);

      if (prev_task->bottom_slice >= cur_task->top_slice) {
         cur_task->num_overlap_slices =
            prev_task->bottom_slice - cur_task->top_slice + 1;
         prev_task->num_retain_slices = cur_task->num_overlap_slices;
      } else {
         cur_task->num_overlap_slices = 0;
         prev_task->num_retain_slices = 0;
      }
   }

   unsigned output_height_processed = 0;
   for (int i = 0;
        i < util_dynarray_num_elements(&operation->tasks, struct split_task);
        i++) {
      struct split_task *cur_task =
         util_dynarray_element(&operation->tasks, struct split_task, i);

      unsigned slice = cur_task->top_slice +
                       (operation->conv.weights_height - 1) -
                       cur_task->pad_top;

      while (slice <= cur_task->bottom_slice + cur_task->pad_bottom) {
         slice += operation->conv.stride;
         cur_task->convolutions++;
      }

      cur_task->bottom_slice =
         MIN2(cur_task->bottom_slice, operation->input.height - 1);

      cur_task->input_height = cur_task->bottom_slice - cur_task->top_slice + 1;

      cur_task->output_width =
         (cur_task->input_width + cur_task->pad_left + cur_task->pad_right -
          operation->conv.weights_width) /
            operation->conv.stride +
         1;
      cur_task->output_height =
         (cur_task->input_height + cur_task->pad_top + cur_task->pad_bottom -
          operation->conv.weights_height) /
            operation->conv.stride +
         1;
      cur_task->atomic_count = cur_task->output_width * cur_task->output_height;

      cur_task->input_offset =
         calc_line_stride(operation->input.width) * cur_task->top_slice;
      cur_task->output_offset =
         calc_line_stride(operation->output.width) * output_height_processed;
      /* RK356x surfaces hold 8 channels: a line is width * 8 bytes. */
      if (rkt_is_rk356x(subgraph)) {
         cur_task->input_offset = operation->input.width *
                                  rkt_feature_c2(subgraph) *
                                  cur_task->top_slice;
         cur_task->output_offset = operation->output.width *
                                   rkt_feature_c2(subgraph) *
                                   output_height_processed;
      }

      cur_task->input_banks = available_input_banks;
      cur_task->weights_banks = available_weights_banks;

      output_height_processed += cur_task->output_height;
   }
}

static void
split_eltwise(struct rkt_ml_subgraph *subgraph,
              struct rkt_operation *operation)
{
   struct split_task task = {0};

   task.output_width = operation->output.width;
   task.output_height = operation->output.height;
   task.output_channels_real = operation->output.channels;
   task.output_channels =
      align(operation->output.channels, FEATURE_ATOMIC_SIZE);
   task.output_zero_point = operation->output.zero_point;
   task.output_scale = operation->output.scale;
   task.output_surface_stride =
      calc_line_stride(operation->output.width) * task.output_height /
      FEATURE_ATOMIC_SIZE;

   util_dynarray_append(&operation->tasks, task);
}

void
rkt_split_tasks(struct rkt_ml_subgraph *subgraph,
                struct rkt_operation *operation)
{
   switch (operation->type) {
   case RKT_OPERATION_TYPE_CONVOLUTION:
      split_convolution(subgraph, operation);
      break;
   case RKT_OPERATION_TYPE_ELTWISE:
      split_eltwise(subgraph, operation);
      break;
   default:
      UNREACHABLE("Unsupported operation type");
   }
}
