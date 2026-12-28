/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <stddef.h>

#include "util/macros.h"

#include "../thames_ml.h"
#include "thames_codegen.h"
#include "thames_dw_priv.h"

#define DW_STRIP_WIDTH 64u
#define DW_MIN_STORES  27u

static unsigned
dw_calc_row_stores(const struct thames_operation *operation)
{
   const unsigned width = dw_calc_padded_width(operation);
   const unsigned height = dw_calc_padded_height(operation);
   const unsigned strips = DIV_ROUND_UP(width, DW_STRIP_WIDTH);

   return 2u * strips * height - 4u;
}

static unsigned
dw_store_count(const struct thames_operation *operation)
{
   return MAX2(dw_calc_row_stores(operation), DW_MIN_STORES);
}

static unsigned
dw_calc_lezr_count(const struct thames_operation *operation)
{
   const unsigned lezr_floor = 2u * operation->conv.window.height - 1u;

   return lezr_floor + dw_store_count(operation) - dw_calc_row_stores(operation);
}

static void
set_se_fill(__SE_TEMPLATE_v2 *template, const struct thames_tensor *input)
{
   if (input->zero_point == 0)
      template->FILLVAL = __SE_FILLVAL_ZERO;
   else
      template->FILLVAL = __SE_FILLVAL_USER;
}

static void
build_weights_template(__SE_TEMPLATE_v2 *template, const struct thames_operation *operation,
                       const struct thames_tensor *input)
{
   template->ICNT0 = THAMES_DW_MMA_VECTOR;
   template->ICNT1 = 1u;
   template->INVERSE_DECDIM1_WIDTH = 1u;
   template->ICNT2 = 2u;
   template->ICNT3 = dw_calc_padded_height(operation);
   template->DECDIM1_WIDTH = operation->ifm.width + 1u;
   template->DIM3 = operation->ifm.width;
   template->DIM4 = 64;
   template->LEZR_CNT = dw_calc_lezr_count(operation);
   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->DIMFMT = __SE_DIMFMT_6D;
   template->DECDIM1 = __SE_DECDIM_DIM4;
   template->DECDIM2 = __SE_DECDIM_DIM3;
   template->LEZR = __SE_LEZR_ICNT4;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v2;

   set_se_fill(template, input);
}

static void
build_narrow_weights_template(__SE_TEMPLATE_v2 *template,
                              const struct thames_operation *operation,
                              const struct thames_tensor *input)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane = operation->ifm.height * operation->ifm.width;
   const unsigned pair_count = conv->chunk_channels / 2u;

   build_weights_template(template, operation, input);

   template->INVERSE_DECDIM2_WIDTH = operation->ifm.width + 1u;
   template->ICNT4 = 1u;
   template->ICNT5 = pair_count;
   template->DECDIM2_WIDTH = plane + operation->ifm.width + 1u;
   template->DIM2 = (int)plane;
   template->DIM5 = 2 * (int)plane;
   template->DECDIM1SD = __SE_DECDIMSD_DIM0;
   template->DECDIM2SD = __SE_DECDIMSD_DIM0;
}

static void
build_wide_weights_template(__SE_TEMPLATE_v2 *template,
                            const struct thames_operation *operation,
                            const struct thames_tensor *input)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane = operation->ifm.height * operation->ifm.width;
   const unsigned padded_width = dw_calc_padded_width(operation);
   const unsigned strips = DIV_ROUND_UP(padded_width, DW_STRIP_WIDTH);

   build_weights_template(template, operation, input);

   if (strips == 1u)
      template->INVERSE_DECDIM2_WIDTH = operation->ifm.width + 1u;
   else
      template->INVERSE_DECDIM2_WIDTH = operation->ifm.width;
   template->ICNT4 = strips;
   template->ICNT5 = conv->chunk_channels;
   template->DECDIM2_WIDTH = plane + template->INVERSE_DECDIM2_WIDTH;
   template->DIM2 = (int)THAMES_DW_MMA_VECTOR;
   template->DIM5 = (int)plane;
   template->DECDIM1SD = __SE_DECDIMSD_DIM2;
   template->DECDIM2SD = __SE_DECDIMSD_DIM2;
}

static void
build_activations_template(__SE_TEMPLATE_v2 *template,
                           const struct thames_operation *operation,
                           const struct thames_tensor *input)
{
   const unsigned plane = operation->ifm.height * operation->ifm.width;

   template->ICNT0 = THAMES_DW_MMA_VECTOR;
   template->ICNT1 = 1u;
   template->ICNT2 = 2u;
   template->INVERSE_DECDIM2_WIDTH = operation->ifm.width;
   template->ICNT3 = dw_calc_padded_height(operation);
   if (operation->ifm.width > 31u)
      template->DECDIM1_WIDTH = operation->ifm.width - 31u;
   template->DECDIM2_WIDTH = plane + operation->ifm.width;
   template->DIM3 = operation->ifm.width;
   template->DIM4 = 64;
   template->LEZR_CNT = dw_calc_lezr_count(operation);
   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->DIMFMT = __SE_DIMFMT_6D;
   template->DECDIM1 = __SE_DECDIM_DIM4;
   template->DECDIM2 = __SE_DECDIM_DIM3;
   template->LEZR = __SE_LEZR_ICNT4;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v2;

   set_se_fill(template, input);
}

static void
build_narrow_activations_template(__SE_TEMPLATE_v2 *template,
                                  const struct thames_operation *operation,
                                  const struct thames_tensor *input)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane = operation->ifm.height * operation->ifm.width;
   const unsigned pair_count = conv->chunk_channels / 2u;

   build_activations_template(template, operation, input);

   template->ICNT4 = 1u;
   template->ICNT5 = pair_count;
   template->DIM2 = (int)plane;
   template->DIM5 = 2 * (int)plane;
   template->DECDIM1SD = __SE_DECDIMSD_DIM0;
   template->DECDIM2SD = __SE_DECDIMSD_DIM0;
}

static void
build_wide_activations_template(__SE_TEMPLATE_v2 *template,
                                const struct thames_operation *operation,
                                const struct thames_tensor *input)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane = operation->ifm.height * operation->ifm.width;
   const unsigned padded_width = dw_calc_padded_width(operation);
   const unsigned strips = DIV_ROUND_UP(padded_width, DW_STRIP_WIDTH);

   build_activations_template(template, operation, input);

   template->ICNT4 = strips;
   template->ICNT5 = conv->chunk_channels;
   template->DIM2 = (int)THAMES_DW_MMA_VECTOR;
   template->DIM5 = (int)plane;
   template->DECDIM1SD = __SE_DECDIMSD_DIM2;
   template->DECDIM2SD = __SE_DECDIMSD_DIM2;
}

static void
build_store_template(__SA_TEMPLATE_v1 *template, const struct thames_operation *operation)
{
   const unsigned plane = operation->ifm.height * operation->ifm.width;

   template->ICNT0 = THAMES_DW_MMA_VECTOR;
   template->ICNT1 = 1u;
   template->ICNT2 = 2u;
   template->ICNT3 = dw_calc_padded_height(operation);
   template->ICNT4 = 0xffffffffu;
   template->DECDIM1_WIDTH = plane;
   template->DECDIM2_WIDTH = operation->ifm.width;
   template->DIM1 = plane;
   template->DIM3 = operation->ifm.width;
   template->DIM4 = 64;
   template->VECLEN = __SA_VECLEN_32ELEMS;
   template->DIMFMT = __SA_DIMFMT_6D;
   template->DECDIM1 = __SA_DECDIM_DIM3;
   template->DECDIM2 = __SA_DECDIM_DIM4;
}

static void
build_narrow_decimating_store_template(__SA_TEMPLATE_v1 *template,
                                       const struct thames_operation *operation)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned output_pitch = conv->output_plane_pitch;
   const unsigned pair_count = conv->chunk_channels / 2u;
   const unsigned output_width = operation->ofm.width;
   const unsigned output_height = operation->ofm.height;
   const unsigned kept_plane = output_height * output_width;
   const unsigned padded_pairs = (dw_calc_padded_height(operation) + 1u) / 2u;
   unsigned drop_keep_stride;
   unsigned decdim3_width;
   unsigned decdim3_dim;
   unsigned decdim3_sd;

   if (dw_choose_row_phase(operation) == 1u) {
      drop_keep_stride = 0u;
      decdim3_width = conv->chunk_channels * output_pitch;
      decdim3_dim = __SA_DECDIM_DIM5;
      decdim3_sd = __SA_DECDIMSD_DIM2;
   } else {
      drop_keep_stride = output_width;
      decdim3_width = output_width;
      decdim3_dim = __SA_DECDIM_DIM2;
      decdim3_sd = __SA_DECDIMSD_DIM0;
   }

   build_store_template(template, operation);

   template->ICNT1 = 2u;
   template->ICNT3 = padded_pairs;
   template->ICNT5 = pair_count;
   template->DIM1 = (int)output_pitch;
   template->DIM2 = (int)drop_keep_stride;
   template->DIM3 = (int)output_width;
   template->DIM5 = 2 * (int)output_pitch;
   template->DECDIM1_WIDTH = kept_plane;
   template->DECDIM2_WIDTH = output_width;
   template->DECDIM3_WIDTH = decdim3_width;
   template->DECDIM3 = decdim3_dim;
   template->DECDIM1SD = __SA_DECDIMSD_DIM0;
   template->DECDIM2SD = __SA_DECDIMSD_DIM0;
   template->DECDIM3SD = decdim3_sd;
}

static void
build_narrow_store_template(__SA_TEMPLATE_v1 *template,
                            const struct thames_operation *operation)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned output_pitch = conv->output_plane_pitch;
   const unsigned pair_count = conv->chunk_channels / 2u;

   if (conv->window.stride_width == 2u) {
      build_narrow_decimating_store_template(template, operation);
   } else {
      build_store_template(template, operation);

      template->ICNT5 = pair_count;
      template->DIM2 = (int)output_pitch;
      template->DIM5 = 2 * (int)output_pitch;
      template->DECDIM2SD = __SA_DECDIMSD_DIM0;
      template->DECDIM3_WIDTH = conv->chunk_channels * output_pitch;
      template->DECDIM3 = __SA_DECDIM_DIM5;
      template->DECDIM3SD = __SA_DECDIMSD_DIM2;
   }
}

static void
build_wide_store_template(__SA_TEMPLATE_v1 *template, const struct thames_operation *operation)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned output_pitch = conv->output_plane_pitch;

   assert(conv->window.stride_width == 1u);

   build_store_template(template, operation);

   template->ICNT5 = conv->chunk_channels;
   template->DIM2 = (int)THAMES_DW_MMA_VECTOR;
   template->DIM5 = (int)output_pitch;
   template->DECDIM2SD = __SA_DECDIMSD_DIM2;
}

static void
build_counter_template(__SA_TEMPLATE_v1 *template, const struct thames_operation *operation)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned taps = conv->window.height * conv->window.width;

   template->ICNT0 = taps;
   template->ICNT1 = conv->window.height;
   template->ICNT2 = conv->chunk_channels;
   template->DECDIM1_WIDTH = taps;
   template->DIM1 = taps;
   template->DIM2 = taps * conv->window.height;
   template->VECLEN = __SA_VECLEN_32ELEMS;
   template->DIMFMT = __SA_DIMFMT_3D;
}

static void
build_scale_table_template(__SA_TEMPLATE_v1 *template,
                           const struct thames_operation *operation)
{
   const unsigned taps = operation->conv.window.height * operation->conv.window.width;

   template->ICNT0 = 1u;
   template->ICNT1 = 2u;
   template->ICNT2 = 3u;
   template->ICNT3 = 0xffffffffu;
   template->ICNT5 = 0xffffffffu;
   template->DECDIM1_WIDTH = taps * operation->conv.window.height;
   template->DIM2 = 1;
   template->DIMFMT = __SA_DIMFMT_6D;
   template->DECDIM1 = __SA_DECDIM_DIM4;
}

static void
build_narrow_scale_table_template(__SA_TEMPLATE_v1 *template,
                                  const struct thames_operation *operation)
{
   build_scale_table_template(template, operation);

   template->ICNT4 = 20u;
   template->DIM1 = operation->conv.window.height;
   template->DIM4 = 2 * (int)operation->conv.window.height;
}

static void
build_wide_scale_table_template(__SA_TEMPLATE_v1 *template,
                                const struct thames_operation *operation)
{
   build_scale_table_template(template, operation);

   template->ICNT4 = 4u;
   template->DIM4 = (int)operation->conv.window.height;
}

static void
build_mma_config(__HWA_CONFIG_REG_v1 *config, const struct thames_operation *operation)
{
   const unsigned taps = operation->conv.window.height * operation->conv.window.width;
   const uint16_t sat_min = (uint16_t)(int16_t)INT8_MIN;
   const uint16_t sat_max = (uint16_t)(int16_t)INT8_MAX;

   config->A_ATYPE = __MMA_A_CONFIG_ATYPE_INT8;
   config->A_ARF_CTRL = 1u;
   config->A_ARF_SIZE = 64u;

   config->B_BSWPER = 23u;
   config->B_BRSTPER = 23u;
   config->B_BTYPE = __MMA_B_CONFIG_SIZE8;
   config->B_LDBOPT = __MMA_LDBOPT_MMA1;
   config->B_BCNT1_ENABLE = 1u;
   config->B_BOFFSET = taps;

   config->C_ATYPE = __MMA_C_CONFIG_ATYPE_SA;
   config->C_ARF_C7 = 1u;
   config->C_BTYPE = __MMA_C_CONFIG_BTYPE_INT8;
   config->C_OPERATION0 = __MMA_C_CONFIG_MULPLUS;
   config->C_LOP0 = __MMA_C_CONFIG_LOP_BIAS;
   config->C_OPERATION1 = __MMA_C_CONFIG_MULPLUS;
   config->C_LOP1 = __MMA_C_CONFIG_LOP_BIAS;
   config->C_OPSTART = __MMA_C_CONFIG_OPSTART_OPERATION0;
   config->C_BIASORDER = __MMA_C_CONFIG_BIAS_ORDER_COLUMN;
   config->C_HWLDDST = __MMA_C_CONFIG_HWLDDST_X4_0;
   config->C_HWLDTYPE = __MMA_C_CONFIG_HWLDTYPE_INT8;
   config->C_OP0PER = THAMES_DW_MMA_VECTOR;
   config->C_OP1PER = THAMES_DW_MMA_VECTOR;
   config->C_BSWPER = 1u;
   config->C_CRSWPER = 1u;
   config->C_CWSWPER = 1u;
   config->C_CRRSTPER = 4u;
   config->C_CWRSTPER = 4u;

   config->X_RE = 1u;
   config->X_PSAT = 1u;
   config->X_RANGE = __MMA_X_CONFIG_RANGE_DISABLE_NOINIT;
   config->X_SCALE_SHIFT_CTRL = __MMA_X_CONFIG_SCALE_SHIFT_CTRL_ENABLE;
   config->X_SHIFT = __MMA_X_CONFIG_SHIFT_ROW_UNSIGNED;
   config->X_XTYPE = __MMA_X_CONFIG_XTYPE_INT8;
   config->X_CTYPE = __MMA_X_CONFIG_CTYPE_INT32;
   config->X_SAT_MIN_5_0 = sat_min & 0x3fu;
   config->X_SAT_MIN_12_6 = (sat_min >> 6) & 0x7fu;
   config->X_SAT_MIN_15_13 = (sat_min >> 13) & 0x7u;
   config->X_SAT_MAX_3_0 = sat_max & 0xfu;
   config->X_SAT_MAX_8_4 = (sat_max >> 4) & 0x1fu;
   config->X_SAT_MAX_15_9 = (sat_max >> 9) & 0x7fu;
   config->X_CSWPER = 1u;
   config->X_CRRSTPER = 4u;
}

static void
build_mma_bank_preload(__HWA_CONFIG_REG_v1 *config,
                       const __HWA_CONFIG_REG_v1 *base)
{
   *config = *base;

   config->A_ARF_BASE = 3u;
   config->B_BSWPER = THAMES_DW_MMA_VECTOR;
   config->B_BRSTPER = THAMES_DW_MMA_VECTOR;
   config->B_BCNT1_ENABLE = 0u;
   config->B_BOFFSET = 0u;
   config->C_OPERATION0 = __MMA_C_CONFIG_MUL;
   config->C_LOP0 = __MMA_C_CONFIG_LOP_C;
   config->C_LOP1 = __MMA_C_CONFIG_LOP_C;
   config->C_OP1PER = 0u;
   config->C_BSWPER = THAMES_DW_MMA_VECTOR;
   config->C_CRSWPER = 0u;
   config->C_CWSWPER = 0u;
   config->C_CRRSTPER = THAMES_DW_MMA_VECTOR;
   config->C_CWRSTPER = THAMES_DW_MMA_VECTOR;
   config->X_PSAT = 0u;
   config->X_SAT = 1u;
   config->X_SCALE_SHIFT_CTRL = __MMA_X_CONFIG_SCALE_SHIFT_CTRL_DISABLE;
   config->X_SHIFT = 0u;
   config->X_SAT_MAX_3_0 = 0u;
   config->X_SAT_MAX_8_4 = 0u;
   config->X_CSWPER = THAMES_DW_MMA_VECTOR;
   config->X_CRRSTPER = THAMES_DW_MMA_VECTOR;
}

static void
build_mma_steady(__HWA_CONFIG_REG_v1 *config, const __HWA_CONFIG_REG_v1 *base,
                 const struct thames_operation *operation)
{
   *config = *base;

   config->B_BSWPER = 1u;
   config->B_BRSTPER = operation->conv.window.height;
   config->B_BOFFSET = 0u;
   config->B_LDBOPT = __MMA_LDBOPT_LDB3X;
}

static void
build_vperm_controls(struct dw_configs *configs)
{
   for (unsigned lane = 0; lane < DW_VPERM_CONTROL_SIZE; lane++) {
      configs->broadcast_low[lane] = 0x00u;

      if (lane < 16u)
         configs->bias_word[lane] = (uint8_t)(lane & 3u);
      else
         configs->bias_word[lane] = 0x00u;

      if (lane < 4u)
         configs->scale_shift_narrow[lane] = (uint8_t)(lane & 1u);
      else
         configs->scale_shift_narrow[lane] = 0x00u;

      if (lane < 16u)
         configs->bias_narrow[lane] = (uint8_t)(lane & 7u);
      else
         configs->bias_narrow[lane] = 0x40u;
   }
}

static void
build_tile_read_template(__SE_TEMPLATE_v1 *template, const struct thames_operation *operation,
                         const struct thames_tensor *input)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane = operation->ifm.height * operation->ifm.width;
   const unsigned blocks = DIV_ROUND_UP(plane, THAMES_DW_MMA_VECTOR);

   template->ICNT0 = THAMES_DW_MMA_VECTOR;
   template->ICNT1 = blocks;
   template->DIM1 = THAMES_DW_MMA_VECTOR;
   template->ICNT2 = conv->chunk_channels;
   template->DIM2 = thames_tensor_get_plane_stride(input);
   template->ICNT3 = 1u;
   template->ICNT4 = 1u;
   template->ICNT5 = 1u;
   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->DIMFMT = __SE_DIMFMT_3D;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v1;
}

static void
build_tile_write_template(__SA_TEMPLATE_v1 *template, const struct thames_operation *operation)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane = operation->ifm.height * operation->ifm.width;
   const unsigned blocks = DIV_ROUND_UP(plane, THAMES_DW_MMA_VECTOR);

   template->ICNT0 = THAMES_DW_MMA_VECTOR;
   template->ICNT1 = blocks;
   template->DIM1 = THAMES_DW_MMA_VECTOR;
   template->ICNT2 = conv->chunk_channels;
   template->DIM2 = plane;
   template->ICNT3 = 1u;
   template->ICNT4 = 1u;
   template->ICNT5 = 1u;
   template->VECLEN = __SA_VECLEN_32ELEMS;
   template->DIMFMT = __SA_DIMFMT_3D;
}

static void
build_column_select(struct thames_subgraph *subgraph, const struct thames_operation *operation,
                    struct dw_chunk *chunk)
{
   const unsigned phase = dw_choose_column_phase(operation);
   uint8_t *select;
   unsigned slot;
   unsigned index;

   slot = thames_allocate_constants(subgraph, DW_VPERM_CONTROL_SIZE, DW_VPERM_CONTROL_SIZE);
   select = (uint8_t *)(subgraph->constants_data + slot);

   for (index = 0; index < DW_VPERM_CONTROL_SIZE; index++)
      select[index] = (uint8_t)(2u * index + phase);

   chunk->column_select = slot;
}

void
thames_dw_build_configs(struct thames_subgraph *subgraph,
                        const struct thames_operation *operation, struct dw_chunk *chunk,
                        const struct thames_tensor *input)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane = operation->ifm.height * operation->ifm.width;
   struct dw_configs *configs;
   unsigned read_offset;
   unsigned write_offset;

   chunk->configs = thames_allocate_constants(subgraph, sizeof(struct dw_configs), DW_CONFIG_SIZE);
   configs = (struct dw_configs *)(subgraph->constants_data + chunk->configs);

   if (dw_choose_walk(operation) == DW_WALK_WIDE) {
      build_wide_weights_template(&configs->weights_template, operation, input);
      build_wide_activations_template(&configs->activations_template, operation, input);
      build_wide_store_template(&configs->store_template, operation);
      build_wide_scale_table_template(&configs->scale_table_template, operation);
   } else {
      build_narrow_weights_template(&configs->weights_template, operation, input);
      build_narrow_activations_template(&configs->activations_template, operation,
                                        input);
      build_narrow_store_template(&configs->store_template, operation);
      build_narrow_scale_table_template(&configs->scale_table_template, operation);
   }

   build_counter_template(&configs->counter_template, operation);

   build_mma_config(&configs->mma_config, operation);
   build_mma_bank_preload(&configs->mma_config_bank_preload,
                          &configs->mma_config);
   build_mma_steady(&configs->mma_config_steady, &configs->mma_config, operation);

   build_vperm_controls(configs);

   build_tile_read_template(&configs->tile_read_template, operation, input);
   build_tile_write_template(&configs->tile_write_template, operation);

   read_offset = (unsigned)offsetof(struct dw_configs, tile_read_template);
   write_offset = (unsigned)offsetof(struct dw_configs, tile_write_template);
   chunk->tile_read = chunk->configs + read_offset;
   chunk->tile_write = chunk->configs + write_offset;
   chunk->tile_vectors = conv->chunk_channels * DIV_ROUND_UP(plane, 32u);

   chunk->fill = (unsigned)(uint8_t)input->zero_point;
   chunk->activations_offset = -(int)(dw_calc_border_top(operation) * operation->ifm.width + dw_calc_border_left(operation));
   chunk->decimate = conv->window.stride_width == 2u;

   chunk->taps = conv->window.height * conv->window.width;
   chunk->window_height = conv->window.height;
   chunk->stores = dw_store_count(operation);

   if (chunk->decimate)
      build_column_select(subgraph, operation, chunk);
}
