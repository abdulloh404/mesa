/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>

#include "util/macros.h"

#include "../thames_ml.h"
#include "thames_codegen.h"
#include "thames_conv_priv.h"

static bool
conv_is_padded(const struct thames_operation *operation)
{
   return operation->conv.padding.top || operation->conv.padding.bottom || operation->conv.padding.left || operation->conv.padding.right;
}

static void
build_chunk_body(struct conv_chunk *chunk, const struct thames_operation *operation,
                 unsigned blocks, unsigned groups)
{
   const struct thames_conv *conv = &operation->conv;

   chunk->padded = conv_is_padded(operation);
   chunk->shift_gap = conv->coefs.shift_offset - conv->coefs.scale_offset;
   chunk->stores = conv_calc_chunk_stores(conv, blocks);
   chunk->groups = groups;
   chunk->skipped_stores = conv_choose_skipped_stores(groups);

   assert(chunk->stores > chunk->skipped_stores);
}

static void
build_weights_template(__SE_TEMPLATE_v2 *template, const struct thames_operation *operation,
                       const struct conv_slice *slice, unsigned pixel_blocks)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned channels = conv_count_channels_from_slice(operation, slice);
   const unsigned last_row = (channels - 1u) * conv->panel_pitch;

   template->ICNT0 = MIN2(conv->taps, THAMES_CONV_MMA_VECTOR);
   template->ICNT1 = THAMES_CONV_BANK_ROWS;
   template->DIM1 = conv->panel_pitch;
   template->ICNT2 = conv->input_banks;
   template->DIM2 = THAMES_CONV_MMA_VECTOR;
   template->ICNT3 = pixel_blocks;
   template->ICNT4 = slice->groups;
   template->DIM4 = THAMES_CONV_BANK_ROWS * conv->panel_pitch;
   template->ICNT5 = 1;

   template->DECDIM1 = __SE_DECDIM_DIM2;
   template->DECDIM1SD = __SE_DECDIMSD_DIM0;
   template->DECDIM1_WIDTH = conv->taps;

   template->DECDIM2 = __SE_DECDIM_DIM4;
   template->DECDIM2SD = __SE_DECDIMSD_DIM1;
   template->DECDIM2_WIDTH = last_row + conv->taps;

   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->DIMFMT = __SE_DIMFMT_6D;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v2;
}

static void
build_pointwise_activations_template(__SE_TEMPLATE_v2 *template, const struct thames_operation *operation,
                                     const struct conv_slice *slice,
                                     const struct thames_tensor *input, unsigned pixels,
                                     unsigned pixel_blocks)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned tail = conv->input_banks * THAMES_CONV_BANK_ROWS - operation->ifm.channels;
   const unsigned row_pitch = thames_tensor_get_row_pitch(input);

   template->ICNT0 = MIN2(THAMES_CONV_MMA_VECTOR, pixels);
   template->DECIM = __SE_DECIM_OFF;
   template->ICNT1 = 1;
   template->DIM1 = 1;
   template->ICNT2 = 1;
   template->DIM2 = row_pitch;
   template->ICNT3 = operation->ifm.channels;
   template->DIM3 = conv->tile_pitch;
   template->ICNT4 = pixel_blocks;
   template->DIM4 = THAMES_CONV_MMA_VECTOR;
   template->ICNT5 = slice->groups;

   template->DECDIM1 = __SE_DECDIM_DIM4;
   template->DECDIM1SD = __SE_DECDIMSD_DIM2;
   template->DECDIM1_WIDTH = pixels;

   template->DECDIM2 = __SE_DECDIM_DIM4;
   template->DECDIM2SD = __SE_DECDIMSD_DIM1;
   template->DECDIM2_WIDTH = row_pitch;
   template->DECDIM2_MODE = __SE_DECDIM2_MODE_HORIZ_ZERO_PAD;

   if (tail) {
      template->LEZR = __SE_LEZR_ICNT3;
      template->LEZR_CNT = tail;
   }

   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->PROMOTE = __SE_PROMOTE_OFF;

   if (input->zero_point == 0)
      template->FILLVAL = __SE_FILLVAL_ZERO;
   else
      template->FILLVAL = __SE_FILLVAL_USER;

   template->DIMFMT = __SE_DIMFMT_6D;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v2;
}

static void
build_windowed_activations_template(__SE_TEMPLATE_v2 *template,
                                    const struct thames_operation *operation,
                                    const struct conv_slice *slice,
                                    const struct thames_tensor *input,
                                    unsigned pixels, unsigned pixel_blocks)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned tail = conv->input_banks * THAMES_CONV_BANK_ROWS - conv->taps;
   const unsigned row_pitch = thames_tensor_get_row_pitch(input);
   const unsigned row_extent = pixels + row_pitch;
   const unsigned lead_extent = row_pitch;

   assert(conv->padding.top == 1u);

   template->ICNT0 = MIN2(THAMES_CONV_MMA_VECTOR, pixels);
   template->DECIM = __SE_DECIM_OFF;
   template->ICNT1 = conv->window.width;
   template->DIM1 = 1;
   template->ICNT2 = conv->window.height;
   template->DIM2 = row_pitch;
   template->ICNT3 = operation->ifm.channels;
   template->DIM3 = conv->tile_pitch;
   template->ICNT4 = pixel_blocks;
   template->DIM4 = THAMES_CONV_MMA_VECTOR;
   template->ICNT5 = slice->groups;

   template->DECDIM1 = __SE_DECDIM_DIM4;
   template->DECDIM1SD = __SE_DECDIMSD_DIM2;
   template->DECDIM1_WIDTH = row_extent;
   template->INVERSE_DECDIM1_WIDTH = lead_extent;

   template->DECDIM2 = __SE_DECDIM_DIM4;
   template->DECDIM2SD = __SE_DECDIMSD_DIM1;
   template->DECDIM2_WIDTH = row_pitch;
   template->DECDIM2_MODE = __SE_DECDIM2_MODE_HORIZ_ZERO_PAD;
   template->SPAD_PAD_WIDTH = conv->padding.left;

   if (tail) {
      template->LEZR = __SE_LEZR_ICNT3;
      template->LEZR_CNT = tail;
   }

   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->PROMOTE = __SE_PROMOTE_OFF;

   if (input->zero_point == 0)
      template->FILLVAL = __SE_FILLVAL_ZERO;
   else
      template->FILLVAL = __SE_FILLVAL_USER;

   template->DIMFMT = __SE_DIMFMT_6D;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v2;
}

static void
build_store_template(__SA_TEMPLATE_v1 *template, const struct thames_operation *operation,
                     const struct conv_slice *slice,
                     const struct thames_tensor *output, unsigned pixels,
                     unsigned pixel_blocks)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane_stride = thames_tensor_get_plane_stride(output);
   const unsigned channels = conv_count_channels_from_slice(operation, slice);

   template->ICNT0 = THAMES_CONV_MMA_VECTOR;
   template->ICNT1 = THAMES_CONV_BANK_ROWS;
   template->DIM1 = plane_stride;
   template->ICNT2 = conv->input_banks;
   template->DIM2 = THAMES_CONV_MMA_VECTOR;
   template->ICNT3 = pixel_blocks;
   template->DIM3 = THAMES_CONV_MMA_VECTOR;
   template->ICNT4 = slice->groups;
   template->DIM4 = plane_stride * THAMES_CONV_BANK_ROWS;

   if (conv->input_banks > 1u) {
      template->DECDIM1 = __SA_DECDIM_DIM2;
      template->DECDIM1SD = __SA_DECDIMSD_DIM0;
      template->DECDIM1_WIDTH = (conv->input_banks - 1u) * THAMES_CONV_BANK_ROWS;
      template->INV_DD1 = __SA_INV_DD_ON;
   }

   template->DECDIM2 = __SA_DECDIM_DIM3;
   template->DECDIM2SD = __SA_DECDIMSD_DIM0;
   template->DECDIM2_WIDTH = pixels;

   template->DECDIM3 = __SA_DECDIM_DIM4;
   template->DECDIM3SD = __SA_DECDIMSD_DIM1;
   template->DECDIM3_WIDTH = plane_stride * channels;

   template->VECLEN = __SA_VECLEN_32ELEMS;
   template->DIMFMT = __SA_DIMFMT_5D;
}

static void
build_table_template(__SA_TEMPLATE_v1 *template, const struct thames_conv *conv,
                     unsigned groups, unsigned channels,
                     unsigned row_elements, unsigned vector_length)
{
   template->ICNT0 = row_elements;
   template->ICNT1 = groups;
   template->DIM1 = THAMES_CONV_BANK_ROWS;
   template->DECDIM1_WIDTH = channels;
   template->DECDIM1 = __SA_DECDIM_DIM1;
   template->VECLEN = vector_length;
   template->DIMFMT = __SA_DIMFMT_2D;
}

static void
build_mma_config(__HWA_CONFIG_REG_v1 *config, const struct thames_conv *conv)
{
   const unsigned input_banks = conv->input_banks;
   const uint16_t sat_min = (uint16_t)(int16_t)INT8_MIN;
   const uint16_t sat_max = (uint16_t)(int16_t)INT8_MAX;

   config->A_ATYPE = __MMA_A_CONFIG_ATYPE_INT8;
   config->A_ARF_SIZE = 64;

   config->B_BSWPER = THAMES_CONV_BANK_ROWS;
   config->B_BRSTPER = THAMES_CONV_BANK_ROWS;
   config->B_BTYPE = __MMA_B_CONFIG_SIZE8;

   if (conv->input_is_nhwc)
      config->B_ORDER = __MMA_B_CONFIG_COL;

   config->C_ATYPE = __MMA_C_CONFIG_ATYPE_SA;
   config->C_ARF_C7 = 1;
   config->C_BTYPE = __MMA_C_CONFIG_BTYPE_INT8;
   config->C_OPERATION0 = __MMA_C_CONFIG_MULPLUS;
   config->C_LOP0 = __MMA_C_CONFIG_LOP_BIAS;
   config->C_OPERATION1 = __MMA_C_CONFIG_MULPLUS;
   config->C_LOP1 = __MMA_C_CONFIG_LOP_C;
   config->C_BIASORDER = __MMA_C_CONFIG_BIAS_ORDER_COLUMN;
   config->C_HWLDDST = __MMA_C_CONFIG_HWLDDST_X4_0;
   config->C_HWLDTYPE = __MMA_C_CONFIG_HWLDTYPE_INT8;
   config->C_OPSTART = __MMA_C_CONFIG_OPSTART_OPERATION0;
   config->C_OP0PER = THAMES_CONV_BANK_ROWS;
   config->C_OP1PER = (input_banks - 1u) * THAMES_CONV_BANK_ROWS;
   config->C_BSWPER = THAMES_CONV_BANK_ROWS;
   config->C_CRSWPER = input_banks * THAMES_CONV_BANK_ROWS;
   config->C_CWSWPER = input_banks * THAMES_CONV_BANK_ROWS;
   config->C_CRRSTPER = THAMES_CONV_BANK_ROWS;
   config->C_CWRSTPER = THAMES_CONV_BANK_ROWS;

   config->X_RE = 1;
   config->X_RANGE = __MMA_X_CONFIG_RANGE_DISABLE_NOINIT;
   config->X_SCALE_SHIFT_CTRL = __MMA_X_CONFIG_SCALE_SHIFT_CTRL_ENABLE;
   config->X_SHIFT = __MMA_X_CONFIG_SHIFT_ROW_UNSIGNED;
   config->X_CTYPE = __MMA_X_CONFIG_CTYPE_INT32;
   config->X_XTYPE = __MMA_X_CONFIG_XTYPE_INT8;
   config->X_CRRSTPER = THAMES_CONV_BANK_ROWS;
   config->X_CSTART = 1;
   config->X_CSWPER = input_banks * THAMES_CONV_BANK_ROWS;

   config->X_PSAT = 1;
   config->X_SAT_MIN_5_0 = sat_min & 0x3fu;
   config->X_SAT_MIN_12_6 = (sat_min >> 6) & 0x7fu;
   config->X_SAT_MIN_15_13 = (sat_min >> 13) & 0x7u;
   config->X_SAT_MAX_3_0 = sat_max & 0xfu;
   config->X_SAT_MAX_8_4 = (sat_max >> 4) & 0x1fu;
   config->X_SAT_MAX_15_9 = (sat_max >> 9) & 0x7fu;
}

static void
build_tile_read_template(__SE_TEMPLATE_v1 *template,
                         const struct thames_operation *operation,
                         const struct thames_tensor *input,
                         unsigned pixel_blocks)
{
   template->ICNT0 = THAMES_CONV_MMA_VECTOR;
   template->ICNT1 = pixel_blocks;
   template->DIM1 = THAMES_CONV_MMA_VECTOR;
   template->ICNT2 = conv_count_tile_planes(operation);
   template->DIM2 = thames_tensor_get_plane_stride(input);
   template->ICNT3 = 1;
   template->ICNT4 = 1;
   template->ICNT5 = 1;
   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->DIMFMT = __SE_DIMFMT_3D;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v1;
}

static void
build_tile_write_template(__SA_TEMPLATE_v1 *template, const struct thames_operation *operation,
                          unsigned pixel_blocks)
{
   const struct thames_conv *conv = &operation->conv;

   template->ICNT0 = THAMES_CONV_MMA_VECTOR;
   template->ICNT1 = pixel_blocks;
   template->DIM1 = THAMES_CONV_MMA_VECTOR;
   template->ICNT2 = conv_count_tile_planes(operation);
   template->DIM2 = conv->tile_pitch;
   template->ICNT3 = 1;
   template->ICNT4 = 1;
   template->ICNT5 = 1;
   template->VECLEN = __SA_VECLEN_32ELEMS;
   template->DIMFMT = __SA_DIMFMT_3D;
}

static struct conv_configs *
alloc_conv_configs(struct thames_subgraph *subgraph, struct conv_chunk *chunk)
{
   uint8_t *data;

   chunk->configs = thames_allocate_constants(subgraph, sizeof(struct conv_configs), CONV_CONFIG_SIZE);
   chunk->tile_read = thames_allocate_constants(subgraph, sizeof(__SE_TEMPLATE_v1), CONV_CONFIG_SIZE);
   chunk->tile_write = thames_allocate_constants(subgraph, sizeof(__SA_TEMPLATE_v1), CONV_CONFIG_SIZE);

   data = subgraph->constants_data + chunk->configs;

   return (struct conv_configs *)data;
}

static void
build_conv_tile_templates(struct thames_subgraph *subgraph,
                          const struct thames_operation *operation,
                          const struct conv_chunk *chunk,
                          const struct thames_tensor *input, unsigned blocks)
{
   uint8_t *data;

   data = subgraph->constants_data + chunk->tile_read;
   build_tile_read_template((__SE_TEMPLATE_v1 *)data, operation, input, blocks);

   data = subgraph->constants_data + chunk->tile_write;
   build_tile_write_template((__SA_TEMPLATE_v1 *)data, operation, blocks);
}

static void
build_strided_weights_template(__SE_TEMPLATE_v2 *template,
                               const struct thames_conv *conv, unsigned rows,
                               unsigned blocks)
{
   template->ICNT0 = MIN2(conv->taps, THAMES_CONV_MMA_VECTOR);
   template->ICNT1 = THAMES_CONV_BANK_ROWS;
   template->DIM1 = conv->panel_pitch;
   template->ICNT2 = conv->input_banks;
   template->DIM2 = THAMES_CONV_MMA_VECTOR;
   template->ICNT3 = blocks;
   template->ICNT4 = rows;

   template->DECDIM1 = __SE_DECDIM_DIM2;
   template->DECDIM1SD = __SE_DECDIMSD_DIM0;
   template->DECDIM1_WIDTH = conv->taps;
   template->DECDIM2 = __SE_DECDIM_DIM1;
   template->DECDIM2SD = __SE_DECDIMSD_DIM0;
   template->DECDIM2_WIDTH = THAMES_CONV_BANK_ROWS * conv->panel_pitch;

   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->DIMFMT = __SE_DIMFMT_5D;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v2;
}

static void
build_strided_activations_template(__SE_TEMPLATE_v2 *template,
                                   const struct thames_operation *operation,
                                   const struct thames_tensor *input,
                                   unsigned rows, unsigned blocks,
                                   unsigned chunk_reach)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned tail = conv->input_banks * THAMES_CONV_BANK_ROWS - conv->taps;
   const unsigned row_pitch = thames_tensor_get_row_pitch(input);

   assert(conv->window.stride_width == 2u);

   template->ICNT0 = THAMES_CONV_MMA_VECTOR * conv->window.stride_width;
   template->DECIM = __SE_DECIM_2;
   template->ICNT1 = conv->window.width;
   template->DIM1 = 1;
   template->ICNT2 = conv->window.height;
   template->DIM2 = row_pitch;
   template->ICNT3 = operation->ifm.channels;
   template->DIM3 = conv->tile_pitch;
   template->ICNT4 = blocks;
   template->DIM4 = THAMES_CONV_MMA_VECTOR * conv->window.stride_width;
   template->ICNT5 = rows;
   template->DIM5 = row_pitch * conv->window.stride_height;

   template->DECDIM1 = __SE_DECDIM_DIM4;
   template->DECDIM1SD = __SE_DECDIMSD_DIM1;
   template->DECDIM1_WIDTH = row_pitch;
   template->DECDIM2 = __SE_DECDIM_DIM5;
   template->DECDIM2SD = __SE_DECDIMSD_DIM2;
   template->DECDIM2_WIDTH = chunk_reach;

   if (tail) {
      template->LEZR = __SE_LEZR_ICNT3;
      template->LEZR_CNT = tail;
   }

   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->PROMOTE = __SE_PROMOTE_OFF;

   template->FILLVAL = __SE_FILLVAL_USER;

   template->DIMFMT = __SE_DIMFMT_6D;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v2;
}

static void
build_strided_nhwc_activations_template(__SE_TEMPLATE_v2 *template,
                                        const struct thames_operation *operation,
                                        const struct thames_tensor *input,
                                        unsigned rows, unsigned blocks,
                                        unsigned chunk_reach)
{
   const unsigned row_pitch = thames_tensor_get_row_pitch(input);
   const unsigned pixel_step = operation->conv.window.stride_width * operation->ifm.channels;

   template->ICNT0 = THAMES_CONV_MMA_VECTOR;
   template->ICNT1 = THAMES_CONV_BLOCK_PIXELS;
   template->DIM1 = pixel_step;
   template->ICNT2 = operation->conv.window.height;
   template->DIM2 = row_pitch;
   template->ICNT3 = blocks;
   template->DIM3 = THAMES_CONV_BLOCK_PIXELS * pixel_step;
   template->ICNT4 = rows;
   template->DIM4 = row_pitch * operation->conv.window.stride_height;
   template->ICNT5 = 1;

   template->DECDIM1 = __SE_DECDIM_DIM3;
   template->DECDIM1SD = __SE_DECDIMSD_DIM1;
   template->DECDIM1_WIDTH = row_pitch;
   template->DECDIM2 = __SE_DECDIM_DIM4;
   template->DECDIM2SD = __SE_DECDIMSD_DIM2;
   template->DECDIM2_WIDTH = chunk_reach;

   template->FILLVAL = __SE_FILLVAL_USER;

   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->DIMFMT = __SE_DIMFMT_5D;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v2;
}

static void
build_strided_store_template(__SA_TEMPLATE_v1 *template,
                             const struct thames_conv *conv,
                             const struct thames_tensor *output, unsigned rows,
                             unsigned blocks)
{
   const unsigned plane_stride = thames_tensor_get_plane_stride(output);
   const unsigned output_width = output->shape.width;

   template->ICNT0 = THAMES_CONV_MMA_VECTOR;
   template->ICNT1 = THAMES_CONV_BANK_ROWS;
   template->DIM1 = plane_stride;
   template->ICNT2 = conv->input_banks;
   template->DIM2 = THAMES_CONV_MMA_VECTOR;
   template->ICNT3 = blocks;
   template->DIM3 = THAMES_CONV_MMA_VECTOR;
   template->ICNT4 = rows;
   template->DIM4 = output_width;
   template->ICNT5 = 1;
   template->DIM5 = plane_stride * THAMES_CONV_BANK_ROWS;

   if (conv->input_banks > 1u) {
      template->DECDIM1 = __SA_DECDIM_DIM2;
      template->DECDIM1SD = __SA_DECDIMSD_DIM0;
      template->DECDIM1_WIDTH = (conv->input_banks - 1u) * THAMES_CONV_BANK_ROWS;
      template->INV_DD1 = __SA_INV_DD_ON;
   }

   template->DECDIM2 = __SA_DECDIM_DIM3;
   template->DECDIM2SD = __SA_DECDIMSD_DIM0;
   template->DECDIM2_WIDTH = output_width;
   template->DECDIM3 = __SA_DECDIM_DIM5;
   template->DECDIM3SD = __SA_DECDIMSD_DIM1;
   template->DECDIM3_WIDTH = plane_stride * THAMES_CONV_BANK_ROWS;

   template->VECLEN = __SA_VECLEN_32ELEMS;
   template->DIMFMT = __SA_DIMFMT_6D;
}

static unsigned
conv_calc_strided_chunk_reach(const struct thames_operation *operation,
                              const struct thames_tensor *input,
                              enum conv_chunk_kind kind)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned row_pitch = thames_tensor_get_row_pitch(input);
   const unsigned bottom_reach = conv->window.height - 1u;

   if (conv->remainder_rows == 0u)
      return row_pitch * input->shape.height;

   if (kind == CONV_CHUNK_REMAINDER)
      return conv->remainder_rows * conv->window.stride_height * row_pitch;

   return (conv->chunk_rows * conv->window.stride_height + bottom_reach) * row_pitch;
}

static void
build_strided_chunk_configs(struct thames_subgraph *subgraph,
                            const struct thames_operation *operation,
                            struct conv_chunk *chunk,
                            const struct thames_tensor *input,
                            const struct thames_tensor *output,
                            enum conv_chunk_kind kind)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned output_blocks = DIV_ROUND_UP(output->shape.width, THAMES_CONV_MMA_VECTOR);
   const unsigned chunk_reach = conv_calc_strided_chunk_reach(operation, input, kind);
   const unsigned chunk_blocks = DIV_ROUND_UP(chunk_reach, THAMES_CONV_MMA_VECTOR);
   struct conv_configs *configs;
   unsigned rows;

   if (kind == CONV_CHUNK_REMAINDER)
      rows = conv->remainder_rows;
   else
      rows = conv->chunk_rows;

   build_chunk_body(chunk, operation, output_blocks * rows, 1u);
   chunk->tile_vectors = conv_count_tile_planes(operation) * chunk_blocks;
   chunk->fill = (unsigned)(uint8_t)input->zero_point;

   configs = alloc_conv_configs(subgraph, chunk);

   build_strided_weights_template(&configs->weights_template, conv, rows, output_blocks);

   if (conv->input_is_nhwc) {
      build_strided_nhwc_activations_template(&configs->activations_template, operation, input, rows, output_blocks, chunk_reach);
   } else {
      build_strided_activations_template(&configs->activations_template, operation, input, rows, output_blocks, chunk_reach);
   }

   build_strided_store_template(&configs->store_template, conv, output, rows, output_blocks);

   build_table_template(&configs->bias_table_template, conv, 1u, THAMES_CONV_BANK_ROWS, CONV_BIAS_ROW, __SA_VECLEN_8ELEMS);
   build_table_template(&configs->scale_table_template, conv, 1u, THAMES_CONV_BANK_ROWS, THAMES_CONV_BANK_ROWS, __SA_VECLEN_32ELEMS);

   build_mma_config(&configs->mma_config, conv);

   build_conv_tile_templates(subgraph, operation, chunk, input, chunk_blocks);
}

static void
build_chunk_configs(struct thames_subgraph *subgraph,
                    const struct thames_operation *operation,
                    struct conv_chunk *chunk,
                    const struct thames_tensor *input,
                    const struct thames_tensor *output,
                    const struct conv_slice *slice, unsigned pixels)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned pixel_blocks = conv_calc_pixel_blocks(pixels);
   const unsigned row_pitch = thames_tensor_get_row_pitch(input);
   const unsigned channels = conv_count_channels_from_slice(operation, slice);
   struct conv_configs *configs;

   build_chunk_body(chunk, operation, pixel_blocks, slice->groups);
   chunk->tile_vectors = operation->ifm.channels * pixel_blocks;

   configs = alloc_conv_configs(subgraph, chunk);

   build_weights_template(&configs->weights_template, operation, slice, pixel_blocks);

   if (conv->walk == CONV_WALK_POINTWISE) {
      build_pointwise_activations_template(&configs->activations_template, operation, slice, input, pixels, pixel_blocks);
   } else {
      chunk->fill = (unsigned)(uint8_t)input->zero_point;
      chunk->activations_offset = -(int)conv_calc_window_reach(operation, row_pitch);
      build_windowed_activations_template(&configs->activations_template, operation, slice, input, pixels, pixel_blocks);
   }

   build_store_template(&configs->store_template, operation, slice, output, pixels, pixel_blocks);

   build_table_template(&configs->bias_table_template, conv, slice->groups, channels, CONV_BIAS_ROW, __SA_VECLEN_8ELEMS);
   build_table_template(&configs->scale_table_template, conv, slice->groups, channels, THAMES_CONV_BANK_ROWS, __SA_VECLEN_32ELEMS);

   build_mma_config(&configs->mma_config, conv);

   build_conv_tile_templates(subgraph, operation, chunk, input, pixel_blocks);
}

void
thames_conv_build_configs(struct thames_subgraph *subgraph,
                          const struct thames_operation *operation,
                          struct conv_chunk *chunks,
                          const struct thames_tensor *input,
                          const struct thames_tensor *output,
                          const struct conv_slice *slice)
{
   const struct thames_conv *conv = &operation->conv;
   struct conv_chunk *full = &chunks[CONV_CHUNK_FULL];
   struct conv_chunk *remainder = &chunks[CONV_CHUNK_REMAINDER];
   ASSERTED const unsigned plane_pixels = output->shape.height * output->shape.width;

   if (conv->walk == CONV_WALK_STRIDED) {
      build_strided_chunk_configs(subgraph, operation, full, input, output, CONV_CHUNK_FULL);

      if (conv->remainder_rows)
         build_strided_chunk_configs(subgraph, operation, remainder, input, output, CONV_CHUNK_REMAINDER);
   } else {
      if (conv->walk == CONV_WALK_POINTWISE)
         assert(plane_pixels <= THAMES_CONV_BLOCK_PIXELS || plane_pixels >= 2u * THAMES_CONV_BLOCK_PIXELS);

      build_chunk_configs(subgraph, operation, full, input, output, slice, conv->chunk_pixels);

      if (conv->remainder_pixels)
         build_chunk_configs(subgraph, operation, remainder, input, output, slice, conv->remainder_pixels);
   }
}
