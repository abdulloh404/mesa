/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */
/* This is the interface defines for MMLIB decoder component that implements video decoder on any HW engine */
#ifndef _MMLIB_DECODE_H
#define _MMLIB_DECODE_H

#include "mmlib.h"

typedef enum _mmlib_dec_dpb_tier
{
    MMLIB_DEC_TIER_NONE = 0x0,
    MMLIB_DEC_TIER_1    = 0x1,
    MMLIB_DEC_TIER_2    = 0x2
} mmlib_dec_dpb_tier;

typedef enum _mmlib_swizzle
{
    MMLIB_SWIZZLE_LINEAR = 0x0,
    MMLIB_SWIZZLE_64K    = 0x1,
    MMLIB_SWIZZLE_NUM_SWIZZLE
} mmlib_swizzle;

typedef enum _mmlib_decode_profile
{
    MMLIB_DEC_BASE_PROFILE   = 0x0,
    MMLIB_DEC_HIGH_PROFILE   = 0x1,
    MMLIB_DEC_HIGH10_PROFILE = 0x2,
    MMLIB_DEC_NUM_PROFILE
} mmlib_decode_profile;

typedef enum _mmlib_dec_buffer_type
{
    MMLIB_DEC_COMMAND_BUFFER   = 0x0,
    MMLIB_DEC_EMBEDDED_BUFFER  = 0x1,
    MMLIB_DEC_SESSION_BUFFER   = 0x2,
    MMLIB_DEC_BITSTREAM_BUFFER = 0x3,
    MMLIB_DEC_FEEDBACK_BUFFER  = 0x4,
    MMLIB_DEC_HISTOGRAM_BUFFER   = 0x5,    /**< Y (luma) histogram output */
    MMLIB_DEC_HISTOGRAM_U_BUFFER = 0x7,    /**< U (Cb) histogram output */
    MMLIB_DEC_HISTOGRAM_V_BUFFER = 0x8,    /**< V (Cr) histogram output */
    MMLIB_DEC_NUM_BUFFER
} mmlib_dec_buffer_type;

/** @enum mmlib_dec_histogram_component
 *  @brief Decode histogram component bits, for an engine's histogram_component_mask.
 *         Same bit layout as the D3D11/D3D12 decoder histogram component flags.
 */
typedef enum _mmlib_dec_histogram_component
{
    MMLIB_DEC_HISTOGRAM_COMPONENT_Y = 0x1,
    MMLIB_DEC_HISTOGRAM_COMPONENT_U = 0x2,
    MMLIB_DEC_HISTOGRAM_COMPONENT_V = 0x4,
} mmlib_dec_histogram_component;

typedef enum _mmlib_decode_type
{
    MMLIB_DECODE_TYPE_H264  = 0x0,
    MMLIB_DECODE_TYPE_HEVC  = 0x1,
    MMLIB_DECODE_TYPE_VP9   = 0x2,
    MMLIB_DECODE_TYPE_AV1   = 0x3,
    MMLIB_DECODE_TYPE_MJPEG = 0x4,
    MMLIB_DECODE_TYPE_DNX   = 0x5,
    MMLIB_DECODE_TYPE_COUNT,
} mmlib_decode_type;

/** @struct mmlib_dec_session_param
 *  @brief Video Decoder Session Parameter structure
 */
typedef struct _mmlib_dec_session_param
{
    mmlib_extent_2d       max_extent;    /**< Max decode resolution */
    mmlib_decode_type     codec;         /**< Video codec */
    mmlib_video_subsample sub_sample;    /**< Subsampling format for decode */
    uint32                max_bit_depth; /**< Max Bit depth */
    uint32                max_num_ref;   /**< Max number of references */
} mmlib_dec_session_param;


#define MMLIB_DEC_MAX_IMAGE_FORMATS 1
#define MMLIB_DEC_MAX_IMAGE_SWIZZLES 1

/** @struct mmlib_dec_image_requirements
 *  @brief Video Decoder structure to capture image requirements
 */
typedef struct _mmlib_dec_image_requirements
{
    mmlib_extent_2d     max_extent;  /**< Max output resolution - for inline scaler */
    mmlib_extent_2d     min_extent;  /**< Min output resolution - for inline scaler */
    uint8               num_formats; /**< Number of formats supported */
    mmlib_pixel_format  formats[MMLIB_DEC_MAX_IMAGE_FORMATS]; /**< Array of formats supported */
    uint8               num_swizzle; /**< Number of swizzle mode supported */
    mmlib_swizzle       swizzle[MMLIB_DEC_MAX_IMAGE_SWIZZLES]; /**< Array of swizzle mode supported */
} mmlib_dec_image_requirements;

/** @struct mmlib_dec_buffer_requirements
 *  @brief Video Decoder structure to capture decoder buffer requirements
 */
typedef struct _mmlib_dec_buffer_requirements
{
    uint32 size;       /**< Size of the buffer */
    uint8  cpu_access; /**< CPU access required */
} mmlib_dec_buffer_requirements;

/** @struct mmlib_dec_buffer
 *  @brief Video Decoder structure that holds decode buffer information
 */
typedef struct _mmlib_dec_buffer
{
    mmlib_dec_buffer_type buffer_type; /**< buffer types */
    mmlib_handle          buffer;      /**< buffer handle */
    uint32                offset;      /**< offset in the buffer */
    uint32*               cpu_ptr;     /**< CPU pointer to the buffer */
    mmlib_address         gpu_address; /**< GPU address of the buffer */
} mmlib_dec_buffer;

/** @struct mmlib_dec_image
 *  @brief Video Decoder structure that holds image information
 */
typedef struct _mmlib_dec_image
{
    mmlib_handle image;       /**< Image handle */
    uint8        array_slice; /**< array slice index */
} mmlib_dec_image;

/** @struct mmlib_dec_cmd_buffer
 *  @brief Video Decoder structure that holds the decode command
 */
typedef struct _mmlib_dec_cmd_buffer
{
    uint8               num_buffers;    /**< Number of buffers */
    mmlib_dec_buffer*   buffers;        /**< Array of buffers */
    uint8               num_refs;       /**< Number of reference frames */
    mmlib_surface_info* ref_surfaces;   /**< Array of reference surfaces */
    uint8*              ref_id;         /**< Array of reference frame ids */
    mmlib_surface_info  cur_surface;    /**< Decode output surface, not used in DPB Tier 3 */
    uint8               cur_id;         /**< Decode output image id */
    mmlib_surface_info  decode_surface; /**< Target decode output surface for application */
    uint64              dpb_size;       /**< size of DPB resource in bytes for tier1 only */
} mmlib_dec_cmd_buffer;

/* MMLIB interface structures */

/* H264 Defines */
#define MMLIB_DEC_H264_SCALING_LIST_4X4_NUM_LISTS    6
#define MMLIB_DEC_H264_SCALING_LIST_4X4_NUM_ELEMENTS 16
#define MMLIB_DEC_H264_SCALING_LIST_8X8_NUM_LISTS    2
#define MMLIB_DEC_H264_SCALING_LIST_8X8_NUM_ELEMENTS 64
#define MMLIB_DEC_H264_NUM_VIEWS                     16
#define MMLIB_DEC_H264_MAX_NUM_REF_PICS              16
#define MMLIB_DEC_H264_NUM_FIELDS                    2

typedef struct _mmlib_dec_h264_sps_flags
{
    uint32 direct_8x8_inference_flag            : 1;
    uint32 frame_mbs_only_flag                  : 1;
    uint32 delta_pic_order_always_zero_flag     : 1;
    uint32 separate_colour_plane_flag           : 1;
    uint32 gaps_in_frame_num_value_allowed_flag : 2;
    uint32 qpprime_y_zero_transform_bypass_flag : 1;
} mmlib_dec_h264_sps_flags;

typedef struct _mmlib_dec_h264_pps_flags
{
    uint32 transform_8x8_mode_flag                      : 1;
    uint32 redundant_pic_cnt_present_flag               : 1;
    uint32 constrained_intra_pred_flag                  : 1;
    uint32 deblocking_filter_control_present_flag       : 1;
    uint32 weighted_pred_flag                           : 1;
    uint32 bottom_field_pic_order_in_frame_present_flag : 1;
    uint32 entropy_coding_mode_flag                     : 1;
    uint32 weighted_bipred_idc                          : 2;
} mmlib_dec_h264_pps_flags;

typedef struct _mmlib_dec_h264_pic_flags
{
    uint32 field_pic_flag               : 1;
    uint32 bottom_field_flag            : 1;
    uint32 mbaff_frame_flag             : 1;
    uint32 sp_for_switch_flag           : 1;
    uint32 chroma_format_idc            : 2;
    uint32 ref_pic_flag                 : 1;
    uint32 mbs_consecutive_flag         : 1;
    uint32 min_luma_bipred_size8x8_flag : 1;
    uint32 intra_pic_flag               : 1;
} mmlib_dec_h264_pic_flags;

typedef struct _mmlib_dec_h264_ext_flags
{
    uint32 extension_enabled_flag : 1;
    uint32 seek_flag              : 1;
} mmlib_dec_h264_ext_flags;

typedef struct _mmlib_dec_h264
{
    mmlib_dec_h264_sps_flags sps_flags;
    mmlib_dec_h264_pps_flags pps_flags;
    mmlib_dec_h264_pic_flags pic_flags;
    mmlib_dec_h264_ext_flags ext_flags;
    uint32                   profile_idc;
    uint32                   level_idc;
    uint32                   curr_pic_id;
    int32                    curr_field_order_cnt[MMLIB_DEC_H264_NUM_FIELDS];
    uint16                   frame_num;
    uint8                    max_num_ref_frames;
    uint8                    bit_depth_luma_minus8;
    uint8                    bit_depth_chroma_minus8;
    uint32                   ref_frame_id_list[MMLIB_DEC_H264_MAX_NUM_REF_PICS];
    int32                    field_order_cnt_list[MMLIB_DEC_H264_MAX_NUM_REF_PICS][MMLIB_DEC_H264_NUM_FIELDS];
    uint16                   frame_num_list[MMLIB_DEC_H264_MAX_NUM_REF_PICS];
    uint32                   curr_pic_ref_frame_num;
    uint16                   used_for_long_term_ref_flags;
    uint32                   used_for_reference_flags;
    uint16                   non_existing_frame_flags;
    uint8                    log2_max_frame_num_minus4;
    uint8                    pic_order_cnt_type;
    uint8                    log2_max_pic_order_cnt_lsb_minus4;
    uint32                   pic_width_in_mbs_minus1;
    uint32                   pic_height_in_mbs_minus1;
    uint8                    num_ref_idx_l0_default_active_minus1;
    uint8                    num_ref_idx_l1_default_active_minus1;
    int8                     pic_init_qp_minus26;
    int8                     pic_init_qs_minus26;
    int8                     chroma_qp_index_offset;
    int8                     second_chroma_qp_index_offset;

    /* scaling lists */
    uint8                    scaling_list_4x4[MMLIB_DEC_H264_SCALING_LIST_4X4_NUM_LISTS][MMLIB_DEC_H264_SCALING_LIST_4X4_NUM_ELEMENTS];
    uint8                    scaling_list_8x8[MMLIB_DEC_H264_SCALING_LIST_8X8_NUM_LISTS][MMLIB_DEC_H264_SCALING_LIST_8X8_NUM_ELEMENTS];

    /* MVC */
    uint8                    num_views_minus1;
    uint16                   view_id[MMLIB_DEC_H264_NUM_VIEWS];
    uint8                    num_anchor_refs_l0[MMLIB_DEC_H264_NUM_VIEWS];
    uint16                   anchor_ref_l0[MMLIB_DEC_H264_NUM_VIEWS][MMLIB_DEC_H264_MAX_NUM_REF_PICS];
    uint8                    num_anchor_refs_l1[MMLIB_DEC_H264_NUM_VIEWS];
    uint16                   anchor_ref_l1[MMLIB_DEC_H264_NUM_VIEWS][MMLIB_DEC_H264_MAX_NUM_REF_PICS];
    uint8                    num_non_anchor_refs_l0[MMLIB_DEC_H264_NUM_VIEWS];
    uint16                   non_anchor_ref_l0[MMLIB_DEC_H264_NUM_VIEWS][MMLIB_DEC_H264_MAX_NUM_REF_PICS];
    uint8                    num_non_anchor_refs_l1[MMLIB_DEC_H264_NUM_VIEWS];
    uint16                   non_anchor_ref_l1[MMLIB_DEC_H264_NUM_VIEWS][MMLIB_DEC_H264_MAX_NUM_REF_PICS];
    uint16                   curr_view_id;
    uint8                    anchor_pic_flag;
    uint8                    inter_view_flag;
    uint16                   view_id_list[MMLIB_DEC_H264_NUM_VIEWS];

    /* FMO (might not be needed?) */
    uint8                    num_slice_groups_minus1;
    uint8                    slice_group_map_type;
    uint16                   slice_group_change_rate_minus1;
    uint8                    slice_group_map[810];
} mmlib_dec_h264;

/* H265 Defines */
#define MMLIB_DEC_H265_SCALING_LIST_4X4_NUM_LISTS      6
#define MMLIB_DEC_H265_SCALING_LIST_4X4_NUM_ELEMENTS   16
#define MMLIB_DEC_H265_SCALING_LIST_8X8_NUM_LISTS      6
#define MMLIB_DEC_H265_SCALING_LIST_8X8_NUM_ELEMENTS   64
#define MMLIB_DEC_H265_SCALING_LIST_16X16_NUM_LISTS    6
#define MMLIB_DEC_H265_SCALING_LIST_16X16_NUM_ELEMENTS 64
#define MMLIB_DEC_H265_SCALING_LIST_32X32_NUM_LISTS    2
#define MMLIB_DEC_H265_SCALING_LIST_32X32_NUM_ELEMENTS 64
#define MMLIB_DEC_H265_CHROMA_QP_OFFSET_LIST_SIZE      6
#define MMLIB_DEC_H265_TILE_COLS_LIST_SIZE             19
#define MMLIB_DEC_H265_TILE_ROWS_LIST_SIZE             21
#define MMLIB_DEC_H265_MAX_NUM_REF_PICS                15
#define MMLIB_DEC_H265_MAX_RPS_SIZE                    8

typedef struct _mmlib_dec_h265_sps_flags
{
    uint32 separate_colour_plane_flag              : 1;
    uint32 scaling_list_enabled_flag               : 1;
    uint32 amp_enabled_flag                        : 1;
    uint32 sample_adaptive_offset_enabled_flag     : 1;
    uint32 pcm_enabled_flag                        : 1;
    uint32 pcm_loop_filter_disabled_flag           : 1;
    uint32 long_term_ref_pics_present_flag         : 1;
    uint32 sps_temporal_mvp_enabled_flag           : 1;
    uint32 strong_intra_smoothing_enabled_flag     : 1;
    uint32 transform_skip_rotate_enabled_flag      : 1;
    uint32 transform_skip_context_enabled_flag     : 1;
    uint32 implicit_rdpcm_enabled_flag             : 1;
    uint32 explicit_rdpcm_enabled_flag             : 1;
    uint32 extended_precision_processing_flag      : 1;
    uint32 intra_smoothing_disabled_flag           : 1;
    uint32 high_precision_offsets_enabled_flag     : 1;
    uint32 persistent_rice_adaptation_enabled_flag : 1;
    uint32 cabac_bypass_alignment_enabled_flag     : 1;
} mmlib_dec_h265_sps_flags;

typedef struct _mmlib_dec_h265_pps_flags
{
    uint32 dependent_slice_segments_enabled_flag       : 1;
    uint32 output_flag_present_flag                    : 1;
    uint32 sign_data_hiding_enabled_flag               : 1;
    uint32 cabac_init_present_flag                     : 1;
    uint32 constrained_intra_pred_flag                 : 1;
    uint32 transform_skip_enabled_flag                 : 1;
    uint32 cu_qp_delta_enabled_flag                    : 1;
    uint32 pps_slice_chroma_qp_offsets_present_flag    : 1;
    uint32 weighted_pred_flag                          : 1;
    uint32 weighted_bipred_flag                        : 1;
    uint32 transquant_bypass_enabled_flag              : 1;
    uint32 tiles_enabled_flag                          : 1;
    uint32 entropy_coding_sync_enabled_flag            : 1;
    uint32 uniform_spacing_flag                        : 1;
    uint32 loop_filter_across_tiles_enabled_flag       : 1;
    uint32 pps_loop_filter_across_slices_enabled_flag  : 1;
    uint32 deblocking_filter_override_enabled_flag     : 1;
    uint32 pps_deblocking_filter_disabled_flag         : 1;
    uint32 lists_modification_present_flag             : 1;
    uint32 slice_segment_header_extension_present_flag : 1;
    uint32 cross_component_prediction_enabled_flag     : 1;
    uint32 chroma_qp_offset_list_enabled_flag          : 1;
} mmlib_dec_h265_pps_flags;

typedef struct _mmlib_dec_h265_pic_flags
{
    uint32 irap_pic_flag   : 1;
    uint32 idr_pic_flag    : 1;
    uint32 is_ref_pic_flag : 1;
} mmlib_dec_h265_pic_flags;

typedef struct _mmlib_dec_h265
{
    mmlib_dec_h265_sps_flags sps_flags;
    mmlib_dec_h265_pps_flags pps_flags;
    mmlib_dec_h265_pic_flags pic_flags;
    uint8                    sps_max_dec_pic_buffering_minus1;
    uint8                    chroma_format_idc;
    uint32                   pic_width_in_luma_samples;
    uint32                   pic_height_in_luma_samples;
    uint8                    bit_depth_luma_minus8;
    uint8                    bit_depth_chroma_minus8;
    uint8                    log2_max_pic_order_cnt_lsb_minus4;
    uint8                    log2_min_luma_coding_block_size_minus3;
    uint8                    log2_diff_max_min_luma_coding_block_size;
    uint8                    log2_min_transform_block_size_minus2;
    uint8                    log2_diff_max_min_transform_block_size;
    uint8                    max_transform_hierarchy_depth_inter;
    uint8                    max_transform_hierarchy_depth_intra;
    uint8                    pcm_sample_bit_depth_luma_minus1;
    uint8                    pcm_sample_bit_depth_chroma_minus1;
    uint8                    log2_min_pcm_luma_coding_block_size_minus3;
    uint8                    log2_diff_max_min_pcm_luma_coding_block_size;
    uint8                    num_extra_slice_header_bits;
    int8                     init_qp_minus26;
    uint8                    diff_cu_qp_delta_depth;
    int8                     pps_cb_qp_offset;
    int8                     pps_cr_qp_offset;
    int8                     pps_beta_offset_div2;
    int8                     pps_tc_offset_div2;
    uint8                    log2_parallel_merge_level_minus2;
    uint8                    log2_max_transform_skip_block_size_minus2;
    uint8                    diff_cu_chroma_qp_offset_depth;
    uint8                    chroma_qp_offset_list_len_minus1;
    int8                     cb_qp_offset_list[MMLIB_DEC_H265_CHROMA_QP_OFFSET_LIST_SIZE];
    int8                     cr_qp_offset_list[MMLIB_DEC_H265_CHROMA_QP_OFFSET_LIST_SIZE];
    uint8                    log2_sao_offset_scale_luma;
    uint8                    log2_sao_offset_scale_chroma;
    uint8                    num_tile_columns_minus1;
    uint8                    num_tile_rows_minus1;
    uint16                   column_width_minus1[MMLIB_DEC_H265_TILE_COLS_LIST_SIZE];
    uint16                   row_height_minus1[MMLIB_DEC_H265_TILE_ROWS_LIST_SIZE];

    /* scaling lists */
    uint8                    scaling_list_4x4[MMLIB_DEC_H265_SCALING_LIST_4X4_NUM_LISTS][MMLIB_DEC_H265_SCALING_LIST_4X4_NUM_ELEMENTS];
    uint8                    scaling_list_8x8[MMLIB_DEC_H265_SCALING_LIST_8X8_NUM_LISTS][MMLIB_DEC_H265_SCALING_LIST_8X8_NUM_ELEMENTS];
    uint8                    scaling_list_16x16[MMLIB_DEC_H265_SCALING_LIST_16X16_NUM_LISTS][MMLIB_DEC_H265_SCALING_LIST_16X16_NUM_ELEMENTS];
    uint8                    scaling_list_32x32[MMLIB_DEC_H265_SCALING_LIST_32X32_NUM_LISTS][MMLIB_DEC_H265_SCALING_LIST_32X32_NUM_ELEMENTS];
    uint8                    scaling_list_dc_coef_16x16[MMLIB_DEC_H265_SCALING_LIST_16X16_NUM_LISTS];
    uint8                    scaling_list_dc_coef_32x32[MMLIB_DEC_H265_SCALING_LIST_32X32_NUM_LISTS];

    /* reference list related */
    uint8                    num_short_term_ref_pic_sets;
    uint8                    num_long_term_ref_pics_sps;
    uint8                    num_ref_idx_l0_default_active_minus1;
    uint8                    num_ref_idx_l1_default_active_minus1;
    uint8                    num_delta_pocs_of_ref_rps_idx;
    uint16                   num_bits_for_st_ref_pic_set_in_slice;
    uint32                   curr_pic_id;
    int32                    curr_poc;
    uint32                   ref_pic_id_list[MMLIB_DEC_H265_MAX_NUM_REF_PICS];
    int32                    ref_poc_list[MMLIB_DEC_H265_MAX_NUM_REF_PICS];
    uint32                   used_for_long_term_ref_flags;
    uint8                    ref_pic_set_st_curr_before[MMLIB_DEC_H265_MAX_RPS_SIZE];
    uint8                    ref_pic_set_st_curr_after[MMLIB_DEC_H265_MAX_RPS_SIZE];
    uint8                    ref_pic_set_lt_curr[MMLIB_DEC_H265_MAX_RPS_SIZE];
} mmlib_dec_h265;

#define MMLIB_DEC_VP9_MAX_SEGMENTS                8
#define MMLIB_DEC_VP9_MAX_SEGMENTATION_TREE_PROBS 7
#define MMLIB_DEC_VP9_MAX_SEGMENTATION_PRED_PROBS 3
#define MMLIB_DEC_VP9_SEG_LVL_MAX                 4
#define MMLIB_DEC_VP9_SEG_ABS_DELTA               1
#define MMLIB_DEC_VP9_MAX_LOOP_FILTER             63
#define MMLIB_DEC_VP9_LOOP_FILTER_ADJUSTMENTS     2
#define MMLIB_DEC_VP9_NUM_REF_FRAMES              8
#define MMLIB_DEC_VP9_TOTAL_REFS_PER_FRAME        3
#define MMLIB_DEC_VP9_MAX_REF_FRAMES              4

typedef enum _mmlib_dec_vp9_frame_type
{
    MMLIB_DEC_VP9_FRAME_TYPE_KEY     = 0x0,
    MMLIB_DEC_VP9_FRAME_TYPE_NON_KEY = 0x1
} mmlib_dec_vp9_frame_type;

/* VP9 segment level features. */
typedef enum _mmlib_dec_vp9_seg_level_features
{
    MMLIB_DEC_VP9_SEG_LEVEL_ALT_QUANT = 0x0, /**< Use alternate Quantizer. */
    MMLIB_DEC_VP9_SEG_LEVEL_ALT_LF    = 0x1, /**< Use alternate loop filter value. */
    MMLIB_DEC_VP9_SEG_LEVEL_REF_FRAME = 0x2, /**< Optional Segment reference frame. */
    MMLIB_DEC_VP9_SEG_LEVEL_SKIP      = 0x3  /**< Optional Segment (0,0) + skip mode. */
} mmlib_dec_vp9_seg_level_features;

typedef struct _mmlib_dec_vp9_picture_info_flags
{
    uint32 error_resilient_mode         : 1;
    uint32 intra_only                   : 1;
    uint32 allow_high_precision_mv      : 1;
    uint32 refresh_frame_context        : 1;
    uint32 frame_parallel_decoding_mode : 1;
    uint32 show_frame                   : 1;
    uint32 use_prev_frame_mvs           : 1;
    uint32 use_uncompressed_header      : 1;
    uint32 extra_plane                  : 1;
} mmlib_dec_vp9_picture_info_flags;

typedef struct _mmlib_dec_vp9_loop_filter_flags
{
    uint32 mode_ref_delta_enabled : 1;
    uint32 mode_ref_delta_update  : 1;
} mmlib_dec_vp9_loop_filter_flags;

typedef struct _mmlib_dec_vp9_loop_filter
{
    mmlib_dec_vp9_loop_filter_flags loop_filter_flags;
    uint8                           loop_filter_level;
    uint8                           loop_filter_sharpness;
    int8                            loop_filter_ref_deltas[MMLIB_DEC_VP9_MAX_REF_FRAMES];
    int8                            loop_filter_mode_deltas[MMLIB_DEC_VP9_LOOP_FILTER_ADJUSTMENTS];
} mmlib_dec_vp9_loop_filter;

typedef struct _mmlib_dec_vp9_segmentation_flags
{
    uint32 segmentation_enabled         : 1;
    uint32 segmentation_update_map      : 1;
    uint32 segmentation_temporal_update : 1;
    uint32 segmentation_update_data     : 1;
    uint32 segmentation_abs_delta       : 1;
} mmlib_dec_vp9_segmentation_flags;

typedef struct _mmlib_dec_vp9_segmentation
{
    mmlib_dec_vp9_segmentation_flags flags;
    uint8                            feature_mask[MMLIB_DEC_VP9_MAX_SEGMENTS];
    int16                            feature_data[MMLIB_DEC_VP9_MAX_SEGMENTS][MMLIB_DEC_VP9_SEG_LVL_MAX];
    uint8                            tree_probs[MMLIB_DEC_VP9_MAX_SEGMENTATION_TREE_PROBS];
    uint8                            pred_probs[MMLIB_DEC_VP9_MAX_SEGMENTATION_PRED_PROBS];
} mmlib_dec_vp9_segmentation;

typedef struct _mmlib_dec_vp9_color_config_flags
{
    uint32 subsampling_x : 1;
    uint32 subsampling_y : 1;
} mmlib_dec_vp9_color_config_flags;

typedef struct _mmlib_dec_vp9
{
    mmlib_dec_vp9_picture_info_flags pic_flags;
    mmlib_dec_vp9_color_config_flags color_config_flags;
    uint8                            profile;
    uint32                           width;
    uint32                           height;
    uint8                            frame_context_idx;
    uint8                            reset_frame_context;
    uint32                           cur_id;                                                    /**< Current image ID */
    uint8                            bit_depth_luma_minus8;
    uint8                            bit_depth_chroma_minus8;
    uint8                            frame_type;
    uint8                            interp_filter;                                             /**< Interpolation filter */
    uint8                            base_q_idx;
    int8                             y_dc_delta_q;
    int8                             uv_ac_delta_q;
    int8                             uv_dc_delta_q;
    uint8                            log2_tile_cols;
    uint8                            log2_tile_rows;
    uint32                           uncompressed_header_offset;
    uint32                           compressed_header_size;
    uint32                           uncompressed_header_size;
    uint32                           ref_frames[MMLIB_DEC_VP9_TOTAL_REFS_PER_FRAME];            /**< Reference images */
    uint32                           ref_frame_id_list[MMLIB_DEC_VP9_NUM_REF_FRAMES];           /**< Reference frame ID list */
    uint32                           ref_frame_coded_width_list[MMLIB_DEC_VP9_NUM_REF_FRAMES];
    uint32                           ref_frame_coded_height_list[MMLIB_DEC_VP9_NUM_REF_FRAMES];
    uint32                           ref_frame_sign_bias[MMLIB_DEC_VP9_MAX_REF_FRAMES];
    mmlib_dec_vp9_loop_filter        loop_filter;
    mmlib_dec_vp9_segmentation       segmentation;
} mmlib_dec_vp9;

#define MMLIB_DEC_AV1_MAX_LOOP_FILTER_STRENGTHS 4
#define MMLIB_DEC_AV1_TOTAL_REFS_PER_FRAME      7
#define MMLIB_DEC_AV1_LOOP_FILTER_ADJUSTMENTS   2
#define MMLIB_DEC_AV1_MAX_NUM_PLANES            3
#define MMLIB_DEC_AV1_MAX_SEGMENTS              8
#define MMLIB_DEC_AV1_SEG_LVL_MAX               8
#define MMLIB_DEC_AV1_MAX_CDEF_FILTER_STRENGTHS 8
#define MMLIB_DEC_AV1_NUM_REF_FRAMES            8
#define MMLIB_DEC_AV1_GLOBAL_MOTION_PARAMS      6
#define MMLIB_DEC_AV1_MAX_NUM_Y_POINTS          14
#define MMLIB_DEC_AV1_MAX_NUM_CB_POINTS         10
#define MMLIB_DEC_AV1_MAX_NUM_CR_POINTS         10
#define MMLIB_DEC_AV1_MAX_NUM_POS_LUMA          24
#define MMLIB_DEC_AV1_MAX_NUM_POS_CHROMA        25
#define MMLIB_DEC_AV1_MAX_TILE_COLS             64
#define MMLIB_DEC_AV1_MAX_TILE_ROWS             64
#define MMLIB_DEC_AV1_MAX_NUM_TILES             256

typedef enum _mmlib_dec_av1_frame_type
{
    MMLIB_DEC_AV1_FRAME_TYPE_KEY        = 0x0,
    MMLIB_DEC_AV1_FRAME_TYPE_INTER      = 0x1,
    MMLIB_DEC_AV1_FRAME_TYPE_INTRA_ONLY = 0x2,
    MMLIB_DEC_AV1_FRAME_TYPE_SWITCHABLE = 0x3,
} mmlib_dec_av1_frame_type;

typedef struct _mmlib_dec_av1_loop_filter_flags
{
    uint32 mode_ref_delta_enabled : 1;
    uint32 mode_ref_delta_update  : 1;
    uint32 delta_lf_multi         : 1;
    uint32 delta_lf_present       : 1;
} mmlib_dec_av1_loop_filter_flags;

typedef struct _mmlib_dec_av1_loop_filter
{
    mmlib_dec_av1_loop_filter_flags loop_filter_flags;
    uint8                           loop_filter_level[MMLIB_DEC_AV1_MAX_LOOP_FILTER_STRENGTHS];
    uint8                           loop_filter_sharpness;
    int8                            loop_filter_ref_deltas[MMLIB_DEC_AV1_NUM_REF_FRAMES];
    int8                            loop_filter_mode_deltas[MMLIB_DEC_AV1_LOOP_FILTER_ADJUSTMENTS];
    uint8                           delta_lf_res;
} mmlib_dec_av1_loop_filter;

typedef struct _mmlib_dec_av1_loop_restoration
{
    uint8  frame_restoration_type[MMLIB_DEC_AV1_MAX_NUM_PLANES];
    uint16 log2_restoration_size_minus5[MMLIB_DEC_AV1_MAX_NUM_PLANES];
} mmlib_dec_av1_loop_restoration;

typedef struct _mmlib_dec_av1_quantization_flags
{
    uint32 delta_q_present : 1;
} mmlib_dec_av1_quantization_flags;

typedef struct _mmlib_dec_av1_quantization
{
    mmlib_dec_av1_quantization_flags flags;
    uint8                            delta_q_res;
    uint8                            base_q_idx;
    int8                             delta_q_y_dc;
    int8                             delta_q_u_dc;
    int8                             delta_q_u_ac;
    int8                             delta_q_v_dc;
    int8                             delta_q_v_ac;
    uint8                            qm_y;
    uint8                            qm_u;
    uint8                            qm_v;
} mmlib_dec_av1_quantization;

typedef struct _mmlib_dec_av1_segmentation_flags
{
    uint32 segmentation_enabled         : 1;
    uint32 segmentation_update_map      : 1;
    uint32 segmentation_temporal_update : 1;
    uint32 segmentation_update_data     : 1;
} mmlib_dec_av1_segmentation_flags;

typedef struct _mmlib_dec_av1_segmentation
{
    mmlib_dec_av1_segmentation_flags flags;
    uint8                            feature_mask[MMLIB_DEC_AV1_MAX_SEGMENTS];
    int16                            feature_data[MMLIB_DEC_AV1_MAX_SEGMENTS][MMLIB_DEC_AV1_SEG_LVL_MAX];
} mmlib_dec_av1_segmentation;

typedef struct _mmlib_dec_av1_cdef
{
    uint8 cdef_damping_minus3;
    uint8 cdef_bits;
    uint8 cdef_y_pri_strength[MMLIB_DEC_AV1_MAX_CDEF_FILTER_STRENGTHS];
    uint8 cdef_y_sec_strength[MMLIB_DEC_AV1_MAX_CDEF_FILTER_STRENGTHS];
    uint8 cdef_uv_pri_strength[MMLIB_DEC_AV1_MAX_CDEF_FILTER_STRENGTHS];
    uint8 cdef_uv_sec_strength[MMLIB_DEC_AV1_MAX_CDEF_FILTER_STRENGTHS];
} mmlib_dec_av1_cdef;

typedef struct _mmlib_dec_av1_film_grain_flags
{
    uint32 apply_grain              : 1;
    uint32 chroma_scaling_from_luma : 1;
    uint32 overlap_flag             : 1;
    uint32 clip_to_restricted_range : 1;
} mmlib_dec_av1_film_grain_flags;

typedef struct _mmlib_dec_av1_film_grain
{
    mmlib_dec_av1_film_grain_flags flags;
    uint8                          grain_scaling_minus8;
    uint8                          ar_coeff_lag;
    uint8                          ar_coeff_shift_minus6;
    uint8                          grain_scale_shift;
    uint16                         grain_seed;
    uint8                          num_y_points;
    uint8                          point_y_value[MMLIB_DEC_AV1_MAX_NUM_Y_POINTS];
    uint8                          point_y_scaling[MMLIB_DEC_AV1_MAX_NUM_Y_POINTS];
    uint8                          num_cb_points;
    uint8                          point_cb_value[MMLIB_DEC_AV1_MAX_NUM_CB_POINTS];
    uint8                          point_cb_scaling[MMLIB_DEC_AV1_MAX_NUM_CB_POINTS];
    uint8                          num_cr_points;
    uint8                          point_cr_value[MMLIB_DEC_AV1_MAX_NUM_CR_POINTS];
    uint8                          point_cr_scaling[MMLIB_DEC_AV1_MAX_NUM_CR_POINTS];
    int8                           ar_coeffs_y_plus128[MMLIB_DEC_AV1_MAX_NUM_POS_LUMA];
    int8                           ar_coeffs_cb_plus128[MMLIB_DEC_AV1_MAX_NUM_POS_CHROMA];
    int8                           ar_coeffs_cr_plus128[MMLIB_DEC_AV1_MAX_NUM_POS_CHROMA];
    uint8                          cb_mult;
    uint8                          cb_luma_mult;
    uint16                         cb_offset;
    uint8                          cr_mult;
    uint8                          cr_luma_mult;
    uint16                         cr_offset;
} mmlib_dec_av1_film_grain;

typedef struct _mmlib_dec_av1_tile_info
{
    uint8  tile_cols;
    uint8  tile_rows;
    uint16 context_update_tile_id;
    uint16 tile_col_start_sb[MMLIB_DEC_AV1_MAX_TILE_COLS + 1];
    uint16 tile_row_start_sb[MMLIB_DEC_AV1_MAX_TILE_ROWS + 1];
    uint16 width_in_sbs[MMLIB_DEC_AV1_MAX_TILE_COLS];
    uint16 height_in_sbs[MMLIB_DEC_AV1_MAX_TILE_ROWS];
    uint32 tile_offset[MMLIB_DEC_AV1_MAX_NUM_TILES];
    uint32 tile_size[MMLIB_DEC_AV1_MAX_NUM_TILES];
} mmlib_dec_av1_tile_info;

typedef struct _mmlib_dec_av1_picture_info_flags
{
    uint32 use_128x128_superblock       : 1;
    uint32 enable_filter_intra          : 1;
    uint32 enable_intra_edge_filter     : 1;
    uint32 enable_interintra_compound   : 1;
    uint32 enable_masked_compound       : 1;
    uint32 enable_dual_filter           : 1;
    uint32 enable_jnt_comp              : 1;
    uint32 enable_ref_frame_mvs         : 1;
    uint32 enable_cdef                  : 1;
    uint32 enable_restoration           : 1;
    uint32 film_grain_params_present    : 1;
    uint32 disable_cdf_update           : 1;
    uint32 use_superres                 : 1;
    uint32 allow_screen_content_tools   : 1;
    uint32 force_integer_mv             : 1;
    uint32 allow_intrabc                : 1;
    uint32 allow_high_precision_mv      : 1;
    uint32 is_motion_mode_switchable    : 1;
    uint32 use_ref_frame_mvs            : 1;
    uint32 disable_frame_end_update_cdf : 1;
    uint32 allow_warped_motion          : 1;
    uint32 reduced_tx_set               : 1;
    uint32 reference_select             : 1;
    uint32 skip_mode_present            : 1;
    uint32 show_frame                   : 1;
    uint32 showable_frame               : 1;
    uint32 ref_frame_update             : 1;
} mmlib_dec_av1_picture_info_flags;

typedef struct _mmlib_dec_av1_color_config_flags
{
    uint32 mono_chrome   : 1;
    uint32 subsampling_x : 1;
    uint32 subsampling_y : 1;
} mmlib_dec_av1_color_config_flags;

typedef struct _mmlib_dec_av1_ref_frame
{
    uint32 width;
    uint32 height;
    uint32 ref_id;
    uint8  ref_frame_sign_bias;
} mmlib_dec_av1_ref_frame;

typedef struct _mmlib_dec_av1_global_motion
{
    uint8 gm_type[MMLIB_DEC_AV1_NUM_REF_FRAMES];
    int32 gm_params[MMLIB_DEC_AV1_NUM_REF_FRAMES][MMLIB_DEC_AV1_GLOBAL_MOTION_PARAMS];
} mmlib_dec_av1_global_motion;

typedef struct _mmlib_dec_av1
{
    uint32                           width;                                           /**< Width of the image */
    uint32                           height;                                          /**< Height of the image */
    uint32                           max_width;                                       /**< Max width of the image */
    uint32                           max_height;                                      /**< Max height of the image */

    uint32                           cur_id;                                          /**< Current image ID */
    uint8                            superres_denom;                                  /**< Superres denominator */
    uint8                            bit_depth;                                       /**< Bit depth */
    uint8                            seq_profile;                                     /**< Sequence profile */

    uint8                            tx_mode;                                         /**< Transform mode */
    uint8                            frame_type;

    uint8                            primary_ref_frame;                               /**< Primary reference frame */
    uint8                            order_hints;                                     /**< Order hints */
    uint8                            order_hint_bits;                                 /**< Order hint bits */

    mmlib_dec_av1_ref_frame          ref_frames[MMLIB_DEC_AV1_TOTAL_REFS_PER_FRAME];  /**< Reference images */
    uint32                           ref_frame_id_list[MMLIB_DEC_AV1_NUM_REF_FRAMES]; /**< Reference frame ID list */

    uint8                            interp_filter;                                   /**< Interpolation filter */

    mmlib_dec_av1_loop_filter        loop_filter;
    mmlib_dec_av1_loop_restoration   loop_restoration;
    mmlib_dec_av1_quantization       quantization;
    mmlib_dec_av1_segmentation       segmentation;
    mmlib_dec_av1_cdef               cdef;
    mmlib_dec_av1_film_grain         film_grain;
    mmlib_dec_av1_tile_info          tile_info;
    mmlib_dec_av1_picture_info_flags pic_flags;
    mmlib_dec_av1_color_config_flags color_config_flags;
    mmlib_dec_av1_global_motion      global_motion;
} mmlib_dec_av1;

/** @enum mmlib_mjpeg_picture_field_type
 *  @brief This enum gives details of MJPEG frame type like it is Frame or Field. In Field type, it is bottom or Top.
 */
typedef enum _mmlib_mjpeg_picture_field_type
{
    MMLIB_MJPEG_PICTURE_FIELD_TYPE_TOP_FIELD     = 0x1, /**< Frame is interlaced and it is Even type */
    MMLIB_MJPEG_PICTURE_FIELD_TYPE_BOTTOM_FIELD  = 0x2, /**< Frame is interlaced and it is Odd type */
    MMLIB_MJPEG_PICTURE_FIELD_TYPE_FRAME_PICTURE = 0x3, /**< Frame is progressive */
    MMLIB_MJPEG_PICTURE_FIELD_TYPE_PICTURE_MAX
} mmlib_mjpeg_picture_field_type;

typedef enum _mmlib_jpeg_tier_type
{
    MMLIB_JPEG_TIER_TYPE_STANDARD_JPEG_STREAM = 0,     ///< Standard JPEG stream/Tier 1
    MMLIB_JPEG_TIER_TYPE_DXVA_TIER2           = 1      ///< Tier 2
} mmlib_jpeg_tier_type;

typedef struct _mmlib_dec_jpeg_flags
{
    uint32 lossless : 1;       ///< Indicates if the JPEG stream is in lossless mode
    uint32 reserved : 31;          ///< Reserved bits for future use
} mmlib_dec_jpeg_flags;

/** @struct mmlib_dec_mjpeg
 *  @brief MJPEG Decoder specific parameter structure
 */
typedef struct _mmlib_dec_mjpeg
{
    mmlib_mjpeg_picture_field_type picture_field_type;
    mmlib_video_subsample          chroma_subsample;   ///< Chroma subsampling format of the MJPEG image
    mmlib_jpeg_tier_type           tier_type;          ///< Tier type of the MJPEG stream, standard JPEG stream or DXVA tier 2
    mmlib_dec_jpeg_flags           flags;              ///< Flags indicating various properties of the JPEG stream

    uint32                width;              ///< Width of the image
    uint32                height;             ///< Height of the image
    uint32                mcu_width;          ///< Width of the Minimum Coded Unit (MCU)
    uint32                mcu_height;         ///< Height of the Minimum Coded Unit (MCU)

    uint32                num_components;     ///< Number of color components in the JPEG image
    uint16                component_id[4];    ///< Component ID for each color component, max 4 components
    uint16                h_sampling_factor[4]; ///< Horizontal sampling factor for each component, max 4 components
    uint16                v_sampling_factor[4]; ///< Vertical sampling factor for each component, max 4 components
    uint16                quant_table_index[4]; ///< Quantization table index for each component, max 4 components
} mmlib_dec_mjpeg;

/** @struct mmlib_dec_dnx
 *  @brief DNX Decoder specific parameter structure
 */
typedef struct _mmlib_dec_dnx
{
    uint32 compression_id; /**< Compression ID defined in SMPTE ST 2019-1 */
} mmlib_dec_dnx;

/** @struct mmlib_dec_cmd_param
 *  @brief Video Decoder command parameter structure
 */
typedef struct _mmlib_dec_cmd_param
{
    mmlib_extent_2d   decode_extent;                              /**< Decode resolution */
    mmlib_extent_2d   display_extent;                             /**< Display resolution */
    mmlib_decode_type codec;                                      /**< Video codec */
    uint32            bsd_size;                                   /**< Bitstream data size */
    union
    {
        mmlib_dec_h264  h264;
        mmlib_dec_h265  h265;
        mmlib_dec_vp9   vp9;
        mmlib_dec_av1   av1;
        mmlib_dec_mjpeg mjpeg;
        mmlib_dec_dnx   dnx;
    } video_codec_info;
    union
    {
        struct
        {
            uint32 low_latency  : 1;                              /**< Low Latency mode. 1: enabled, 0: disabled */
            uint32 internal_ref : 1;                              /**< Internal Reference mode. 1: enabled, 0: disabled, using decode target as reference */
            uint32 reserved     : 31;                             /**< Reserved for future features */
        };
        uint32 all;
    } decode_config;                                              /**< Config structure for decode features */
    uint32 status_report_num;                                     /**< Decode status report number */
    union
    {
        struct
        {
            uint32 dynamic_dpb_tier1 : 1;                         /**< Decode Tier 1 Support - Single Texture Array */
            uint32 dynamic_dpb_tier2 : 1;                         /**< Decode Tier 2 Support - Array of Texture Arrays */
            uint32 dynamic_dpb_tier3 : 1;                         /**< Decode Tier 3 Support - Dbp uses same buffer dbw */
            uint32 reserved          : 29;                        /**< Reserved for future features. */
        };
        uint32 u32_all;
    } dpb_config;
    uint32 dpb_array_size;
} mmlib_dec_cmd_param;

/** @struct mmlib_dec_profile
 *  @brief Video Decoder structure to capture the decoder profile information
 */
typedef struct _mmlib_dec_profile
{
    mmlib_decode_type  codec;                                /**< Video codec */
    mmlib_extent_2d    max_extent;                           /**< Max decode resolution */
    bool               sub_sample[MMLIB_YUV_NUM_SUB_SAMPLE]; /**< Subsampling support for decode */
    uint32             max_bit_depth;                        /**< Max Bit depth */
    union
    {
        struct
        {
            /* TBD */                                        /**< Feature support specific to codec */
            uint32 supportFieldCoding   : 1;                 /**< Support field coding (interlace) */
            uint32 dummy                : 31;                /**< Place holder to avoid errors */
        };
        uint32 all;
    } flags;
} mmlib_dec_profile;

/** @struct mmlib_dec_capability
 *  @brief Video Decoder structure to capture the decoder capability information
 */
typedef struct _mmlib_dec_capability
{
    uint8              num_profile; /**< Number of decode profile */
    mmlib_dec_profile* profile;     /**< Array of decode profiles */
    union
    {
        struct
        {
            /* <TBD> */             /**< Generic Feature support */
            uint32 dummy;           /**< Place holder to avoid errors */
        };
        uint32 all;
    } flags;
} mmlib_dec_capability;


/*
 * Decoder Engine Specific Interface functions of MMLIB.
 */

/** @brief MMLIB interface function to query decode capability.
 *
 * @param[in]       engine_context_obj  MMLib decoder object handle
 * @param[in,out]   cap                 Pointer to decoder capability structure
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_query_capability)(
    mmlib_handle           engine_context_obj,
    mmlib_dec_capability** cap);

/** @brief MMLIB interface function to create the decoder object.
 *
 * @param[in]       engine_context_obj  MMLib decoder object handle
 * @param[in]       param               Decoder create parameter structure
 * @param[out]      decoder             Pointer to created decoder session object
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_create_decoder)(
    mmlib_handle                  engine_context_obj,
    const mmlib_dec_session_param param,
    mmlib_handle*                 decoder);

/** @brief MMLIB interface function to destroy a decoder object.
 *
 * @param[in]       decoder             Video decoder session object to be destroyed
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_destroy_decoder)(
    mmlib_handle  decoder);

/** @brief MMLIB interface function to get decoder size
 *
 * @param[in]       decoder             MMLib decoder object handle
 * @param[out]      size                Pointer to where the decoder size is returned
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_get_decoder_size)(
    mmlib_handle decoder,
    uint32*      size);

/** @brief MMLIB interface function to calculate the decoder buffer size
 *
 * @param[in]       engine_context_obj  MMLib decoder object handle
 * @param[in]       param               Video decoder session structure
 * @param[in,out]   req                 Pointer to requirements of the memory required
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_get_decoder_buffer_requirement)(
    mmlib_handle                   engine_context_obj,
    const mmlib_dec_session_param  param,
    mmlib_dec_buffer_requirements* req);

/** @brief MMLIB interface function to calculate the size of the decoder create command
 *
 * @param[in]       decoder             Pointer to video decoder object
 * @param[in,out]   size                Pointer to where the buffer size is returned
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_get_create_cmd_size)(
    mmlib_handle    decoder,
    mmlib_cmd_size* size);

/** @brief MMLIB interface function to calculate the size of the decoder command
 *
 * @param[in]       decoder             Pointer to video decoder object
 * @param[in]       param               Decode command parameters
 * @param[in,out]   size                Pointer to where the buffer size is returned
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_get_decode_cmd_size)(
    mmlib_handle              decoder,
    const mmlib_dec_cmd_param param,
    mmlib_cmd_size*           size);

/** @brief MMLIB interface function to return the reference picture buffer requirements
 *
 * @param[in]       engine_context_obj  MMLib decoder object handle
 * @param[in]       param               Decode session parameters
 * @param[out]      req                 Pointer to caller-owned reference image requirements
 * @return          mmlib_status        indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_get_ref_requirement)(
    mmlib_handle                   engine_context_obj,
    const mmlib_dec_session_param  param,
    mmlib_dec_image_requirements*  req);

/** @brief MMLIB interface function to return the decode target buffer requirements
 *
 * @param[in]       engine_context_obj  MMLib decoder object handle
 * @param[in]       param               Decode session parameters
 * @param[out]      req                 Pointer to caller-owned target image requirements
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_get_target_requirement)(
    mmlib_handle                   engine_context_obj,
    const mmlib_dec_session_param  param,
    mmlib_dec_image_requirements*  req);

/** @brief MMLIB interface function used to initialize session buffer
 *
 * @param[in]       decoder             Pointer to video decoder object
 * @param[in,out]   cpu_ptr             CPU mapped address of the session buffer
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_init_session_buffer)(
    mmlib_handle decoder,
    void*        cpu_ptr);

/** @brief MMLIB interface function used to record the create command
 *
 * @param[in]       decoder             Pointer to video decoder object
 * @param[in,out]   buffer              Pointer to buffers used for the command
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_build_create_cmd)(
    mmlib_handle          decoder,
    mmlib_dec_cmd_buffer* buffer);

/** @brief MMLIB interface function used to record the decode command
 *
 * @param[in]       decoder             Pointer to video decoder object
 * @param[in]       param               Decode command parameters
 * @param[in,out]   buffer              Pointer to buffers used for the command
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_build_decode_cmd)(
    mmlib_handle              decoder,
    const mmlib_dec_cmd_param param,
    mmlib_dec_cmd_buffer*     buffer);

/** @struct mmlib_dec_stat_info
 *  @brief Layout of the decode statistics record the engine writes into an EndQuery decode statistics slot
 */
typedef struct _mmlib_dec_stat_info
{
    uint32 slot_size;   /**< Bytes of one query slot. 0: the engine's EndQuery decode statistics path is not available
                             (e.g. its firmware has no such command); clients then leave the decode status off */
} mmlib_dec_stat_info;

/** @enum mmlib_dec_status
 *  @brief Decode status of a frame (values of D3D12_VIDEO_DECODE_STATUS)
 */
typedef enum _mmlib_dec_status
{
    MMLIB_DEC_STATUS_OK                    = 0, /**< Decoded without errors */
    MMLIB_DEC_STATUS_CONTINUE              = 1, /**< Decoded, but the bitstream had errors: the output may show artifacts */
    MMLIB_DEC_STATUS_CONTINUE_SKIP_DISPLAY = 2, /**< The output is not usable and should not be displayed */
    MMLIB_DEC_STATUS_RESTART               = 3, /**< Decoding cannot continue without restarting from a key frame */
    MMLIB_DEC_STATUS_RATE_EXCEEDED         = 4  /**< The stream exceeded the decoder's rate */
} mmlib_dec_status;

/** @struct mmlib_dec_stat
 *  @brief Decode statistics of one frame, read from its query slot
 */
typedef struct _mmlib_dec_stat
{
    uint32           valid;             /**< 1: the slot holds the frame's record; the fields below are valid */
    mmlib_dec_status status;            /**< Decode status */
    uint32           engine_status;     /**< The firmware's own status code, for diagnostics (0: no error) */
    uint64           num_mbs_affected;  /**< Macroblocks affected by errors; 0 when the firmware does not report it */
} mmlib_dec_stat;

/** @brief MMLIB interface function to get the layout of the decode statistics in an EndQuery query slot.
 *         An engine whose EndQuery decode statistics path is not available reports slot_size 0 (and its
 *         pfn_read_stat returns MMLIB_STATUS_UNSUPPORTED); its EndQuery and ResolveQuery commands have size 0.
 *
 * @param[in]       engine_context_obj  MMLib decoder engine handle
 * @param[out]      info                Statistics layout
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_get_stat_info)(
    mmlib_handle         engine_context_obj,
    mmlib_dec_stat_info* info);

/** @brief MMLIB interface function to read the decode statistics of a frame from its EndQuery query slot.
 *         Called once the submission that carried the frame's EndQuery has completed: the record is final then.
 *         status_report_num, which the engine writes into the record, identifies the frame's record in the slot.
 *
 * @param[in]       engine_context_obj  MMLib decoder engine handle
 * @param[in]       slot                CPU address of the query slot
 * @param[in]       slot_size           Bytes readable at slot
 * @param[in]       status_report_num   status_report_num of the frame's decode (mmlib_dec_cmd_param)
 * @param[out]      stat                Statistics of the frame
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_dec_read_stat)(
    mmlib_handle    engine_context_obj,
    const void*     slot,
    uint32          slot_size,
    uint32          status_report_num,
    mmlib_dec_stat* stat);

/** @struct MmLibDecFuncTable
 *  @brief Function pointer table of all the functions exposed by the MMLIB Decoder engine
 */
typedef struct _mmlib_dec_func_table
{
    pfn_mmlib_dec_query_capability                  pfn_query_caps;
    pfn_mmlib_dec_create_decoder                    pfn_create_decoder;
    pfn_mmlib_dec_destroy_decoder                   pfn_destroy_decoder;
    pfn_mmlib_dec_get_decoder_size                  pfn_get_decoder_size;
    pfn_mmlib_dec_get_decoder_buffer_requirement    pfn_get_decoder_buffer_requirement;
    pfn_mmlib_dec_get_create_cmd_size               pfn_get_create_cmd_size;
    pfn_mmlib_dec_get_decode_cmd_size               pfn_get_decode_cmd_size;
    pfn_mmlib_dec_get_ref_requirement               pfn_get_ref_requirement;
    pfn_mmlib_dec_get_target_requirement            pfn_get_target_requirement;
    pfn_mmlib_dec_init_session_buffer               pfn_init_session_buffer;
    pfn_mmlib_dec_build_create_cmd                  pfn_build_create_cmd;
    pfn_mmlib_dec_build_decode_cmd                  pfn_build_decode_cmd;
    pfn_mmlib_get_cmd_size                          pfn_get_cmd_size;
    pfn_mmlib_build_preamble_cmd                    pfn_build_preamble_cmd;
    pfn_mmlib_build_postamble_cmd                   pfn_build_postamble_cmd;
    pfn_mmlib_build_predication_cmd                 pfn_build_predication_cmd;
    pfn_mmlib_build_end_query_cmd                   pfn_build_end_query_cmd;
    pfn_mmlib_build_resolve_query_cmd               pfn_build_resolve_query_cmd;
    pfn_mmlib_build_marker_cmd                      pfn_build_marker_cmd;
    pfn_mmlib_build_write_memory_cmd                pfn_build_write_memory_cmd;
    pfn_mmlib_dec_get_stat_info                     pfn_get_stat_info;      /**< Optional: null when the engine has no CPU-readable statistics */
    pfn_mmlib_dec_read_stat                         pfn_read_stat;          /**< Optional: null when the engine has no CPU-readable statistics */
} mmlib_dec_func_table;

#endif /* !_MMLIB_DECODE_H */
