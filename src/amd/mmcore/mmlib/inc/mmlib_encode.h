/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */
/* This is the interface defines for MMLIB encoder component that implements video encoder on any HW engine */

#ifndef _MMLIB_ENCODE_H
#define _MMLIB_ENCODE_H

#include "mmlib.h"

#define MMLIB_ENC_MAX_NUM_REFERENCE_PICTURES     16
#define MMLIB_ENC_MAX_NUM_RECONSTRUCTED_PICTURES (MMLIB_ENC_MAX_NUM_REFERENCE_PICTURES + 1 /* current picture */ + 9 /* extra reconstructed pictures */)
#define MMLIB_ENC_NUM_COLOUR_PRIMARIES           3
#define MMLIB_ENC_MAX_NUM_SLICES                 32

typedef enum _mmlib_encode_type
{
    MMLIB_ENCODE_TYPE_AVC   = 0x0,
    MMLIB_ENCODE_TYPE_HEVC  = 0x1,
    MMLIB_ENCODE_TYPE_AV1   = 0x2,
    MMLIB_ENCODE_TYPE_COUNT,
} mmlib_encode_type;

typedef enum _mmlib_enc_operation
{
    MMLIB_ENC_OPERATION_AVC  = 0x0,
    MMLIB_ENC_OPERATION_HEVC = 0x1,
    MMLIB_ENC_OPERATION_AV1  = 0x2
} mmlib_enc_operation;

typedef enum _mmlib_enc_usage
{
    MMLIB_ENC_USAGE_GENERAL_PURPOSE = 0x0,
    MMLIB_ENC_USAGE_LOW_LATENCY     = 0x1,
    MMLIB_ENC_USAGE_DISPLAY_REMOTE  = 0x2
} mmlib_enc_usage;

typedef enum _mmlib_enc_motion_estimation_precision
{
    MMLIB_ENC_MOTION_ESTIMATION_PRECISION_FULL    = 0x0, /**< Full-pel */
    MMLIB_ENC_MOTION_ESTIMATION_PRECISION_HALF    = 0x1, /**< Half-pel */
    MMLIB_ENC_MOTION_ESTIMATION_PRECISION_QUARTER = 0x2, /**< Quarter-pel */
} mmlib_enc_motion_estimation_precision;

typedef enum _mmlib_enc_feedback_status
{
    MMLIB_ENC_FEEDBACK_STATUS_OK               = 0x0,
    MMLIB_ENC_FEEDBACK_STATUS_NOT_ENCODED      = 0x1,
    MMLIB_ENC_FEEDBACK_STATUS_BITSTREAM_TRUNCATED = 0x5
} mmlib_enc_feedback_status;

typedef enum _mmlib_enc_picture_format
{
    MMLIB_ENC_PICTURE_FORMAT_NV12          = 0x1,
    MMLIB_ENC_PICTURE_FORMAT_B8G8R8A8      = 0x2,
    MMLIB_ENC_PICTURE_FORMAT_B10G10R10A2   = 0x4,
    MMLIB_ENC_PICTURE_FORMAT_R16G16B16A16F = 0x8,
    MMLIB_ENC_PICTURE_FORMAT_P010          = 0x10,
    MMLIB_ENC_PICTURE_FORMAT_AYUV          = 0x20,
    MMLIB_ENC_PICTURE_FORMAT_Y410          = 0x40,
    MMLIB_ENC_PICTURE_FORMAT_R8G8B8A8      = 0x80,
    MMLIB_ENC_PICTURE_FORMAT_R10G10B10A2   = 0x100
} mmlib_enc_picture_format;

typedef enum _mmlib_enc_chroma_location
{
    MMLIB_ENC_CHROMA_LOCATION_INTERSTITIAL = 0x0,
    MMLIB_ENC_CHROMA_LOCATION_CO_SITE      = 0x1
} mmlib_enc_chroma_location;

typedef enum _mmlib_enc_color_integer_range
{
    MMLIB_ENC_COLOR_INTEGER_RANGE_FULL   = 0x0,
    MMLIB_ENC_COLOR_INTEGER_RANGE_STUDIO = 0x1
} mmlib_enc_color_integer_range;

typedef enum _mmlib_enc_color_format_conversion
{
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_NONE                       = 0x0000,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G22BT709_TO_G22BT709       = 0x0001,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G10BT709_TO_G22BT709       = 0x0002,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G10SCRGB_TO_G22BT709       = 0x0004,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G10BT2020_TO_G22BT709      = 0x0008,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G2084BT2020_TO_G22BT709    = 0x0010,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G22BT709_TO_G2084BT2020    = 0x0020,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G10BT709_TO_G2084BT2020    = 0x0040,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G10SCRGB_TO_G2084BT2020    = 0x0080,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G10BT2020_TO_G2084BT2020   = 0x0100,
    MMLIB_ENC_COLOR_FORMAT_CONVERSION_G2084BT2020_TO_G2084BT2020 = 0x0200
} mmlib_enc_color_format_conversion;

typedef enum _mmlib_enc_rate_control_method
{
    MMLIB_ENC_RATE_CONTROL_METHOD_NONE                    = 0x1,
    MMLIB_ENC_RATE_CONTROL_METHOD_LATENCY_CONSTRAINED_VBR = 0x2,
    MMLIB_ENC_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR    = 0x4,
    MMLIB_ENC_RATE_CONTROL_METHOD_CBR                     = 0x8,
    MMLIB_ENC_RATE_CONTROL_METHOD_QUALITY_VBR             = 0x10
} mmlib_enc_rate_control_method;

typedef enum _mmlib_enc_vbaq_mode
{
    MMLIB_ENC_VBAQ_MODE_NONE     = 0x1,
    MMLIB_ENC_VBAQ_MODE_AUTO     = 0x2,
    MMLIB_ENC_VBAQ_MODE_CQM      = 0x4,
    MMLIB_ENC_VBAQ_MODE_VOV      = 0x8,
    MMLIB_ENC_VBAQ_MODE_GRADIENT = 0x10,
    MMLIB_ENC_VBAQ_MODE_FRAME_ADAPTIVE = 0x20
} mmlib_enc_vbaq_mode;

typedef enum _mmlib_enc_qp_map_type
{
    MMLIB_ENC_QP_MAP_TYPE_NONE     = 0x0,
    MMLIB_ENC_QP_MAP_TYPE_DELTA    = 0x1,
    MMLIB_ENC_QP_MAP_TYPE_ABSOLUTE = 0x2,
    MMLIB_ENC_QP_MAP_TYPE_ROI      = 0x4,
    MMLIB_ENC_QP_MAP_TYPE_PA       = 0x8,
    MMLIB_ENC_QP_MAP_TYPE_FLOAT_PA = 0x10
} mmlib_enc_qp_map_type;

typedef enum _mmlib_enc_avc_slice_control_mode
{
    MMLIB_ENC_AVC_SLICE_CONTROL_MODE_FIXED_MB       = 0x1,
    MMLIB_ENC_AVC_SLICE_CONTROL_MODE_VARIABLE_MB    = 0x2
} mmlib_enc_avc_slice_control_mode;

typedef enum _mmlib_enc_hevc_slice_control_mode
{
    MMLIB_ENC_HEVC_SLICE_CONTROL_MODE_FIXED_CTB     = 0x1,
    MMLIB_ENC_HEVC_SLICE_CONTROL_MODE_VARIABLE_CTB  = 0x2
} mmlib_enc_hevc_slice_control_mode;

typedef struct _mmlib_enc_hevc_slice_segment_info
{
    uint32 num_ctbs_per_segment;                          /**< Number of CTBs per segment */
    bool   is_independent;                                /**< Dependent slice segment flag */
} mmlib_enc_hevc_slice_segment_info;

typedef enum _mmlib_enc_qp_map_format
{
    MMLIB_ENC_QP_MAP_FORMAT_32BIT_PER_BLOCK        = 0x0, /**< 32Bit per MB/CTB/SB for Int or Float */
    MMLIB_ENC_QP_MAP_FORMAT_16BIT_PER_BLOCK        = 0x1, /**< 16Bit per MB/CTB/SB for 7bit-shifted Fixed Point Number */
    MMLIB_ENC_QP_MAP_FORMAT_16BIT_PER_BLOCK_BUFFER = 0x2, /**< 16Bit per MB/CTB/SB for 7bit-shifted Fixed Point Number with Buffer (No pitch) */
} mmlib_enc_qp_map_format;

typedef enum _mmlib_enc_intra_refresh_mode
{
    MMLIB_ENC_INTRA_REFRESH_MODE_DISABLED      = 0x0,
    MMLIB_ENC_INTRA_REFRESH_MODE_BLOCK_ROWS    = 0x1,
    MMLIB_ENC_INTRA_REFRESH_MODE_BLOCK_COLUMNS = 0x2
} mmlib_enc_intra_refresh_mode;

typedef enum _mmlib_enc_speed_quality_preset
{
    MMLIB_ENC_SPEED_QUALITY_PRESET_SPEED        = 0x1,
    MMLIB_ENC_SPEED_QUALITY_PRESET_BALANCED     = 0x2,
    MMLIB_ENC_SPEED_QUALITY_PRESET_QUALITY      = 0x3,
    MMLIB_ENC_SPEED_QUALITY_PRESET_HIGH_QUALITY = 0x4,
    MMLIB_ENC_SPEED_QUALITY_PRESET_NOT_SET      = 0xff
} mmlib_enc_speed_quality_preset;

typedef enum _mmlib_enc_reset_qp_mode
{
    MMLIB_ENC_RESET_QP_MODE_NONE   = 0x0,
    MMLIB_ENC_RESET_QP_MODE_FORCED = 0x1
} mmlib_enc_reset_qp_mode;

typedef enum _mmlib_enc_encode_statistics_type
{
    MMLIB_ENC_ENCODE_STATISTICS_TYPE_NONE = 0x0,
    MMLIB_ENC_ENCODE_STATISTICS_TYPE_0    = 0x1,
    MMLIB_ENC_ENCODE_STATISTICS_TYPE_1    = 0x2,
    MMLIB_ENC_ENCODE_STATISTICS_TYPE_2    = 0x4,
} mmlib_enc_encode_statistics_type;

typedef enum _mmlib_enc_search_center_map_type
{
    MMLIB_ENC_SEARCH_CENTER_MAP_TYPE_NONE = 0x0,
    MMLIB_ENC_SEARCH_CENTER_MAP_TYPE_LSM  = 0x1,
    MMLIB_ENC_SEARCH_CENTER_MAP_TYPE_EMS  = 0x2,
} mmlib_enc_search_center_map_type;

typedef enum _mmlib_enc_additional_feedback_type
{
    MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_PERFORMANCE_PROFILING = 0x0,
    MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_RC_DEBUG              = 0x1,
    MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_CUSTOM                = 0x2,
    MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_D3D12_METADATA        = 0x3,  /**< D3D12 metadata feedback for AVC/HEVC */
    MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_D3D12_METADATA_AV1    = 0x4,  /**< D3D12 metadata feedback for AV1 */
} mmlib_enc_additional_feedback_type;

#define MMLIB_ENC_MAX_ADDITIONAL_FEEDBACK_COUNT 8

typedef struct _mmlib_enc_additional_feedback_info
{
    mmlib_enc_additional_feedback_type feedback_type;    /**< Type of additional feedback */
    uint32                             custom_type;      /**< Caller-defined custom feedback type (CUSTOM only) */
    uint32                             feedback_size;    /**< Size of feedback data (CUSTOM only) */
} mmlib_enc_additional_feedback_info;

typedef struct _mmlib_enc_additional_feedback
{
    uint32                             num_additional_feedbacks;  /**< Number of additional feedback entries */
    mmlib_enc_additional_feedback_info additional_feedback[MMLIB_ENC_MAX_ADDITIONAL_FEEDBACK_COUNT];
} mmlib_enc_additional_feedback;

typedef enum _mmlib_enc_subregion_layout_mode
{
    MMLIB_ENC_SUBREGION_LAYOUT_MODE_NONE = 0x0,
    MMLIB_ENC_SUBREGION_LAYOUT_MODE_FULL_FRAME = 0x1,
    MMLIB_ENC_SUBREGION_LAYOUT_MODE_BYTES_PER_SUBREGION = 0x2,
    MMLIB_ENC_SUBREGION_LAYOUT_MODE_SQUARE_UNITS_PER_SUBREGION_ROW_UNALIGNED = 0x4,
    MMLIB_ENC_SUBREGION_LAYOUT_MODE_UNIFORM_PARTITIONING_ROWS_PER_SUBREGION = 0x8,
    MMLIB_ENC_SUBREGION_LAYOUT_MODE_UNIFORM_PARTITIONING_SUBREGIONS_PER_FRAME = 0x10,
    MMLIB_ENC_SUBREGION_LAYOUT_MODE_UNIFORM_GRID_PARTITION = 0x20,
    MMLIB_ENC_SUBREGION_LAYOUT_MODE_CONFIGURABLE_GRID_PARTITION = 0x40,
    MMLIB_ENC_SUBREGION_LAYOUT_MODE_AUTO = 0x80
} mmlib_enc_subregion_layout_mode;

/* ************** AVC Defines ********************* */

#define MMLIB_ENC_AVC_MAX_CPB_CNT 32

typedef enum _mmlib_enc_avc_profile
{
    MMLIB_ENC_AVC_PROFILE_BASELINE = 0x1,
    MMLIB_ENC_AVC_PROFILE_MAIN     = 0x2,
    MMLIB_ENC_AVC_PROFILE_HIGH     = 0x4,
    MMLIB_ENC_AVC_PROFILE_HIGH_10  = 0x8,
    MMLIB_ENC_AVC_PROFILE_HIGH_444 = 0x10
} mmlib_enc_avc_profile;

typedef enum _mmlib_enc_avc_level
{
    MMLIB_ENC_AVC_LEVEL_1_0 = 10,
    MMLIB_ENC_AVC_LEVEL_1_1 = 11,
    MMLIB_ENC_AVC_LEVEL_1_2 = 12,
    MMLIB_ENC_AVC_LEVEL_1_3 = 13,
    MMLIB_ENC_AVC_LEVEL_1_B = 14,
    MMLIB_ENC_AVC_LEVEL_2_0 = 20,
    MMLIB_ENC_AVC_LEVEL_2_1 = 21,
    MMLIB_ENC_AVC_LEVEL_2_2 = 22,
    MMLIB_ENC_AVC_LEVEL_3_0 = 30,
    MMLIB_ENC_AVC_LEVEL_3_1 = 31,
    MMLIB_ENC_AVC_LEVEL_3_2 = 32,
    MMLIB_ENC_AVC_LEVEL_4_0 = 40,
    MMLIB_ENC_AVC_LEVEL_4_1 = 41,
    MMLIB_ENC_AVC_LEVEL_4_2 = 42,
    MMLIB_ENC_AVC_LEVEL_5_0 = 50,
    MMLIB_ENC_AVC_LEVEL_5_1 = 51,
    MMLIB_ENC_AVC_LEVEL_5_2 = 52,
    MMLIB_ENC_AVC_LEVEL_6_0 = 60
} mmlib_enc_avc_level;

typedef enum _mmlib_enc_avc_picture_type
{
    MMLIB_ENC_AVC_PICTURE_TYPE_IDR   = 0x0,
    MMLIB_ENC_AVC_PICTURE_TYPE_I     = 0x1,
    MMLIB_ENC_AVC_PICTURE_TYPE_P     = 0x2,
    MMLIB_ENC_AVC_PICTURE_TYPE_PSKIP = 0x3,
    MMLIB_ENC_AVC_PICTURE_TYPE_B     = 0x4
} mmlib_enc_avc_picture_type;

typedef enum _mmlib_enc_avc_weighted_bi_pred_mode
{
    MMLIB_ENC_AVC_WEIGHTED_BI_PRED_MODE_DEFAULT  = 0x0,
    MMLIB_ENC_AVC_WEIGHTED_BI_PRED_MODE_IMPLICIT = 0x1
} mmlib_enc_avc_weighted_bi_pred_mode;

typedef enum _mmlib_enc_avc_ref_pic_modification_operation
{
    MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_END                 = 0x0,
    MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_SHORT_TERM_SUBTRACT = 0x1,
    MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_SHORT_TERM_ADD      = 0x2,
    MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_LONG_TERM           = 0x3
} mmlib_enc_avc_ref_pic_modification_operation;

typedef enum _mmlib_enc_avc_ref_pic_marking_op
{
    MMLIB_ENC_AVC_REF_PIC_MARKING_OP_END                       = 0x0,
    MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_SHORT_TERM         = 0x1,
    MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_LONG_TERM          = 0x2,
    MMLIB_ENC_AVC_REF_PIC_MARKING_OP_MARK_LONG_TERM            = 0x3,
    MMLIB_ENC_AVC_REF_PIC_MARKING_OP_SET_MAX_LONG_TERM_INDEX   = 0x4,
    MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_ALL                = 0x5,
    MMLIB_ENC_AVC_REF_PIC_MARKING_OP_MARK_CURRENT_AS_LONG_TERM = 0x6
} mmlib_enc_avc_ref_pic_marking_op;

typedef enum _mmlib_enc_avc_header
{
    MMLIB_ENC_AVC_HEADER_AUD = 0x1,
    MMLIB_ENC_AVC_HEADER_SPS = 0x2,
    MMLIB_ENC_AVC_HEADER_PPS = 0x4
} mmlib_enc_avc_header;

typedef enum _mmlib_enc_avc_direct_mode
{
    MMLIB_ENC_AVC_DIRECT_MODE_SPATIAL  = 0x1,
    MMLIB_ENC_AVC_DIRECT_MODE_TEMPORAL = 0x2
} mmlib_enc_avc_direct_mode;


/* ************** HEVC Defines ********************* */

#define MMLIB_ENC_HEVC_MAX_CPB_CNT                     32
#define MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS              7
#define MMLIB_ENC_HEVC_MAX_NUM_DELTA_POCS              16
#define MMLIB_ENC_HEVC_MAX_NUM_SHORT_TERM_REF_PIC_SETS 65
#define MMLIB_ENC_HEVC_MAX_NUM_LONG_TERM_REF_PICS_SPS  33
#define MMLIB_ENC_HEVC_MAX_NUM_LTR_PICS                16

typedef enum _mmlib_enc_hevc_profile
{
    MMLIB_ENC_HEVC_PROFILE_MAIN         = 0x1,
    MMLIB_ENC_HEVC_PROFILE_MAIN_10      = 0x2,
    MMLIB_ENC_HEVC_PROFILE_MAIN_444     = 0x4,
    MMLIB_ENC_HEVC_PROFILE_MAIN_444_10  = 0x8
} mmlib_enc_hevc_profile;

typedef enum _mmlib_enc_hevc_tier
{
    MMLIB_ENC_HEVC_TIER_MAIN = 0x0,
    MMLIB_ENC_HEVC_TIER_HIGH = 0x1
} mmlib_enc_hevc_tier;

typedef enum _mmlib_enc_hevc_level
{
    MMLIB_ENC_HEVC_LEVEL_1   = 30,
    MMLIB_ENC_HEVC_LEVEL_2   = 60,
    MMLIB_ENC_HEVC_LEVEL_2_1 = 63,
    MMLIB_ENC_HEVC_LEVEL_3   = 90,
    MMLIB_ENC_HEVC_LEVEL_3_1 = 93,
    MMLIB_ENC_HEVC_LEVEL_4   = 120,
    MMLIB_ENC_HEVC_LEVEL_4_1 = 123,
    MMLIB_ENC_HEVC_LEVEL_5   = 150,
    MMLIB_ENC_HEVC_LEVEL_5_1 = 153,
    MMLIB_ENC_HEVC_LEVEL_5_2 = 156,
    MMLIB_ENC_HEVC_LEVEL_6   = 180,
    MMLIB_ENC_HEVC_LEVEL_6_1 = 183,
    MMLIB_ENC_HEVC_LEVEL_6_2 = 186
} mmlib_enc_hevc_level;

typedef enum _mmlib_enc_hevc_picture_type
{
    MMLIB_ENC_HEVC_PICTURE_TYPE_IDR   = 0x0,
    MMLIB_ENC_HEVC_PICTURE_TYPE_I     = 0x1,
    MMLIB_ENC_HEVC_PICTURE_TYPE_P     = 0x2,
    MMLIB_ENC_HEVC_PICTURE_TYPE_PSKIP = 0x3,
    MMLIB_ENC_HEVC_PICTURE_TYPE_B     = 0x4,
    MMLIB_ENC_HEVC_PICTURE_TYPE_BSKIP = 0x5
} mmlib_enc_hevc_picture_type;

typedef enum _mmlib_enc_hevc_nal_type
{
    MMLIB_ENC_HEVC_NAL_TYPE_TRAILING_N = 0,
    MMLIB_ENC_HEVC_NAL_TYPE_TRAILING_R = 1,
    MMLIB_ENC_HEVC_NAL_TYPE_TSA_N      = 2,
    MMLIB_ENC_HEVC_NAL_TYPE_TSA_R      = 3,
    MMLIB_ENC_HEVC_NAL_TYPE_IDR        = 20,
    MMLIB_ENC_HEVC_NAL_TYPE_CRA        = 21
} mmlib_enc_hevc_nal_type;

typedef enum _mmlib_enc_hevc_header
{
    MMLIB_ENC_HEVC_HEADER_AUD = 0x1,
    MMLIB_ENC_HEVC_HEADER_VPS = 0x2,
    MMLIB_ENC_HEVC_HEADER_SPS = 0x4,
    MMLIB_ENC_HEVC_HEADER_PPS = 0x8
} mmlib_enc_hevc_header;


/* ************** AV1 Defines ********************* */

#define MMLIB_ENC_AV1_NUM_REF_FRAMES         8
#define MMLIB_ENC_AV1_NUM_LOOP_FILTER_LEVELS 4
#define MMLIB_ENC_AV1_TOTAL_REFS_PER_FRAME   8
#define MMLIB_ENC_AV1_LOOP_FILTER_MODES      2
#define MMLIB_ENC_AV1_MAX_NUM_CDEF_FILTERS   8

typedef enum _mmlib_enc_av1_profile
{
    MMLIB_ENC_AV1_PROFILE_MAIN = 0x1,
    MMLIB_ENC_AV1_PROFILE_HIGH = 0x2
} mmlib_enc_av1_profile;

typedef enum _mmlib_enc_av1_tier
{
    MMLIB_ENC_AV1_TIER_MAIN = 0x1,
    MMLIB_ENC_AV1_TIER_HIGH = 0x2
} mmlib_enc_av1_tier;

typedef enum _mmlib_enc_av1_level
{
    MMLIB_ENC_AV1_LEVEL_2_0 = 0,
    MMLIB_ENC_AV1_LEVEL_2_1 = 1,
    MMLIB_ENC_AV1_LEVEL_2_2 = 2,
    MMLIB_ENC_AV1_LEVEL_2_3 = 3,
    MMLIB_ENC_AV1_LEVEL_3_0 = 4,
    MMLIB_ENC_AV1_LEVEL_3_1 = 5,
    MMLIB_ENC_AV1_LEVEL_3_2 = 6,
    MMLIB_ENC_AV1_LEVEL_3_3 = 7,
    MMLIB_ENC_AV1_LEVEL_4_0 = 8,
    MMLIB_ENC_AV1_LEVEL_4_1 = 9,
    MMLIB_ENC_AV1_LEVEL_4_2 = 10,
    MMLIB_ENC_AV1_LEVEL_4_3 = 11,
    MMLIB_ENC_AV1_LEVEL_5_0 = 12,
    MMLIB_ENC_AV1_LEVEL_5_1 = 13,
    MMLIB_ENC_AV1_LEVEL_5_2 = 14,
    MMLIB_ENC_AV1_LEVEL_5_3 = 15,
    MMLIB_ENC_AV1_LEVEL_6_0 = 16,
    MMLIB_ENC_AV1_LEVEL_6_1 = 17,
    MMLIB_ENC_AV1_LEVEL_6_2 = 18,
    MMLIB_ENC_AV1_LEVEL_6_3 = 19,
    MMLIB_ENC_AV1_LEVEL_7_0 = 20,
    MMLIB_ENC_AV1_LEVEL_7_1 = 21,
    MMLIB_ENC_AV1_LEVEL_7_2 = 22,
    MMLIB_ENC_AV1_LEVEL_7_3 = 23
} mmlib_enc_av1_level;

typedef enum _mmlib_enc_av1_frame_type
{
    MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME           = 0x0,
    MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME    = 0x1,
    MMLIB_ENC_AV1_FRAME_TYPE_INTER_FRAME         = 0x2,
    MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME        = 0x3,
    MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME = 0x4,
    MMLIB_ENC_AV1_FRAME_TYPE_SKIP_FRAME          = 0x5
} mmlib_enc_av1_frame_type;

typedef enum _mmlib_enc_av1_reference_frame
{
    MMLIB_ENC_AV1_REFERENCE_FRAME_LAST     = 0x0,
    MMLIB_ENC_AV1_REFERENCE_FRAME_LAST2    = 0x1,
    MMLIB_ENC_AV1_REFERENCE_FRAME_LAST3    = 0x2,
    MMLIB_ENC_AV1_REFERENCE_FRAME_GOLDEN   = 0x3,
    MMLIB_ENC_AV1_REFERENCE_FRAME_BWD_REF  = 0x4,
    MMLIB_ENC_AV1_REFERENCE_FRAME_ALT_REF  = 0x5,
    MMLIB_ENC_AV1_REFERENCE_FRAME_ALT_REF2 = 0x6,
    MMLIB_ENC_AV1_REFERENCE_FRAME_INVALID  = 0x7,
    MMLIB_ENC_AV1_REFERENCE_FRAME_MAX      = 0x7
} mmlib_enc_av1_reference_frame;

typedef enum _mmlib_enc_av1_interpolation_filter
{
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_EIGHT_TAP        = 0x0,
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_EIGHT_TAP_SMOOTH = 0x1,
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_EIGHT_TAP_SHARP  = 0x2,
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_BILINEAR         = 0x3,
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_SWITCHABLE       = 0x4
} mmlib_enc_av1_interpolation_filter;

typedef enum _mmlib_enc_av1_interpolation_filter_caps
{
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_CAPS_EIGHT_TAP        = 0x1,
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_CAPS_EIGHT_TAP_SMOOTH = 0x2,
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_CAPS_EIGHT_TAP_SHARP  = 0x4,
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_CAPS_BILINEAR         = 0x8,
    MMLIB_ENC_AV1_INTERPOLATION_FILTER_CAPS_SWITCHABLE       = 0x10
} mmlib_enc_av1_interpolation_filter_caps;

typedef enum _mmlib_enc_av1_tx_mode
{
    MMLIB_ENC_AV1_TX_MODE_ONLY4X4 = 0x1,
    MMLIB_ENC_AV1_TX_MODE_LARGEST = 0x2,
    MMLIB_ENC_AV1_TX_MODE_SELECT  = 0x4
} mmlib_enc_av1_tx_mode;

typedef enum _mmlib_enc_av1_reference_select
{
    MMLIB_ENC_AV1_REFERENCE_SELECT_SINGLE   = 0x0,
    MMLIB_ENC_AV1_REFERENCE_SELECT_COMPOUND = 0x1
} mmlib_enc_av1_reference_select;

typedef enum _mmlib_enc_av1_force_screen_content_tools
{
    MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_DISABLE = 0x0,
    MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_ENABLE  = 0x1,
    MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_SELECT  = 0x2
} mmlib_enc_av1_force_screen_content_tools;

typedef enum _mmlib_enc_av1_force_integer_mv
{
    MMLIB_ENC_AV1_FORCE_INTEGER_MV_DISABLE = 0x0,
    MMLIB_ENC_AV1_FORCE_INTEGER_MV_ENABLE  = 0x1,
    MMLIB_ENC_AV1_FORCE_INTEGER_MV_SELECT  = 0x2
} mmlib_enc_av1_force_integer_mv;

typedef enum _mmlib_enc_av1_header
{
    MMLIB_ENC_AV1_HEADER_SEQUENCE_HEADER = 0x1
} mmlib_enc_av1_header;

typedef enum _mmlib_enc_av1_tile_config_method
{
    MMLIB_ENC_AV1_TILE_CONFIG_METHOD_NUM_TILES     = 0x1,
    MMLIB_ENC_AV1_TILE_CONFIG_METHOD_COLS_AND_ROWS = 0x2
} mmlib_enc_av1_tile_config_method;


/* ******************* Common Function Parameter Defines ****************************** */

typedef struct _mmlib_enc_encode_context_param
{
    mmlib_enc_operation          operation;
    uint32                       picture_width;
    uint32                       picture_height;
    uint32                       picture_width_unaligned;
    uint32                       picture_height_unaligned;
    mmlib_video_subsample        chroma_subsampling;
    mmlib_bit_depth              bit_depth;
    uint32                       num_reference_pictures;
    bool                         enable_preencode;                   /**< Enable pre-encoding. */
    bool                         enable_two_pass_search_center_mode; /**< enable two-pass search center encode mode. */
    bool                         b_picture_enabled;                  /**< Flag indicates if BPicture is enabled. */
    bool                         pcm_enabled_flag;                   /**< HEVC PCM (pulse-code modulation) coding enabled. */
} mmlib_enc_encode_context_param;

typedef struct _mmlib_enc_query_encode_context_sizes_input
{
    mmlib_enc_encode_context_param encode_context_param;
} mmlib_enc_query_encode_context_sizes_input;

typedef struct _mmlib_enc_query_encode_context_sizes_output
{
    uint32 bitstream_buffer_size;             /**< the suggested bitstream buffer size */
    uint32 session_level_metadata_size;       /**< session level metadata size */
    uint32 session_level_encode_context_size; /**< session level encode context size, not valid in partition mode. */
    uint32 frame_level_metadata_size;         /**< not valid in partition mode. */
    uint32 reference_picture_buffer_size;     /**< In non-partition mode, the size of reference picture buffer. Only valid when requireOpaqueReferenceFormat is true in caps query.
                                               *   not valid in partition mode. */
} mmlib_enc_query_encode_context_sizes_output;

typedef struct _mmlib_enc_get_color_format_conversion_metadata_output
{
    const uint8* p_data;    /**< pointer to the metadata */
    uint32       data_size; /**< data size */
} mmlib_enc_get_color_format_conversion_metadata_output;

typedef struct _mmlib_enc_color_format_conversion_param
{
    mmlib_enc_color_format_conversion color_format_conversion_formats;
    mmlib_enc_picture_format          input_picture_format;
    mmlib_video_subsample             input_chroma_subsampling;
    mmlib_enc_chroma_location         input_chroma_location;
    mmlib_enc_color_integer_range     input_color_integer_range;
    mmlib_enc_chroma_location         output_chroma_location;
    mmlib_enc_color_integer_range     output_color_integer_range;
    mmlib_handle                      color_format_conversion_metadata_buffer_obj;
} mmlib_enc_color_format_conversion_param;

typedef struct _mmlib_enc_rate_quality_control_session_param
{
    mmlib_enc_rate_control_method rate_control_method;                /**< Rate control method. */
    uint32                        initial_buffer_fullness;            /**< Flag indicates initial buffer fullness. */
    mmlib_enc_vbaq_mode           vbaq_mode;                          /**< VBAQ mode. */
    uint32                        vbaq_strength;                      /**< VBAQ strength. */
    uint32                        scene_change_sensitivity;           /**< Scene change sensitivity. */
    uint32                        scene_change_min_idr_interval;      /**< Scene change minimum IDR interval. */
    bool                          enable_two_pass_search_center_mode; /**< Enable two-pass search center encode mode. */
} mmlib_enc_rate_quality_control_session_param;

typedef struct _mmlib_enc_rate_quality_control_layer_param
{
    uint32 temporal_layer_index;   /**< temporal layer index */
    uint32 target_bit_rate;        /**< Target bit rate. */
    uint32 peak_bit_rate;          /**< Peak bit rate. */
    uint32 frame_rate_numerator;   /**< Frame rate numerator. */
    uint32 frame_rate_denominator; /**< Frame rate denominator. */
    uint32 vbv_buffer_size;        /**< Size of VBV buffer. */
} mmlib_enc_rate_quality_control_layer_param;

typedef struct _mmlib_enc_rate_quality_control_picture_param
{
    uint32                  temporal_layer_index; /**< temporal layer index */
    uint32                  max_au_size_i;        /**< The maximum AU size for I picture */
    uint32                  max_au_size_p;        /**< The maximum AU size for P picture */
    uint32                  max_au_size_b;        /**< The maximum AU size for B picture */
    int32                   qp_i;                 /**< QP for I picture */
    int32                   qp_p;                 /**< QP for P picture */
    int32                   qp_b;                 /**< QP for B picture */
    int32                   max_qp_i;             /**< The maximum QP for I picture. */
    int32                   min_qp_i;             /**< The minimum QP for I picture. */
    int32                   max_qp_p;             /**< The maximum QP for P picture. */
    int32                   min_qp_p;             /**< The minimum QP for P picture. */
    int32                   max_qp_b;             /**< The maximum QP for B picture. */
    int32                   min_qp_b;             /**< The minimum QP for B picture. */
    bool                    enable_filler_data;
    bool                    skip_frame_enable;
    bool                    enforce_hrd;
    uint32                  qvbr_quality_level;
    mmlib_enc_reset_qp_mode reset_qp_mode;
} mmlib_enc_rate_quality_control_picture_param;

typedef struct _mmlib_enc_rate_quality_control_config
{
    mmlib_enc_rate_quality_control_session_param*  p_session_param;            /**< pointer to session parameter structure. */
    uint32                                         num_temporal_layers;        /**< number of temporal layers */
    uint32                                         num_layer_configurations;   /**< number of entries in the pp_layer_param array. */
    mmlib_enc_rate_quality_control_layer_param**   pp_layer_param;             /**< poining to an array of pointers to layer parameter structures. */
    uint32                                         num_picture_configurations; /**< number of entries in the pp_picture_param array. */
    mmlib_enc_rate_quality_control_picture_param** pp_picture_param;           /**< poining to an array of pointers to picture parameter structures. */
    bool                                           enable_per_temporal_layer_rc; /**< If true, per-temporal-layer RC; if false, global RC. Default global. NVE only. Appended to keep legacy field offsets. */
} mmlib_enc_rate_quality_control_config;

typedef struct _mmlib_enc_build_resolve_encoder_metadata_command_input
{
    mmlib_handle hardware_layout_buffer;
    mmlib_handle resolved_layout_buffer;
    uint32       resolved_layout_format_version;
} mmlib_enc_build_resolve_encoder_metadata_command_input;

typedef struct _mmlib_enc_build_resolve_encoder_metadata_command_output
{
    void*  p_cmd_buffer;                       /**< in/out: Pointer to command buffer to receive generated commands. The buffer size must be greater than or equal to the max command data size.
                                                *           When it is NULL, the function acts as a query to return the max command data size. */
    uint32 cmd_data_size;                      /**< The size of command data in p_cmd_buffer, or the max command data size when the function acts as a query. */
} mmlib_enc_build_resolve_encoder_metadata_command_output;

typedef struct _mmlib_enc_build_copy_error_code_command_input
{
    mmlib_handle hardware_layout_buffer;
    uint32       error_code;
} mmlib_enc_build_copy_error_code_command_input;

typedef struct _mmlib_enc_build_copy_error_code_command_output
{
    void*  p_cmd_buffer;                       /**< in/out: Pointer to command buffer to receive generated commands. The buffer size must be greater than or equal to the max command data size.
                                                *           When it is NULL, the function acts as a query to return the max command data size. */
    uint32 cmd_data_size;                      /**< The size of command data in p_cmd_buffer, or the max command data size when the function acts as a query. */
} mmlib_enc_build_copy_error_code_command_output;

/* ***************** AVC Function Parameter Defines ***************************** */
typedef struct _mmlib_enc_avc_caps
{
    bool                             require_partitioned_dpb;                                          /**< if true, the reference/reconstructed pictures are in partition mode (partitions in single memory allocation). */
    bool                             require_opaque_reference_format;                                  /**< if true, reference/reconstructed picture is in opague format. Otherwise, support standard swizzle formats. */
    uint32                           software_context_buffer_size;                                     /**< The size of software context buffer. */
    uint32                           min_bitstream_buffer_address_alignment;                           /**< Minimum bitstream buffer address alignment. */
    uint32                           min_bitstream_buffer_size_alignment;                              /**< Minimum bitstream buffer size alignment. */
    uint32                           feedback_buffer_size;                                             /**< The size of feedback buffer. */
    uint32                           feedback_buffer_address_alignment;                                /**< Address alignment for feedback buffer. */
    uint32                           picture_width_alignment;                                          /**< Alignment for picture width. */
    uint32                           picture_height_alignment;                                         /**< Alignment for picture height. */
    uint32                           min_picture_width;                                                /**< Minimum picture width. */
    uint32                           min_picture_height;                                               /**< Minimum picture height. */
    uint32                           max_picture_width;                                                /**< Maximum picture width. */
    uint32                           max_picture_height;                                               /**< Maximum picture height. */
    uint32                           max_num_l0_references_p_picture;                                  /**< Maximum number of L0(backward) references in P picture encode. */
    uint32                           max_num_l0_references_b_picture;                                  /**< Maximum number of L0 references in B frame encode. */
    uint32                           max_num_l1_references;                                            /**< Maximum number of L1(forward) references. */
    bool                             support_deblocking_filter_disable_across_slice_boundary;          /**< Indicates if deblocking filter disable across slice boundary is supported. */
    uint32                           quality_level_count;                                              /**< Number of quality v.s. speed levels. */
    uint32                           supported_profiles;                                               /**< Bitmap of all supported profiles defined in enum mmlib_enc_avc_profile */
    mmlib_enc_avc_level              max_supported_level;                                              /**< maximum supported level */
    uint32                           supported_rate_control_methods;                                   /**< Bitmap of all supported methods defined in enum mmlib_enc_rate_control_method. */
    uint32                           max_num_temporal_layers;                                          /**< Maximum number of temporal layers supported. */
    uint32                           supported_qp_map_types;                                           /**< Bitmap of all supported types of QP map defined in enum mmlib_enc_qp_map_type. */
    mmlib_enc_qp_map_format          qp_map_format;                                                    /**< QP map format. */
    bool                             support_transform_8x8_mode;                                       /**< Flag to indicate if transform_8x8 is supported in CABAC */
    bool                             support_transform_8x8_mode_in_cavlc;                              /**< Flag to indicate if transform_8x8 is supported in CAVLC */
    bool                             support_preencode;                                                /**< is two-pass encode supported? */
    bool                             support_two_pass_search_center_mode;                              /**< is two-pass search center mode supported? */
    bool                             support_fw_based_qvbr;                                            /**< Flag to indicate if FW based QVBR is supported. */
    bool                             support_block_qp_dump;                                            /**< Flag to indicate if block QP dump is supported. */
    uint32                           supported_vbaq_modes;                                             /**< Bitmap of all supported modes of enum mmlib_enc_vbaq_mode */
    uint32                           supported_encode_statistics_types;                                /**< Bitmap of all supported encode statistics type. */
    uint32                           supported_color_format_conversions;                               /**< The pairs of supported input color format and output color format of enum mmlib_enc_color_format_conversion. */
    bool                             support_slice_output;                                             /**< Flag to indicate if slice output is supported. */
    uint32                           supported_intra_refresh_modes;                                    /**< Bitmap of all supported intra-refresh modes */
    bool                             support_reconstructed_picture_dump;                               /**< Flag to indicate if reconstructed picture dump is supported. */
    bool                             support_reference_picture_injection;                              /**< Flag to indicate if reference frame injection is supported. */

    uint32                           max_mb_throughput;                                                /**< Maximum number of MBs per second. MB=16x16. */
    uint32                           max_bit_rate;                                                     /**< Maximum bit rate supported. TODO:: Need to confirm if really need it */
    mmlib_enc_search_center_map_type search_center_map_type;                                           /**< Supported search center map type. */
    bool                             require_preprocess;                                               /**< Flag to indicate if preprocess is required. */
    uint32                           supported_picture_formats;                                        /**< Bitmap of all supported picture formats defined in enum mmlib_enc_picture_format */
    uint32                           supported_bitdepth;                                               /**< Bitmap of (1 << bit_depth) for all supported bit depths defined in enum mmlib_bit_depth */
    bool                             supported_chroma_subsampling[MMLIB_YUV_NUM_SUB_SAMPLE];           /**< Flags to indicate if specific chroma subsampling is supported. */
    bool                             support_tiled_input;                                              /**< Flag to indicate if tiled input is supported. */
    uint32                           supported_slice_control_mode;                                     /**< Bitmap of all supported slice control mode defined in mmlib_enc_avc_slice_control_mode. */
    uint32                           supported_subregion_layout_modes;                                 /**< Bitmap of all supported subregion layout modes defined in enum mmlib_enc_subregion_layout_mode. */
    uint32                           supported_direct_modes;                                           /**< Bitmap of all supported direct modes defined in enum mmlib_enc_avc_direct_mode. */
    bool                             support_initial_qp;                                               /**< Flag to indicate if initial QP is supported. */
    bool                             support_qp_map_int8_input;                                        /**< Flag to indicate if a QP map of one signed 8-bit integer QP per block (linear 1-byte-per-pixel image) is accepted besides qp_map_format. */
    uint32                           qp_map_block_size;                                                /**< Side in pixels of the square block each QP map value covers. 0: the codec's own block (16x16 MB, CTB or superblock). */
} mmlib_enc_avc_caps;

typedef struct _mmlib_enc_avc_session_context_param
{
    mmlib_enc_usage                       usage;                              /**< Usage */
    uint32                                max_picture_width;                  /**< Session maximum picture width. */
    uint32                                max_picture_height;                 /**< Session maximum picture height. */
    mmlib_video_subsample                 chroma_subsampling;                 /**< Chroma subsampling. */
    mmlib_bit_depth                       bit_depth;                          /**< Bit depth. */
    bool                                  enable_preencode;                   /**< Enable pre-encoding. */
    bool                                  enable_preencode_chroma;            /**< Flag indicates if preencode chroma is enabled. */
    bool                                  enable_two_pass_search_center_mode; /**< Enable two-pass search center encode mode. */
    bool                                  b_picture_enabled;                  /**< Flag indicates if BPicture is enabled. */
} mmlib_enc_avc_session_context_param;

typedef struct _mmlib_enc_avc_sps_param
{
    mmlib_enc_avc_profile        profile;
    uint32                       constraint_set_flags;                  /**< Bitmap of constraint_set0_flag to constraint_set5_flag in SPS. */
    mmlib_enc_avc_level          level;
    uint32                       seq_parameter_set_id;
    mmlib_video_subsample        chroma_subsampling;
    mmlib_bit_depth              bit_depth;
    uint32                       log2_max_frame_num_minus4;
    uint32                       pic_order_cnt_type;
    uint32                       log2_max_pic_order_cnt_lsb_minus4;
    bool                         delta_pic_order_always_zero_flag;
    int32                        offset_for_non_ref_pic;
    int32                        offset_for_top_to_bottom_field;
    uint32                       num_ref_frames_in_pic_order_cnt_cycle;
    int32*                       p_offset_for_ref_frame;                /**< Pointer to an array of int32 values if num_ref_frames_in_pic_order_cnt_cycle > 0.
                                                                         *   The size of array is determined by num_ref_frames_in_pic_order_cnt_cycle. */
    uint32                       max_num_ref_frames;
    bool                         gaps_in_frame_num_value_allowed_flag;
    uint32                       pic_width_in_mbs_minus1;               /**< Must meet mmlib_enc_avc_caps.picture_width_alignment requirement */
    uint32                       pic_height_in_map_units_minus1;        /**< Must meet mmlib_enc_avc_caps.picture_height_alignment requirement */
    bool                         frame_mbs_only_flag;
    bool                         direct8x8_inference_flag;
    bool                         frame_cropping_flag;
    uint32                       frame_crop_left_offset;
    uint32                       frame_crop_right_offset;
    uint32                       frame_crop_top_offset;
    uint32                       frame_crop_bottom_offset;
} mmlib_enc_avc_sps_param;

typedef struct _mmlib_enc_avc_vui_param
{
    uint32 aspect_ratio_info_present_flag;
    uint32 aspect_ratio_idc;
    uint32 sar_width;
    uint32 sar_height;
    uint32 overscan_info_present_flag;
    uint32 overscan_appropriate_flag;
    uint32 video_signal_type_present_flag;
    uint32 video_format;
    uint32 video_full_range_flag;
    uint32 color_description_present_flag;
    uint32 color_primaries;
    uint32 transfer_characteristics;
    uint32 matrix_coefficients;
    uint32 chroma_loc_info_present_flag;
    uint32 chroma_sample_loc_type_top_field;
    uint32 chroma_sample_loc_type_bottom_field;
    uint32 timing_info_present_flag;
    uint32 num_units_in_tick;
    uint32 time_scale;
    uint32 fixed_frame_rate_flag;
    uint32 nal_hrd_parameters_present_flag;
    uint32 vcl_hrd_parameters_present_flag;
    uint32 cpb_cnt_minus1;
    uint32 bit_rate_scale;
    uint32 cpb_size_scale;
    uint32 bit_rate_value_minus1[MMLIB_ENC_AVC_MAX_CPB_CNT];
    uint32 cpb_size_value_minus1[MMLIB_ENC_AVC_MAX_CPB_CNT];
    uint32 cbr_flag[MMLIB_ENC_AVC_MAX_CPB_CNT];
    uint32 initial_cpb_removal_delay_length_minus1;
    uint32 cpb_removal_delay_length_minus1;
    uint32 dpb_output_delay_length_minus1;
    uint32 time_offset_length;
    uint32 bitstream_restriction_flag;
    uint32 max_num_reorder_frames;
    uint32 max_dec_frame_buffering;
} mmlib_enc_avc_vui_param;

typedef struct _mmlib_enc_avc_pps_param
{
    uint32                              pic_parameter_set_id;
    uint32                              seq_parameter_set_id;
    bool                                cabac_enable;
    uint32                              num_ref_idx_l0_default_active_minus1;
    uint32                              num_ref_idx_l1_default_active_minus1;
    mmlib_enc_avc_weighted_bi_pred_mode weighted_bi_pred_mode;
    int32                               chroma_qp_index_offset;
    bool                                deblocking_filter_control_present_flag;
    bool                                constrained_intra_pred_flag;
    bool                                redundant_pic_cnt_present_flag;
    bool                                transform_8x8_mode_flag;
    int32                               second_chroma_qp_index_offset;
} mmlib_enc_avc_pps_param;

typedef struct _mmlib_enc_avc_create_encoder_input
{
    mmlib_enc_avc_session_context_param* p_session_context_param;
} mmlib_enc_avc_create_encoder_input;

typedef struct _mmlib_enc_avc_create_encoder_output
{
    mmlib_handle encoder_obj;
    uint32       max_cmd_data_size;
    uint32       max_num_patching_entries;
} mmlib_enc_avc_create_encoder_output;

typedef struct _mmlib_enc_avc_code_header_input
{
    mmlib_enc_avc_header header_type;
    union
    {
        mmlib_enc_avc_picture_type pic_type;      /**< for AUD header */
        struct
        {
            mmlib_enc_avc_sps_param* p_sps_param;
            mmlib_enc_avc_vui_param* p_vui_param; /**< Optional, can be null if VUI is not needed. */
        } sps;
        mmlib_enc_avc_pps_param* p_pps_param;
    };
} mmlib_enc_avc_code_header_input;

typedef struct _mmlib_enc_avc_code_header_output
{
    void*  p_header_buffer;  /**< Pointer to the buffer to receive the coded header. */
    uint32 header_data_size; /**< In: The size of p_header_buffer if p_header_buffer is not NULL.
                              *   Out: If p_header_buffer is not NULL, the size of generated header data in p_header_buffer.
                              *        If p_header_buffer is NULL, the max header data size in bytes. */
} mmlib_enc_avc_code_header_output;

typedef struct _mmlib_enc_avc_build_rate_quality_init_command_input
{
    bool                                   initialize;                         /**< If true, the initialize IB package will be sent to firmware with this submission. */
    uint32                                 picture_width;                      /**< Picture width. */
    uint32                                 picture_height;                     /**< Picture height. */
    uint32                                 pic_width_in_mbs_minus1;            /**< Must meet mmlib_enc_avc_caps.picture_width_alignment requirement */
    uint32                                 pic_height_in_map_units_minus1;     /**< Must meet mmlib_enc_avc_caps.picture_height_alignment requirement */
    mmlib_enc_speed_quality_preset         speed_quality_preset;               /**< Quality preset. */
    mmlib_enc_rate_quality_control_config* p_rate_quality_control_config;      /**< Rate quality control configuration. */
    mmlib_handle                           encode_software_context_buffer_obj; /**< the buffer to store encode software context. */
    mmlib_handle                           session_level_metadata_buffer_obj;  /**< the buffer to store the session level metadata. */
    uint32                                 max_num_temporal_layers;            /**< Maximum number of temporal layers. */
    uint32                                 max_num_slice_outputs;              /**< Maximum number of slice outputs. Set to 1 for frame output. */
    bool                                   enable_slice_info_feedback;         /**< Enable slice-level feedback in subregion buffer. Requires hardware support (check GetSupportedSubregionBufferModes()). Typically enabled for D3D12 clients but available to all APIs if hardware supports it. */
} mmlib_enc_avc_build_rate_quality_init_command_input;

typedef struct _mmlib_enc_avc_build_rate_quality_init_command_output
{
    void*  p_cmd_buffer;  /**< in/out: Pointer to command buffer to receive generated commands.
                           *   The buffer size must be greater than or equal to mmlib_enc_avc_create_encoder_output.max_cmd_data_size. */
    uint32 cmd_data_size; /**< The size of command data in p_cmd_buffer. */
} mmlib_enc_avc_build_rate_quality_init_command_output;

typedef struct _mmlib_enc_avc_reference_picture_info
{
    mmlib_handle               reference_picture_obj;           /**< the handle to the reference picture. not used in partition mode. */
    uint32                     reference_picture_index;         /**< valid in partition mode. The index to the partition storing the reference picture. */
    mmlib_handle               frame_level_metadata_buffer_obj; /**< the buffer to store the frame level metadata associated with current reference picture. */
    mmlib_enc_avc_picture_type picture_type;                    /**< picture type. */
    bool                       is_long_term;                    /**< This picture was marked as long-term. */
    uint32                     frame_num;                       /**< The frame_num */
    uint32                     picture_order_cnt;               /**< The absolute picture order count (i.e. PicOrderCnt() in the H.264 spec) */
} mmlib_enc_avc_reference_picture_info;

typedef struct _mmlib_enc_avc_encode_param
{
    uint32                                   task_id;                                              /**< an ID to identify current encode task. This task ID will be returned in the feedback. This can be ignored if feedback parsing is not needed. */
    bool                                     initialize;                                           /**< If true, the initialize IB package will be sent to firmware with this submission. */
    uint32                                   picture_width;                                        /**< Picture width. */
    uint32                                   picture_height;                                       /**< Picture height. */
    uint32                                   pic_width_in_mbs_minus1;                              /**< Must meet mmlib_enc_avc_caps.picture_width_alignment requirement */
    uint32                                   pic_height_in_map_units_minus1;                       /**< Must meet mmlib_enc_avc_caps.picture_height_alignment requirement */
    mmlib_enc_avc_picture_type               picture_type;                                         /**< Picture type. */
    mmlib_enc_avc_slice_control_mode         slice_control_mode;                                   /**< Slice control mode. */
    uint32                                   slice_size;                                           /**< Slice size. */
    uint32                                   num_slices;                                           /**< Number of slices, used in variable MB mode. */
    uint32                                   slice_sizes_array[MMLIB_ENC_MAX_NUM_SLICES];           /**< Slice size information for each slice, used in variable MB mode. */
    mmlib_enc_speed_quality_preset           speed_quality_preset;                                 /**< Quality preset. */
    uint32                                   encode_latency;                                       /**< encode latency expectation in us; 0: no latency requirement */

    mmlib_enc_color_format_conversion_param* p_color_format_conversion_param;                      /**< color format conversion parameters. Can be null if color format conversion is not needed. */

    mmlib_enc_rate_quality_control_config*   p_rate_quality_control_config;                        /**< Rate quality control configuration. If NULL, configuration is ignored. */

    mmlib_handle                             bitstream_buffer_obj;                                 /**< the buffer to return the generated bitstream */
    uint32                                   bitstream_buffer_size;                                /**< allocated size in bytes of bitstream_buffer_obj. Used to bound the HW bitstream output; if 0, the size is derived internally. */
    mmlib_handle                             feedback_buffer_obj;                                  /**< the buffer to return the feedback from encoding */
    mmlib_handle                             encode_software_context_buffer_obj;                   /**< the buffer to store encode software context. */
    mmlib_handle                             session_level_metadata_buffer_obj;                    /**< the buffer to store the session level metadata. */
    mmlib_handle                             session_level_encode_context_buffer_obj;              /**< the buffer to store the encode context. */

    mmlib_handle                             input_picture_handle;                                 /**< Handle of input picture. */
    mmlib_handle                             reconstructed_picture_dump_handle;                    /**< Handle of the picture to dump the reconstructed picture to. If NULL, no dump is done. */
    mmlib_handle                             qp_map_dump_handle;                                   /**< Handle of the picture to dump the block QPs to. If NULL, no dump is done. */
    mmlib_handle                             reference_picture_handle;                             /**< Handle of the picture to inject as the reference picture. If NULL, reference picture injection is disabled. */

    mmlib_handle                             qp_map_handle;                                        /**< Handle of QP map. If NULL, QP map is disabled. */
    mmlib_enc_qp_map_type                    qp_map_type;                                          /**< QP map type. */

    mmlib_handle                             search_center_map_buffer_obj;                         /**< Buffer providing search center map. If NULL, search center map is disabled. */
    uint32                                   search_center_map_buffer_size;                        /**< Size of search center map buffer. */

    uint32                                   hint_block_width;                                     /**< Hint block width for motion vector hint buffer layout. */
    uint32                                   hint_block_height;                                    /**< Hint block height for motion vector hint buffer layout. */
    uint32                                   hint_z_scan_order;                                    /**< Hint z-scan order for motion vector hint buffer layout. */

    mmlib_enc_intra_refresh_mode             intra_refresh_mode;                                   /**< IntraRefresh mode. */
    uint32                                   intra_refresh_offset;                                 /**< IntraRefresh offset. */
    uint32                                   intra_refresh_size;                                   /**< IntraRefresh size. */
    uint32                                   encode_statistics_types;                              /**< Bitmap of encode statistics types to be collected. */
    mmlib_handle                             encode_statistics_handle;                             /**< Buffer to hold the encode statistics. */

    uint32                                   num_list0_reference_pictures;                         /**< number of pictures in pList0ReferencePictures array. */
    mmlib_enc_avc_reference_picture_info**   pp_list0_reference_pictures;                          /**< pointing to array of pointers to structures of list0 reference pictures. */
    uint32                                   num_list1_reference_pictures;                         /**< number of pictures in pList1ReferencePictures array. */
    mmlib_enc_avc_reference_picture_info**   pp_list1_reference_pictures;                          /**< pointing to array of pointers to structure of list1 reference pictures. */
    mmlib_handle                             reconstructed_picture_obj;                            /**< not used in partition mode. Handle to the reconstructed picture object. */
    mmlib_handle                             reconstructed_picture_metadata_buffer_obj;            /**< not used in partition mode. The buffer to store the frame level metadata associated with reconstructed picture. */
    uint32                                   reconstructed_picture_index;                          /**< valid in partition mode. The index to the partition storing the reconstructed picture. */

    mmlib_enc_avc_reference_picture_info**   pp_list0_reference_pictures_first_pass;               /**< pointing to array of pointers to structures of list0 reference pictures for first pass encode in two-pass encode modes. Not used in partition mode. */
    mmlib_enc_avc_reference_picture_info**   pp_list1_reference_pictures_first_pass;               /**< pointing to array of pointers to structure of list1 reference pictures for first pass encode in two-pass encode modes. Not used in partition mode. */
    mmlib_handle                             reconstructed_picture_first_pass_obj;                 /**< handle to the reconstructed picture object for first pass encode in two-pass mode. Not used in partition mode. */
    mmlib_handle                             reconstructed_picture_metadata_buffer_first_pass_obj; /**< not used in partition mode. The buffer to store the frame level metadata associated with reconstructed picture in first pass encode. */

    mmlib_handle                             query_buffer_handle;                                  /**< handle of query buffer to support parsing of Vulkan query. If null, parsing is skipped. */
    uint32                                   max_num_temporal_layers;                              /**< Maximum number of temporal layers. */
    mmlib_enc_motion_estimation_precision    motion_estimation_precision;                          /**< Motion estimation precision. */
    uint32                                   max_num_slice_outputs;                                /**< Maximum number of slice outputs. Set to 1 for frame output. */

    bool                                     enable_slice_info_feedback;                           /**< Enable slice-level feedback in subregion buffer. Requires hardware support (check GetSupportedSubregionBufferModes()). Typically enabled for D3D12 clients but available to all APIs if hardware supports it. */
} mmlib_enc_avc_encode_param;

typedef struct _mmlib_enc_avc_ref_pic_mod_operation
{
    mmlib_enc_avc_ref_pic_modification_operation operation;
    uint32                                       abs_diff_pic_num_minus1;
    uint32                                       long_term_pic_num;
} mmlib_enc_avc_ref_pic_mod_operation;

typedef struct _mmlib_enc_avc_ref_pic_marking_operation
{
    mmlib_enc_avc_ref_pic_marking_op operation;
    uint32                           difference_of_pic_nums_minus1;
    uint32                           long_term_pic_num;
    uint32                           long_term_frame_idx;
    uint32                           max_long_term_frame_idx_plus1;
} mmlib_enc_avc_ref_pic_marking_operation;

typedef struct _mmlib_enc_avc_slice_header_param
{
    uint32                                  temporal_id;                                                          /*< Temporal layer index. */
    uint32                                  pic_parameter_set_id;                                                 /**< PPS id referenced by this slice header (H.264 §7.3.3). */
    bool                                    is_reference_flag;                                                    /*< Flag indicates if reference frame. */
    uint32                                  cabac_init_idc;                                                       /*< CABAC init IDC. */
    bool                                    disable_deblocking_filter_idc;                                        /*< Flag indicated if deblocking filter is disabled. */
    int32                                   slice_alpha_c0_offset_div2;                                           /*< Part of deblocking filter package. */
    int32                                   slice_beta_offset_div2;                                               /*< Part of deblocking filter package */
    uint32                                  frame_num;                                                            /*< Frame number. */
    uint32                                  idr_pic_id;
    uint32                                  picture_order_count;
    int32                                   delta_pic_order_cnt0;
    uint32                                  redundant_pic_cnt;
    bool                                    num_ref_idx_active_override_flag;
    uint32                                  num_ref_idx_l0_active_minus1;
    uint32                                  num_ref_idx_l1_active_minus1;
    mmlib_enc_avc_ref_pic_mod_operation     ref_list0_mod_operations[MMLIB_ENC_MAX_NUM_REFERENCE_PICTURES + 1];   /*< 16(max reference frames) + 1 to allow end operation */
    mmlib_enc_avc_ref_pic_mod_operation     ref_list1_mod_operations[MMLIB_ENC_MAX_NUM_REFERENCE_PICTURES + 1];
    bool                                    no_output_of_prior_pics_flag;
    bool                                    long_term_reference_flag;                                             /*< IDR marked as long term */
    mmlib_enc_avc_ref_pic_marking_operation ref_pic_marking_operations[MMLIB_ENC_MAX_NUM_REFERENCE_PICTURES + 1];
    bool                                    direct_spatial_mv_pred_flag;
    bool                                    code_prefix_nalu;                                                     /**< If true, encode prefix NAL before VCL NAL units (H.264 §7.3.2.12). */
} mmlib_enc_avc_slice_header_param;

typedef struct _mmlib_enc_avc_build_encode_command_input
{
    mmlib_enc_avc_encode_param*       p_encode_param;
    mmlib_enc_avc_slice_header_param* p_slice_header_param;
    mmlib_enc_avc_sps_param*          p_sps_param;           /**< SPS parameters. */
    mmlib_enc_avc_pps_param*          p_pps_param;           /**< PPS parameters. */
    mmlib_handle                      p_pre_frame_nalus;     /**< Pointer to pre-slice NALUs data. If NULL, no pre-slice NALUs are added. */
    uint32                            pre_frame_nalus_size;  /**< Size of pre-slice NALUs data. */
    mmlib_handle                      p_post_frame_nalus;    /**< Pointer to post-slice NALUs data. If NULL, no post-slice NALUs are added. */
    uint32                            post_frame_nalus_size; /**< Size of post-slice NALUs data. */
} mmlib_enc_avc_build_encode_command_input;

typedef struct _mmlib_enc_avc_build_encode_command_output
{
    void*  p_cmd_buffer;  /**< in/out: Pointer to command buffer to receive generated commands.
                           *           The buffer size must be greater than or equal to mmlib_enc_avc_create_encoder_output.max_cmd_data_size. */
    uint32 cmd_data_size; /**< The size of command data in p_cmd_buffer. */
} mmlib_enc_avc_build_encode_command_output;

typedef struct _mmlib_enc_avc_read_feedback_input
{
    const mmlib_hw_info* p_hw_info;           /**< Hardware info for hardware version routing */
    void*                p_feedback_buffer;   /**< Pointer to feedback buffer */
    uint32               feedback_index;      /**< Index of feedback slot to read */
    uint32               num_feedback_slots;  /**< Number of feedback slots in buffer (1 for linear mode, >1 for multislot mode) */
    uint32               feedback_slot_size;  /**< Size of each feedback slot in bytes (from caps query feedback_buffer_size). Required for multislot mode, can be 0 for linear mode. */
} mmlib_enc_avc_read_feedback_input;

typedef struct _mmlib_enc_avc_read_feedback_output
{
    uint32                    task_id;
    mmlib_enc_feedback_status status;
    bool                      is_first;
    bool                      is_last;
    uint32                    bitstream_offset;
    uint32                    bitstream_size;
    uint32                    filler_data_size;
    bool                      truncated;            /**< True if the generated bitstream exceeded bitstream_buffer_size and was truncated by the HW/FW. bitstream_size reflects the truncated (written) size. */
} mmlib_enc_avc_read_feedback_output;


/* ***************** HEVC Function Parameter Defines ***************************** */

typedef struct _mmlib_enc_hevc_caps
{
    bool                             require_partitioned_dpb;                                          /**< if true, the reference/reconstructed pictures are in partition mode (partitions in single memory allocation). */
    bool                             require_opaque_reference_format;                                  /**< if true, reference/reconstructed picture is in opague format. Otherwise, support standard swizzle */
    uint32                           software_context_buffer_size;                                     /**< The size of software context buffer. */
    uint32                           min_bitstream_buffer_address_alignment;                           /**< Minimum bitstream buffer address alignment. */
    uint32                           min_bitstream_buffer_size_alignment;                              /**< Minimum bitstream buffer size alignment. */
    uint32                           feedback_buffer_size;                                             /**< The size of feedback buffer. */
    uint32                           feedback_buffer_address_alignment;                                /**< Address alignment for feedback buffer. */
    uint32                           picture_width_alignment;                                          /**< Alignment for picture width. */
    uint32                           picture_height_alignment;                                         /**< Alignment for picture height. */
    uint32                           min_picture_width;                                                /**< Minimum picture width. */
    uint32                           min_picture_height;                                               /**< Minimum picture height. */
    uint32                           max_picture_width;                                                /**< Maximum picture width. */
    uint32                           max_picture_height;                                               /**< Maximum picture height. */
    uint32                           max_num_l0_references_p_picture;                                  /**< Maximum number of L0(backward) references in P picture encode. */
    uint32                           max_num_l0_references_b_picture;                                  /**< Maximum number of L0 references in B frame encode. */
    uint32                           max_num_l1_references;                                            /**< Maximum number of L1(forward) references. */
    bool                             support_deblocking_filter_disable_across_slice_boundary;          /**< Indicates if deblocking filter disable across slice boundary is supported. */
    bool                             support_sao;                                                      /**< Indicates if SAO is supported. */
    uint32                           quality_level_count;                                              /**< Number of quality v.s. speed levels. */
    uint32                           supported_profiles;                                               /**< Bitmap of all supported profiles defined in enum mmlib_enc_hevc_profile */
    uint32                           supported_tiers;                                                  /**< Bitmap of (1 << tier) for all supported tiers defined in enum mmlib_enc_hevc_tier */
    mmlib_enc_hevc_level             max_supported_level;                                              /**< maximum supported level */
    uint32                           supported_rate_control_methods;                                   /**< Bitmap of all supported methods defined in enum mmlib_enc_rate_control_method. */
    uint32                           max_num_temporal_layers;                                          /**< Maximum number of temporal layers supported. */
    uint32                           supported_qp_map_types;                                           /**< Bitmap of all supported types of QP map defined in enum mmlib_enc_qp_map_type. */
    mmlib_enc_qp_map_format          qp_map_format;                                                    /**< QP map format. */
    bool                             support_transform_skip;                                           /**< Flag to indicate if transform skip is supported. */
    bool                             support_amp;                                                      /**< Flag to indicate if asymmetric motion partition is supported. */
    bool                             require_strong_intra_smoothing;                                   /**< Flag to indicate if strong intra smoothing must be enabled. */
    bool                             support_preencode;                                                /**< is two-pass encode supported? */
    bool                             support_two_pass_search_center_mode;                              /**< is two-pass search center mode supported? */
    bool                             support_fw_based_qvbr;                                            /**< Flag to indicate if FW based QVBR is supported. */
    bool                             support_block_qp_dump;                                            /**< Flag to indicate if block QP dump is supported. */
    uint32                           supported_vbaq_modes;                                             /**< Bitmap of all supported modes of enum mmlib_enc_vbaq_mode */
    uint32                           supported_encode_statistics_types;                                /**< Bitmap of all supported encode statistics type. */
    uint32                           supported_color_format_conversions;                               /**< The pairs of supported input color format and output color format of enum mmlib_enc_color_format_conversion. */
    bool                             support_slice_output;                                             /**< Flag to indicate if slice output is supported. */
    uint32                           supported_intra_refresh_modes;                                    /**< Bitmap of all supported intra-refresh modes */
    bool                             support_multi_instance_encode;                                    /**< Flag to indicate if multi-instance encode is supported. */
    bool                             support_reconstructed_picture_dump;                               /**< Flag to indicate if reconstructed picture dump is supported. */
    bool                             support_reference_picture_injection;                              /**< Flag to indicate if reference frame injection is supported. */

    uint32                           max_mb_throughput;                                                /**< Maximum number of MBs per second. MB=16x16. */
    uint32                           max_bit_rate;                                                     /**< Maximum bit rate supported. TODO:: Need to confirm if really need it */
    mmlib_enc_search_center_map_type search_center_map_type;                                           /**< Supported search center map type. */
    bool                             support_10bit_qp_range;                                           /**< Flag to indicate if 10-bit QP range [-12, 51] is supported. */
    bool                             require_preprocess;                                               /**< Flag to indicate if preprocess is required. */
    uint32                           ctb_size;                                                         /**< Coding Tree Block size in pixels */
    uint32                           supported_picture_formats;                                        /**< Bitmap of all supported picture formats defined in enum mmlib_enc_picture_format */
    uint32                           supported_bitdepth;                                               /**< Bitmap of (1 << bit_depth) for all supported bit depths defined in enum mmlib_bit_depth */
    bool                             supported_chroma_subsampling[MMLIB_YUV_NUM_SUB_SAMPLE];           /**< Flags to indicate if specific chroma subsampling is supported. */
    bool                             support_tiled_input;                                              /**< Flag to indicate if tiled input is supported. */
    uint32                           supported_slice_control_mode;                                     /**< Bitmap of all supported slice control mode defined in mmlib_enc_hevc_slice_control_mode. */
    bool                             support_multi_ref;                                                /**< Flag to indicate if multiple reference is supported. */
    uint32                           supported_subregion_layout_modes;                                 /**< Bitmap of all supported subregion layout modes defined in enum mmlib_enc_subregion_layout_mode. */
    uint32                           max_transform_hierarchy_depth_inter;                              /**< Maximum transform hierarchy depth for inter coded blocks. */
    uint32                           max_transform_hierarchy_depth_intra;                              /**< Maximum transform hierarchy depth for intra coded blocks. */
    bool                             support_initial_qp;                                               /**< Flag to indicate if initial QP is supported. */
    bool                             support_qp_map_int8_input;                                        /**< Flag to indicate if a QP map of one signed 8-bit integer QP per block (linear 1-byte-per-pixel image) is accepted besides qp_map_format. */
    uint32                           qp_map_block_size;                                                /**< Side in pixels of the square block each QP map value covers. 0: the codec's own block (16x16 MB, CTB or superblock). */
} mmlib_enc_hevc_caps;

typedef struct _mmlib_enc_hevc_session_context_param
{
    mmlib_enc_usage                       usage;                              /**< Usage */
    bool                                  enable_preencode;                   /**< Enable pre-encoding. */
    bool                                  enable_preencode_chroma;            /**< Flag indicates if preencode chroma is enabled. */
    bool                                  enable_two_pass_search_center_mode; /**< Enable two-pass search center encode mode. */
    uint32                                max_picture_width;                  /**< Session maximum picture width. */
    uint32                                max_picture_height;                 /**< Session maximum picture height. */
    mmlib_video_subsample                 chroma_subsampling;
    mmlib_bit_depth                       bit_depth;
} mmlib_enc_hevc_session_context_param;

typedef struct _mmlib_enc_hevc_sub_layer_hrd_param
{
    uint32 bit_rate_value_minus1[MMLIB_ENC_HEVC_MAX_CPB_CNT];
    uint32 cpb_size_value_minus1[MMLIB_ENC_HEVC_MAX_CPB_CNT];
    uint32 cpb_size_du_value_minus1[MMLIB_ENC_HEVC_MAX_CPB_CNT];
    uint32 bit_rate_du_value_minus1[MMLIB_ENC_HEVC_MAX_CPB_CNT];
    bool   cbr_flag[MMLIB_ENC_HEVC_MAX_CPB_CNT];
} mmlib_enc_hevc_sub_layer_hrd_param;

typedef struct _mmlib_enc_hevc_hrd_param
{
    bool                               nal_hrd_parameters_present_flag;
    bool                               vcl_hrd_parameters_present_flag;
    bool                               sub_pic_hrd_params_present_flag;
    uint32                             tick_divisor_minus2;
    uint32                             du_cpbremoval_delay_increment_length_minus1;
    bool                               sub_pic_cpb_params_in_pic_timing_sei_flag;
    uint32                             dpb_output_delay_du_length_minus1;
    uint32                             bit_rate_scale;
    uint32                             cpb_size_scale;
    uint32                             cpb_size_du_scale;
    uint32                             initial_cpb_removal_delay_length_minus1;
    uint32                             au_cpb_removal_delay_length_minus1;
    uint32                             dpb_output_delay_length_minus1;
    bool                               fixed_pic_rate_general_flag[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    bool                               fixed_pic_rate_within_cvs_flag[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    uint32                             elemental_duration_in_tc_minus1[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    bool                               low_delay_hrd_flag[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    uint32                             cpb_cnt_minus1[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    mmlib_enc_hevc_sub_layer_hrd_param sub_layer_hrd_parameters_nal[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    mmlib_enc_hevc_sub_layer_hrd_param sub_layer_hrd_parameters_vcl[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
} mmlib_enc_hevc_hrd_param;

typedef struct _mmlib_enc_hevc_aud_param
{
    mmlib_enc_hevc_picture_type pic_type;
    uint32                      temporal_id;
} mmlib_enc_hevc_aud_param;

typedef struct _mmlib_enc_hevc_vps_param
{
    uint32                    vps_video_parameter_set_id;
    uint32                    vps_max_sub_layers_minus1;
    bool                      vps_temporal_id_nesting_flag;
    mmlib_enc_hevc_profile    profile;
    mmlib_enc_hevc_level      level;
    mmlib_enc_hevc_tier       tier;
    bool                      vps_sub_layer_ordering_info_present_flag;
    uint32                    vps_max_dec_pic_buffering_minus1[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    uint32                    vps_max_num_reorder_pics[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    uint32                    vps_max_latency_increase_plus1[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    bool                      vps_timing_info_present_flag;
    uint32                    vps_num_units_in_tick;
    uint32                    vps_time_scale;
    bool                      vps_poc_proportional_to_timing_flag;
    uint32                    vps_num_ticks_poc_diff_one_minus1;
    mmlib_enc_hevc_hrd_param* p_hrd_param;                                                         /**< HRD parameters. If NULL, hrd_parameters() is not coded */
} mmlib_enc_hevc_vps_param;

typedef struct _mmlib_enc_hevc_short_term_ref_pic_set
{
    bool   inter_ref_pic_set_prediction_flag;
    uint32 delta_idx_minus1;
    uint32 delta_rps_sign;
    uint32 abs_delta_rps_minus1;
    bool   used_by_curr_pic_flag[MMLIB_ENC_HEVC_MAX_NUM_DELTA_POCS];
    bool   use_delta_flag[MMLIB_ENC_HEVC_MAX_NUM_DELTA_POCS];
    uint32 num_negative_pics;
    uint32 num_positive_pics;
    uint32 delta_poc_s0_minus1[MMLIB_ENC_HEVC_MAX_NUM_DELTA_POCS];
    bool   used_by_curr_pic_s0_flag[MMLIB_ENC_HEVC_MAX_NUM_DELTA_POCS];
    uint32 delta_poc_s1_minus1[MMLIB_ENC_HEVC_MAX_NUM_DELTA_POCS];
    bool   used_by_curr_pic_s1_flag[MMLIB_ENC_HEVC_MAX_NUM_DELTA_POCS];
} mmlib_enc_hevc_short_term_ref_pic_set;

typedef struct _mmlib_enc_hevc_sps_param
{
    uint32                                sps_video_parameter_set_id;
    uint32                                sps_max_sub_layers_minus1;
    bool                                  sps_temporal_id_nesting_flag;
    mmlib_enc_hevc_profile                profile;
    mmlib_enc_hevc_level                  level;
    mmlib_enc_hevc_tier                   tier;
    uint32                                sps_seq_parameter_set_id;
    mmlib_video_subsample                 chroma_subsampling;
    uint32                                pic_width_in_luma_samples;                                                   /**< Must meet mmlib_enc_hevc_caps.picture_width_alignment requirement */
    uint32                                pic_height_in_luma_samples;                                                  /**< Must meet mmlib_enc_hevc_caps.picture_height_alignment requirement */
    uint32                                conf_win_left_offset;
    uint32                                conf_win_right_offset;
    uint32                                conf_win_top_offset;
    uint32                                conf_win_bottom_offset;
    mmlib_bit_depth                       bit_depth;
    uint32                                log2_max_pic_order_cnt_lsb_minus4;
    bool                                  sps_sub_layer_ordering_info_present_flag;
    uint32                                sps_max_dec_pic_buffering_minus1[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    uint32                                sps_max_num_reorder_pics[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    uint32                                sps_max_latency_increase_plus1[MMLIB_ENC_HEVC_MAX_NUM_SUB_LAYERS];
    uint32                                log2_min_luma_coding_block_size_minus3;
    uint32                                log2_diff_max_min_luma_coding_block_size;
    uint32                                log2_min_luma_transform_block_size_minus2;
    uint32                                log2_diff_max_min_luma_transform_block_size;
    uint32                                max_transform_hierarchy_depth_inter;
    uint32                                max_transform_hierarchy_depth_intra;
    bool                                  amp_enabled_flag;
    bool                                  sample_adaptive_offset_enabled_flag;
    uint32                                num_short_term_ref_pic_sets;
    mmlib_enc_hevc_short_term_ref_pic_set short_term_ref_pic_set[MMLIB_ENC_HEVC_MAX_NUM_SHORT_TERM_REF_PIC_SETS];
    bool                                  long_term_ref_pics_present_flag;
    uint32                                num_long_term_ref_pics_sps;
    uint32                                lt_ref_pic_poc_lsb_sps[MMLIB_ENC_HEVC_MAX_NUM_LONG_TERM_REF_PICS_SPS];
    bool                                  used_by_curr_pic_lt_sps_flag[MMLIB_ENC_HEVC_MAX_NUM_LONG_TERM_REF_PICS_SPS];
    bool                                  strong_intra_smoothing_enabled_flag;
    bool                                  pcm_enabled_flag;
    bool                                  sps_temporal_mvp_enabled_flag;
} mmlib_enc_hevc_sps_param;

typedef struct _mmlib_enc_hevc_vui_param
{
    bool                      aspect_ratio_info_present_flag;
    uint32                    aspect_ratio_idc;
    uint32                    sar_width;
    uint32                    sar_height;
    bool                      overscan_info_present_flag;
    bool                      overscan_appropriate_flag;
    bool                      video_signal_type_present_flag;
    uint32                    video_format;
    bool                      video_full_range_flag;
    bool                      color_description_present_flag;
    uint32                    color_primaries;
    uint32                    transfer_characteristics;
    uint32                    matrix_coefficients;
    bool                      chroma_loc_info_present_flag;
    uint32                    chroma_sample_loc_type_top_field;
    uint32                    chroma_sample_loc_type_bottom_field;
    bool                      neutral_chroma_indication_flag;
    bool                      field_seq_flag;
    bool                      frame_field_info_present_flag;
    bool                      default_display_window_flag;
    uint32                    def_disp_win_left_offset;
    uint32                    def_disp_win_right_offset;
    uint32                    def_disp_win_top_offset;
    uint32                    def_disp_win_bottom_offset;
    bool                      vui_timing_info_present_flag;
    uint32                    vui_num_units_in_tick;
    uint32                    vui_time_scale;
    bool                      vui_poc_proportional_to_timing_flag;
    uint32                    vui_num_ticks_poc_diff_one_minus1;
    mmlib_enc_hevc_hrd_param* p_hrd_param;                             /**< If NULL, hrd_parameters() is not coded. */
    bool                      bitstream_restriction_flag;
    bool                      tiles_fixed_structure_flag;
    bool                      motion_vectors_over_pic_boundaries_flag;
    bool                      restricted_ref_pic_lists_flag;
    uint32                    min_spatial_segmentation_idc;
    uint32                    max_bytes_per_pic_denom;
    uint32                    max_bits_per_min_cu_denom;
    uint32                    log2_max_mv_length_horizontal;
    uint32                    log2_max_mv_length_vertical;
} mmlib_enc_hevc_vui_param;

typedef struct _mmlib_enc_hevc_pps_param
{
    uint32 pps_pic_parameter_set_id;
    uint32 pps_seq_parameter_set_id;
    bool   dependent_slice_segments_enabled_flag;
    bool   output_flag_present_flag;
    uint32 num_extra_slice_header_bits;
    bool   cabac_init_present_flag;
    uint32 num_ref_idx_l0_default_active_minus1;
    uint32 num_ref_idx_l1_default_active_minus1;
    bool   constrained_intra_pred_flag;
    bool   transform_skip_enabled_flag;
    bool   cu_qp_delta_enabled_flag;
    uint32 diff_cu_qp_delta_depth;
    int32  pps_cb_qp_offset;
    int32  pps_cr_qp_offset;
    bool   pps_slice_chroma_qp_offsets_present_flag;
    bool   transquant_bypass_enabled_flag;
    bool   pps_loop_filter_across_slices_enabled_flag;
    bool   deblocking_filter_control_present_flag;
    bool   deblocking_filter_override_enabled_flag;
    bool   pps_deblocking_filter_disabled_flag;
    int32  pps_beta_offset_div2;
    int32  pps_tc_offset_div2;
    bool   lists_modification_present_flag;
    uint32 log2_parallel_merge_level_minus2;
} mmlib_enc_hevc_pps_param;

typedef struct _mmlib_enc_hevc_create_encoder_input
{
    mmlib_enc_hevc_session_context_param* p_session_context_param;
} mmlib_enc_hevc_create_encoder_input;

typedef struct _mmlib_enc_hevc_create_encoder_output
{
    mmlib_handle encoder_obj;
    uint32       max_cmd_data_size;
    uint32       max_num_patching_entries;
} mmlib_enc_hevc_create_encoder_output;

typedef struct _mmlib_enc_hevc_code_header_input
{
    mmlib_enc_hevc_header header_type;
    union
    {
        mmlib_enc_hevc_aud_param* p_aud_param;
        mmlib_enc_hevc_vps_param* p_vps_param;
        struct
        {
            mmlib_enc_hevc_sps_param* p_sps_param;
            mmlib_enc_hevc_vui_param* p_vui_param; /**< Optional, can be null if VUI is not needed. */
        } sps;
        mmlib_enc_hevc_pps_param* p_pps_param;
    };
} mmlib_enc_hevc_code_header_input;

typedef struct _mmlib_enc_hevc_code_header_output
{
    void*  p_header_buffer;  /**< Pointer to the buffer to receive the coded header. */
    uint32 header_data_size; /**< In: The size of p_header_buffer if p_header_buffer is not NULL.
                              *   Out: If p_header_buffer is not NULL, the size of generated header data in p_header_buffer.
                              *        If p_header_buffer is NULL, the max header data size in bytes. */
} mmlib_enc_hevc_code_header_output;

typedef struct _mmlib_enc_hevc_build_rate_quality_init_command_input
{
    bool                                   initialize;                         /**< If true, the initialize IB package will be sent to firmware with this submission. */
    uint32                                 picture_width;                      /**< Picture width. */
    uint32                                 picture_height;                     /**< Picture height. */
    uint32                                 pic_width_in_luma_samples;          /**< Must meet mmlib_enc_hevc_caps.picture_width_alignment requirement */
    uint32                                 pic_height_in_luma_samples;         /**< Must meet mmlib_enc_hevc_caps.picture_height_alignment requirement */
    mmlib_enc_speed_quality_preset         speed_quality_preset;               /**< Quality preset. */
    mmlib_enc_rate_quality_control_config* p_rate_quality_control_config;      /**< Rate quality control configuration. */
    mmlib_handle                           encode_software_context_buffer_obj; /**< the buffer to store encode software context. */
    mmlib_handle                           session_level_metadata_buffer_obj;  /**< the buffer to store the session level metadata. */
    uint32                                 max_num_temporal_layers;            /**< Maximum number of temporal layers. */
    uint32                                 max_num_slice_outputs;              /**< Maximum number of slice outputs. Set to 1 for frame output. */
    bool                                   enable_slice_info_feedback;         /**< Enable slice-level feedback in subregion buffer. Requires hardware support (check GetSupportedSubregionBufferModes()). Typically enabled for D3D12 clients but available to all APIs if hardware supports it. */
} mmlib_enc_hevc_build_rate_quality_init_command_input;

typedef struct _mmlib_enc_hevc_build_rate_quality_init_command_output
{
    void*  p_cmd_buffer;  /**< in/out: Pointer to command buffer to receive generated commands.
                           *           The buffer size must be greater than or equal to mmlib_enc_hevc_create_encoder_output.max_cmd_data_size. */
    uint32 cmd_data_size; /**< The size of command data in p_cmd_buffer. */
} mmlib_enc_hevc_build_rate_quality_init_command_output;

typedef struct _mmlib_enc_hevc_reference_picture_info
{
    mmlib_handle                reference_picture_obj;           /**< the handle to the reference picture. not used in partition mode. */
    uint32                      reference_picture_index;         /**< valid in partition mode. The index to the partition storing the reference picture. */
    mmlib_handle                frame_level_metadata_buffer_obj; /**< the buffer to store the frame level metadata associated with current reference picture. */
    mmlib_enc_hevc_picture_type picture_type;                    /**< picture type. */
    bool                        is_long_term;                    /**< This picture was marked as long-term. */
    uint32                      picture_order_cnt;               /**< The absolute picture order count (i.e. PicOrderCntVal in the H.265 spec) */
} mmlib_enc_hevc_reference_picture_info;

typedef struct _mmlib_enc_hevc_encode_param
{
    uint32                                   task_id;                                              /**< an ID to identify current encode task. This task ID will be returned in the feedback. This can be ignored if feedback parsing is not needed. */
    bool                                     initialize;                                           /**< If true, the initialize IB package will be sent to firmware with this submission. */
    uint32                                   picture_width;                                        /**< Picture width. */
    uint32                                   picture_height;                                       /**< Picture height. */
    uint32                                   pic_width_in_luma_samples;                            /**< Must meet mmlib_enc_hevc_caps.picture_width_alignment requirement */
    uint32                                   pic_height_in_luma_samples;                           /**< Must meet mmlib_enc_hevc_caps.picture_height_alignment requirement */
    mmlib_enc_hevc_picture_type              picture_type;                                         /**< Picture type. */
    mmlib_enc_hevc_slice_control_mode        slice_control_mode;                                   /**< Slice control mode. */
    uint32                                   slice_size;                                           /**< Slice size. */
    uint32                                   slice_segment_size;                                   /**< Slice segment size. */
    uint32                                   num_slice_segments;                                   /**< Number of slice segments in the frame, used in variable CTB mode. */
    mmlib_enc_hevc_slice_segment_info        slice_segment_info[MMLIB_ENC_MAX_NUM_SLICES];         /**< Slice segment information, used in variable CTB mode. */
    mmlib_enc_speed_quality_preset           speed_quality_preset;                                 /**< Quality preset. */
    uint32                                   encode_latency;                                       /**< encode latency expectation in us; 0: no latency requirement */

    mmlib_enc_color_format_conversion_param* p_color_format_conversion_param;                      /**< color format conversion parameters. Can be null if color format conversion is not needed. */

    mmlib_enc_rate_quality_control_config*   p_rate_quality_control_config;                        /**< Rate quality control configuration. If NULL, configuration is ignored. */

    mmlib_handle                             bitstream_buffer_obj;                                 /**< the buffer to return the generated bitstream */
    uint32                                   bitstream_buffer_size;                                /**< allocated size in bytes of bitstream_buffer_obj. Used to bound the HW bitstream output; if 0, the size is derived internally. */
    mmlib_handle                             feedback_buffer_obj;                                  /**< the buffer to return the feedback from encoding */
    mmlib_handle                             encode_software_context_buffer_obj;                   /**< the buffer to store encode software context. */
    mmlib_handle                             session_level_metadata_buffer_obj;                    /**< the buffer to store the session level metadata. */
    mmlib_handle                             session_level_encode_context_buffer_obj;              /**< the buffer to store the encode context. */

    mmlib_handle                             input_picture_handle;                                 /**< Handle of input picture. */
    mmlib_handle                             reconstructed_picture_dump_handle;                    /**< Handle of the picture to dump the reconstructed picture to. If NULL, no dump is done. */
    mmlib_handle                             qp_map_dump_handle;                                   /**< Handle of the picture to dump the block QPs to. If NULL, no dump is done. */
    mmlib_handle                             reference_picture_handle;                             /**< Handle of the picture to inject as the reference picture. If NULL, reference picture injection is disabled. */

    mmlib_handle                             qp_map_handle;                                        /**< Handle of QP map. */
    mmlib_enc_qp_map_type                    qp_map_type;                                          /**< QP map type. */

    mmlib_handle                             search_center_map_buffer_obj;                         /**< Buffer providing search center map. If NULL, search center map is disabled. */
    uint32                                   search_center_map_buffer_size;                        /**< Size of search center map buffer. */

    uint32                                   hint_block_width;                                     /**< Hint block width for motion vector hint buffer layout. */
    uint32                                   hint_block_height;                                    /**< Hint block height for motion vector hint buffer layout. */
    uint32                                   hint_z_scan_order;                                    /**< Hint z-scan order for motion vector hint buffer layout. */

    mmlib_enc_intra_refresh_mode             intra_refresh_mode;                                   /**< IntraRefresh mode. */
    uint32                                   intra_refresh_offset;                                 /**< IntraRefresh offset. */
    uint32                                   intra_refresh_size;                                   /**< IntraRefresh size. */
    uint32                                   encode_statistics_types;                              /**< Bitmap of encode statistics types to be collected. */
    mmlib_handle                             encode_statistics_handle;                             /**< Buffer to hold the encode statistics. */

    uint32                                   num_list0_reference_pictures;                         /**< number of pictures in p_list0_reference_pictures array. */
    mmlib_enc_hevc_reference_picture_info**  pp_list0_reference_pictures;                          /**< pointing to array of pointers to structures of list0 reference pictures. */
    uint32                                   num_list1_reference_pictures;                         /**< number of pictures in p_list1_reference_pictures array. */
    mmlib_enc_hevc_reference_picture_info**  pp_list1_reference_pictures;                          /**< pointing to array of pointers to structure of list1 reference pictures. */
    mmlib_handle                             reconstructed_picture_obj;                            /**< not used in partition mode. Handle to the reconstructed picture object. */
    mmlib_handle                             reconstructed_picture_metadata_buffer_obj;            /**< not used in partition mode. The buffer to store the frame level metadata associated with reconstructed picture. */
    uint32                                   reconstructed_picture_index;                          /**< valid in partition mode. The index to the partition storing the reconstructed picture. */

    mmlib_enc_hevc_reference_picture_info**  pp_list0_reference_pictures_first_pass;               /**< pointing to array of pointers to structures of list0 reference pictures for first pass encode in two-pass encode modes. Not used in partition mode. */
    mmlib_enc_hevc_reference_picture_info**  pp_list1_reference_pictures_first_pass;               /**< pointing to array of pointers to structure of list1 reference pictures for first pass encode in two-pass encode modes. Not used in partition mode. */
    mmlib_handle                             reconstructed_picture_first_pass_obj;                 /**< handle to the reconstructed picture object for first pass encode in two-pass mode. Not used in partition mode. */
    mmlib_handle                             reconstructed_picture_metadata_buffer_first_pass_obj; /**< not used in partition mode. The buffer to store the frame level metadata associated with reconstructed picture in first pass encode. */

    bool                                     is_reference_flag;                                    /**< flag indicating if current frame is used as reference frame. */
    bool                                     is_long_term_reference;                               /**< flag indicating if current frame is used as long term reference frame. */

    mmlib_handle                             query_buffer_handle;                                  /**< handle of query buffer to support parsing of Vulkan query. If null, parsing is skipped. */
    uint32                                   max_num_temporal_layers;                              /**< Maximum number of temporal layers. */
    mmlib_enc_motion_estimation_precision    motion_estimation_precision;                          /**< Motion estimation precision. */
    uint32                                   max_num_slice_outputs;                                /**< Maximum number of slice outputs. Set to 1 for frame output. */

    bool                                     enable_slice_info_feedback;                           /**< Enable slice-level feedback in subregion buffer. Requires hardware support (check GetSupportedSubregionBufferModes()). Typically enabled for D3D12 clients but available to all APIs if hardware supports it. */
} mmlib_enc_hevc_encode_param;

typedef struct _mmlib_enc_hevc_slice_header_param
{
    mmlib_enc_hevc_nal_type                nal_type;
    uint32                                 temporal_id;                                                         /**< Temporal layer index. */
    uint32                                 slice_pic_parameter_set_id;                                          /**< PPS id referenced by this slice header (H.265 §7.3.6.1). */
    bool                                   no_output_of_prior_pics_flag;
    bool                                   is_reference_flag;                                                   /**< Flag indicates if current frame is a reference frame. */
    bool                                   discardable_flag;                                                    /**< Flag indicates if current frame is discardable. */
    bool                                   pic_output_flag;
    uint32                                 pic_order_cnt_val;
    bool                                   short_term_ref_pic_set_sps_flag;
    mmlib_enc_hevc_short_term_ref_pic_set* p_short_term_ref_pic_set;                                            /**< Valid only when short_term_ref_pic_set_sps_flag is false. */
    uint32                                 short_term_ref_pic_set_idx;
    uint32                                 num_long_term_sps;
    uint32                                 num_long_term_pics;
    uint32                                 lt_idx_sps[MMLIB_ENC_HEVC_MAX_NUM_LONG_TERM_REF_PICS_SPS];           /**< Contains num_long_term_sps indices to SPS long term reference */
    uint32                                 poc_lsb_lt[MMLIB_ENC_HEVC_MAX_NUM_LTR_PICS];                         /**< Contains num_long_term_pics POC LSB of long term reference */
    bool                                   used_by_curr_pic_lt_flag[MMLIB_ENC_HEVC_MAX_NUM_LTR_PICS];           /**< Contains num_long_term_pics flags indicating if long term reference is used by curr pic */
    bool                                   delta_poc_msb_present_flag[MMLIB_ENC_HEVC_MAX_NUM_LONG_TERM_REF_PICS_SPS + MMLIB_ENC_HEVC_MAX_NUM_DELTA_POCS]; /**< Contains num_long_term_sps + num_long_term_pics flags indicating if delta_poc_msb_cycle_lt is present */
    uint32                                 delta_poc_msb_cycle_lt[MMLIB_ENC_HEVC_MAX_NUM_LONG_TERM_REF_PICS_SPS + MMLIB_ENC_HEVC_MAX_NUM_DELTA_POCS];     /**< Contains num_long_term_sps + num_long_term_pics delta POC */
    bool                                   sao_disabled;                                                        /**< Indicates if SAO is disabled. */
    bool                                   num_ref_idx_active_override_flag;
    uint32                                 num_ref_idx_l0_active_minus1;
    uint32                                 num_ref_idx_l1_active_minus1;
    bool                                   ref_pic_list_modification_flag_l0;
    uint32                                 reference_list0_modifications[MMLIB_ENC_MAX_NUM_REFERENCE_PICTURES];
    bool                                   ref_pic_list_modification_flag_l1;
    uint32                                 reference_list1_modifications[MMLIB_ENC_MAX_NUM_REFERENCE_PICTURES];
    bool                                   cabac_init_flag;                                                     /**< CABAC init flag. */
    int32                                  cb_qp_offset;                                                        /**< Corresponds to slice_cb_qp_offset in spec. */
    int32                                  cr_qp_offset;                                                        /**< Corresponds to slice_cr_qp_offset in spec. */
    bool                                   deblocking_filter_override_flag;
    bool                                   deblocking_filter_disabled;                                          /**< Indicates if deblocking filter is disabled. */
    int32                                  beta_offset_div2;                                                    /**< Corresponds to slice_beta_offset_div2 in spec */
    int32                                  tc_offset_div2;                                                      /**< Corresponds to slice_tc_offset_div2 in spec */
    bool                                   loop_filter_across_slices_enabled;                                   /**< Indicates if loop filter across slices is enabled. */
    bool                                   slice_temporal_mvp_enabled_flag;
} mmlib_enc_hevc_slice_header_param;

typedef struct _mmlib_enc_hevc_sei_mastering_display_colour_volume_param
{
    uint32 display_primaries_x[MMLIB_ENC_NUM_COLOUR_PRIMARIES]; /**< display_primaries_x syntax related to green, blue, and red colour primaries */
    uint32 display_primaries_y[MMLIB_ENC_NUM_COLOUR_PRIMARIES]; /**< display_primaries_y syntax related to green, blue, and red colour primaries */
    uint32 white_point_x;                                       /**< white_point_x syntax */
    uint32 white_point_y;                                       /**< white_point_y syntax */
    uint32 max_display_mastering_luminance;                     /**< max_display_mastering_luminance syntax */
    uint32 min_display_mastering_luminance;                     /**< min_display_mastering_luminance syntax */
} mmlib_enc_hevc_sei_mastering_display_colour_volume_param;

typedef struct _mmlib_enc_hevc_sei_content_light_level_param
{
    uint32 max_content_light_level;     /**< max_content_light_level syntax */
    uint32 max_pic_average_light_level; /**< max_pic_average_light_level syntax */
} mmlib_enc_hevc_sei_content_light_level_param;

typedef struct _mmlib_enc_hevc_build_encode_command_input
{
    mmlib_enc_hevc_encode_param*                              p_encode_param;
    mmlib_enc_hevc_slice_header_param*                        p_slice_header_param;
    mmlib_enc_hevc_sei_mastering_display_colour_volume_param* p_sei_mdcv_param;      /**< Optional, can be null */
    mmlib_enc_hevc_sei_content_light_level_param*             p_sei_cll_param;       /**< Optional, can be null */
    mmlib_enc_hevc_vps_param*                                 p_vps_param;
    mmlib_enc_hevc_sps_param*                                 p_sps_param;
    mmlib_enc_hevc_pps_param*                                 p_pps_param;
    mmlib_handle                                              p_pre_frame_nalus;     /**< Pointer to pre-frame NALUs data. If NULL, no pre-frame NALUs are added. */
    uint32                                                    pre_frame_nalus_size;  /**< Size of pre-frame NALUs data. */
    mmlib_handle                                              p_post_frame_nalus;    /**< Pointer to post-frame NALUs data. If NULL, no post-frame NALUs are added. */
    uint32                                                    post_frame_nalus_size; /**< Size of post-frame NALUs data. */
} mmlib_enc_hevc_build_encode_command_input;

typedef struct _mmlib_enc_hevc_build_encode_command_output
{
    void*  p_cmd_buffer;       /**< in/out: Pointer to command buffer to receive generated commands.
                                *           The buffer size must be greater than or equal to mmlib_enc_hevc_create_encoder_output.max_cmd_data_size. */
    uint32 cmd_data_size;      /**< The size of command data in p_cmd_buffer. */

                               /**< Header sizes in bytes. If the header is not present, the size is 0. */
    uint32 aud_data_size;      /**< The size of AUD header. */
    uint32 vps_data_size;      /**< The size of VPS header. */
    uint32 sps_data_size;      /**< The size of SPS header. */
    uint32 pps_data_size;      /**< The size of PPS header. */
    uint32 sei_mdcv_data_size; /**< The size of Mastering Display Colour Volume SEI header. */
    uint32 sei_cll_data_size;  /**< The size of Content Light Level SEI header. */
} mmlib_enc_hevc_build_encode_command_output;

typedef struct _mmlib_enc_hevc_read_feedback_input
{
    const mmlib_hw_info* p_hw_info;           /**< Hardware info for hardware version routing */
    void*                p_feedback_buffer;   /**< Pointer to feedback buffer */
    uint32               feedback_index;      /**< Index of feedback slot to read */
    uint32               num_feedback_slots;  /**< Number of feedback slots in buffer (1 for linear mode, >1 for multislot mode) */
    uint32               feedback_slot_size;  /**< Size of each feedback slot in bytes (from caps query feedback_buffer_size). Required for multislot mode, can be 0 for linear mode. */
} mmlib_enc_hevc_read_feedback_input;

typedef struct _mmlib_enc_hevc_read_feedback_output
{
    uint32                    task_id;
    mmlib_enc_feedback_status status;
    bool                      is_first;
    bool                      is_last;
    uint32                    bitstream_offset;
    uint32                    bitstream_size;
    uint32                    filler_data_size;
    bool                      truncated;            /**< True if the generated bitstream exceeded bitstream_buffer_size and was truncated by the HW/FW. bitstream_size reflects the truncated (written) size. */
} mmlib_enc_hevc_read_feedback_output;


/* ***************** AV1 Function Parameter Defines ***************************** */

typedef struct _mmlib_enc_av1_caps
{
    bool                             require_partitioned_dpb;                                          /**< if true, the reference/reconstructed pictures are in partition mode (partitions in single memory allocation). */
    bool                             require_opaque_reference_format;                                  /**< If true, reference/reconstructed picture is in opague format. Otherwise, support standard swizzle */
    uint32                           software_context_buffer_size;                                     /**< The size of software context buffer. */
    uint32                           min_bitstream_buffer_address_alignment;                           /**< Minimum bitstream buffer address alignment. */
    uint32                           min_bitstream_buffer_size_alignment;                              /**< Minimum bitstream buffer size alignment. */
    uint32                           feedback_buffer_size;                                             /**< The size of feedback buffer(MaxEncoderOutputMetadataBufferSize). */
    uint32                           feedback_buffer_address_alignment;                                /**< Address alignment for feedback buffer. */
    uint32                           picture_width_alignment;                                          /**< Alignment for picture width. */
    uint32                           picture_height_alignment;                                         /**< Alignment for picture height. */
    uint32                           min_picture_width;                                                /**< Minimum picture width */
    uint32                           min_picture_height;                                               /**< Minimum picture height. */
    uint32                           max_picture_width;                                                /**< Maximum picture width. */
    uint32                           max_picture_height;                                               /**< Maximum picture height. */
    uint32                           supported_profiles;                                               /**< Bitmap of all supported profiles defined in enum mmlib_enc_av1_profile */
    uint32                           supported_tiers;                                                  /**< Bitmap of all supported tiers defined in enum mmlib_enc_av1_tiers */
    mmlib_enc_av1_level              max_supported_level;                                              /**< maximum supported level */
    bool                             support_chroma_delta_q;
    uint32                           max_num_references;                                               /**< Indicates how many reference frames can be used for inter prediction. */
    uint32                           quality_level_count;                                              /**< Number of quality v.s.speed levels */
    uint32                           supported_rate_control_methods;                                   /**< Bitmap of all supported modes of enum mmlib_enc_rate_control_method. */
    uint32                           max_num_temporal_layers;                                          /**< Maximum number of temporal layers supported. */
    uint32                           supported_qp_map_types;                                           /**< Bitmap of all supported types of QP map defined in enum mmlib_enc_qp_map_type. */
    mmlib_enc_qp_map_format          qp_map_format;                                                    /**< QP map format. */
    bool                             support_preencode;                                                /**< is two-pass encode supported? */
    bool                             support_two_pass_search_center_mode;                              /**< is two-pass search center mode supported? */
    uint32                           supported_color_format_conversions;                               /**< The pairs of supported input color format and output color format of enum mmlib_enc_color_format_conversion. */
    uint32                           max_mb_throughput;                                                /**< Maximum number of MBs per second. MB=16x16. */
    uint32                           supported_vbaq_modes;                                             /**< Bitmap of all supported modes of enum mmlib_enc_vbaq_mode */
    bool                             support_fw_based_qvbr;                                            /**< Flag to indicate if FW based QVBR is supported. */
    bool                             support_block_qp_dump;                                            /**< Flag to indicate if block QP dump is supported. */
    uint32                           supported_encode_statistics_types;                                /**< Bitmap of all supported encode statistics type. */

    uint32                           max_bit_rate;                                                     /**< Maximum bit rate supported. TODO:: Need to confirm if really need it */
    uint32                           supported_intra_refresh_modes;                                    /**< Bitmap of all supported intra-refresh modes */

    uint32                           supported_tile_config_methods;                                    /**< Bitmap of all supported tile configuration methods. */
    uint32                           max_tile_columns;                                                 /**< Maximum number of tile columns. */
    uint32                           max_tile_rows;                                                    /**< Maximum number of tile rows. */
    uint32                           min_tile_width;                                                   /**< Minimum tile width in SBs */
    uint32                           min_tile_height;                                                  /**< Minimum tile height in SBs */
    bool                             support_tile_output;                                              /**< Flag to indicate if tile output is supported. */
    bool                             support_compound;                                                 /**< Flag to indicate if compound reference is supported. */
    bool                             support_multi_instance_encode;                                    /**< Flag to indicate if multi-instance encode is supported. */
    bool                             support_reconstructed_picture_dump;                               /**< Flag to indicate if reconstructed picture dump is supported. */
    mmlib_enc_search_center_map_type search_center_map_type;                                           /**< Supported search center map type. */
    bool                             support_intra_bc;                                                 /**< Flag to indicate if intra BC is supported. */
    bool                             support_intra_bc_map;                                             /**< Flag to indicate if intra BC hint map is supported. */
    bool                             support_compound_disabled_multi_ref;                              /**< Flag to indicate if multiple references are supported without compound mode. */
    bool                             require_preprocess;                                               /**< Flag to indicate if preprocess is required. */
    uint32                           sb_size;                                                          /**< Superblock size in pixels. */
    uint32                           supported_picture_formats;                                        /**< Bitmap of all supported picture formats defined in enum mmlib_enc_picture_format */
    uint32                           supported_bitdepth;                                               /**< Bitmap of (1 << bit_depth) for all supported bit depths defined in enum mmlib_bit_depth */
    bool                             supported_chroma_subsampling[MMLIB_YUV_NUM_SUB_SAMPLE];           /**< Flags to indicate if specific chroma subsampling is supported. */
    bool                             support_tiled_input;                                              /**< Flag to indicate if tiled input is supported. */
    uint32                           supported_subregion_layout_modes;                                 /**< Bitmap of all supported subregion layout modes defined in enum mmlib_enc_subregion_layout_mode. */
    uint32                           supported_tx_modes[4];                                            /**< Bitmap of all supported tx modes (mmlib_enc_av1_tx_mode) per frame type, indexed by first 4 of mmlib_enc_av1_frame_type. */
    bool                             support_ref_frame_mvs;                                            /**< Flag to indicate if use_ref_frame_mvs (reference frame motion vectors) is supported. */
    bool                             support_initial_qp;                                               /**< Flag to indicate if initial QP is supported. */
    uint32                           supported_interpolation_filters;                                  /**< Bitmap of all supported interpolation filters defined in enum mmlib_enc_av1_interpolation_filter_caps. */
    bool                             support_qp_map_int8_input;                                        /**< Flag to indicate if a QP map of one signed 8-bit integer q-index delta/value per block (linear 1-byte-per-pixel image) is accepted besides qp_map_format. */
    uint32                           qp_map_block_size;                                                /**< Side in pixels of the square block each QP map value covers. 0: the codec's own block (16x16 MB, CTB or superblock). */
} mmlib_enc_av1_caps;

typedef struct _mmlib_enc_av1_query_tile_configuration_input
{
    uint32 picture_width;
    uint32 picture_height;
    uint32 num_tile_cols;
    uint32 num_tile_rows;
} mmlib_enc_av1_query_tile_configuration_input;

typedef struct _mmlib_enc_av1_query_tile_configuration_output
{
    uint32 min_tile_rows;          /**< Minimum number of horizontal partitions */
    uint32 max_tile_rows;
    uint32 min_tile_cols;          /**< Minimum number of vertical partitions. */
    uint32 max_tile_cols;
    uint32 min_tile_width;         /**< Minimum width of any tile, in superblock units. */
    uint32 max_tile_width;
    uint32 min_tile_area;          /**< Minimum dimension of any tile, in superblock units. */
    uint32 max_tile_area;
    uint32 tile_size_bytes_minus1; /**< Specifies the number of bytes needed to code each tile size(tile_size_bytes_minus_1) */
} mmlib_enc_av1_query_tile_configuration_output;

typedef struct _mmlib_enc_av1_session_context_param
{
    mmlib_enc_usage              usage;                              /**< Usage */
    bool                         enable_preencode;                   /**< Enable pre-encoding. */
    bool                         enable_preencode_chroma;            /**< Flag indicates if preencode chroma is enabled. */
    bool                         enable_two_pass_search_center_mode; /**< Enable two-pass search center encode mode. */
    bool                         enable_tile_obu;                    /**< Enable tile OBU. */
    uint32                       max_frame_width;                    /**< Session maximum frame width in pixels. */
    uint32                       max_frame_height;                   /**< Session maximum frame height in pixels. */
    bool                         enable_alignment_wa;                /**< Flag to indicate if special alignment work around for 1080 is needed. */
    mmlib_video_subsample        chroma_subsampling;                 /**< Chroma subsampling. */
    mmlib_bit_depth              bit_depth;                          /**< Bit depth. */
} mmlib_enc_av1_session_context_param;

typedef struct _mmlib_enc_av1_timing_info
{
    uint32 num_units_in_display_tick;
    uint32 time_scale;
    bool   equal_picture_interval;
    uint32 num_ticks_per_picture_minus1;
} mmlib_enc_av1_timing_info;

typedef struct _mmlib_enc_av1_decoder_model_info
{
    uint32 buffer_delay_length_minus1;
    uint32 buffer_removal_time_length_minus1;
    uint32 frame_presentation_time_length_minus1;
    uint32 num_units_in_decoding_tick;
} mmlib_enc_av1_decoder_model_info;

typedef struct _mmlib_enc_av1_operating_point_info
{
    uint32              operating_point_idc;
    mmlib_enc_av1_level level;
    mmlib_enc_av1_tier  tier;
    bool                decoder_model_present_for_this_op;
    uint32              decoder_buffer_delay;
    uint32              encoder_buffer_delay;
    bool                low_delay_mode_flag;
    bool                initial_display_delay_present_for_this_op;
    uint32              initial_display_delay_minus1;
} mmlib_enc_av1_operating_point_info;

typedef struct _mmlib_enc_av1_sequence_header_param
{
    mmlib_enc_av1_profile                    profile;
    bool                                     still_picture;
    bool                                     reduced_still_picture_header;
    mmlib_enc_av1_timing_info*               p_timing_info;                     /**< If NULL, timing_info() is not coded. */
    mmlib_enc_av1_decoder_model_info*        p_decoder_model_info;              /**< If NULL, decoder_model_info() is not coded. */
    uint32                                   operating_point_count;
    mmlib_enc_av1_operating_point_info*      p_operating_points;
    uint32                                   frame_width_bits_minus1;
    uint32                                   frame_height_bits_minus1;
    uint32                                   max_frame_width_minus1;
    uint32                                   max_frame_height_minus1;
    bool                                     frame_id_numbers_present_flag;
    uint32                                   delta_frame_id_length_minus2;
    uint32                                   additional_frame_id_length_minus1;
    bool                                     use_128x128_superblock;
    bool                                     enable_filter_intra;
    bool                                     enable_intra_edge_filter;
    bool                                     enable_interintra_compound;
    bool                                     enable_masked_compound;
    bool                                     enable_warped_motion;
    bool                                     enable_dual_filter;
    bool                                     enable_order_hint;
    bool                                     enable_jnt_comp;
    bool                                     enable_ref_frame_mvs;
    mmlib_enc_av1_force_screen_content_tools force_screen_content_tools;
    mmlib_enc_av1_force_integer_mv           force_integer_mv;
    uint32                                   order_hint_bits_minus1;
    bool                                     enable_super_res;
    bool                                     enable_cdef;
    bool                                     enable_restoration;
    mmlib_video_subsample                    chroma_subsampling;
    mmlib_bit_depth                          bit_depth;

    /* color config */
    bool                                     code_color_descriptions;           /**< next 3 fields are valid only if code_color_descriptions is true */
    uint32                                   color_primaries;
    uint32                                   transfer_characteristics;
    uint32                                   matrix_coefficients;
    uint32                                   color_range;
    uint32                                   chroma_sample_position;
    bool                                     separate_uv_delta_q;
} mmlib_enc_av1_sequence_header_param;
/* change name according to style mmlib_av1 */

typedef enum _mmlib_enc_av1_metadata_config_mode
{
    MMLIB_ENC_AV1_METADATA_CONFIG_MODE_DISABLE = 0,
    MMLIB_ENC_AV1_METADATA_CONFIG_MODE_ENABLE  = 1
} mmlib_enc_av1_metadata_config_mode;

typedef struct _mmlib_enc_av1_hdr_mastering_display_colour_volume_param
{
    mmlib_enc_av1_metadata_config_mode mdcv_config_mode;                                       /**< mastering display colour volume config mode */
    uint32                             primary_chromaticity_x[MMLIB_ENC_NUM_COLOUR_PRIMARIES]; /**< primary_chromaticity_x syntax related to green, blue,and red colour primaries */
    uint32                             primary_chromaticity_y[MMLIB_ENC_NUM_COLOUR_PRIMARIES]; /**< primary_chromaticity_y syntax related to green, blue,and red colour primaries */
    uint32                             white_point_chromaticity_x;                             /**< white_point_chromaticity_x syntax */
    uint32                             white_point_chromaticity_y;                             /**< white_point_chromaticity_x syntax */
    uint32                             luminance_max;                                          /**< luminance_max syntax */
    uint32                             luminance_min;                                          /**< luminance_min syntax */
} mmlib_enc_av1_hdr_mastering_display_colour_volume_param;

typedef struct _mmlib_enc_av1_hdr_content_light_level_param
{
    mmlib_enc_av1_metadata_config_mode cll_config_mode;               /**< content light level config mode */
    uint32                             max_content_light_level;       /**< max_cll syntax */
    uint32                             max_frame_average_light_level; /**< max_fall syntax */
} mmlib_enc_av1_hdr_content_light_level_param;

typedef struct _mmlib_enc_av1_metadata_param
{
    mmlib_enc_av1_hdr_mastering_display_colour_volume_param mdcv_param; /**< mastering display colour volume param */
    mmlib_enc_av1_hdr_content_light_level_param             cll_param;  /**< content light level param */
} mmlib_enc_av1_metadata_param;

typedef struct _mmlib_enc_av1_create_encoder_input
{
    mmlib_enc_av1_session_context_param* p_session_context_param;
} mmlib_enc_av1_create_encoder_input;

typedef struct _mmlib_enc_av1_create_encoder_output
{
    mmlib_handle encoder_obj;
    uint32       max_cmd_data_size;
    uint32       max_num_patching_entries;
} mmlib_enc_av1_create_encoder_output;

typedef struct _mmlib_enc_av1_code_header_input
{
    mmlib_enc_av1_header                 header_type;
    mmlib_enc_av1_sequence_header_param* p_sequence_header_param;
    mmlib_enc_av1_metadata_param*        p_metadata_param;        /**< metadata parameters. Can be null if it is not needed. */
} mmlib_enc_av1_code_header_input;

typedef struct _mmlib_enc_av1_code_header_output
{
    void*  p_header_buffer;  /**< Pointer to the buffer to receive the coded header. */
    uint32 header_data_size; /**< In: The size of p_header_buffer if p_header_buffer is not NULL.
                              *   Out: If p_header_buffer is not NULL, the size of generated header data in p_header_buffer.
                              *        If p_header_buffer is NULL, the max header data size in bytes. */
} mmlib_enc_av1_code_header_output;

typedef struct _mmlib_enc_av1_build_rate_quality_init_command_input
{
    bool                                   initialize;                         /**< If true, the initialize IB package will be sent to firmware with this submission. */
    uint32                                 frame_width;                        /**< Frame width in pixels. */
    uint32                                 frame_height;                       /**< Frame height in pixels. */
    mmlib_enc_speed_quality_preset         speed_quality_preset;               /**< Quality preset. */
    mmlib_enc_rate_quality_control_config* p_rate_quality_control_config;      /**< Rate quality control configuration. */
    mmlib_handle                           encode_software_context_buffer_obj; /**< the buffer to store encode software context. */
    mmlib_handle                           session_level_metadata_buffer_obj;  /**< the buffer to store the session level metadata. */
    uint32                                 max_num_temporal_layers;            /**< Maximum number of temporal layers. */
    uint32                                 max_num_tile_outputs;               /**< Maximum number of tile outputs. */
} mmlib_enc_av1_build_rate_quality_init_command_input;

typedef struct _mmlib_enc_av1_build_rate_quality_init_command_output
{
    void*  p_cmd_buffer;  /**< in/out: Pointer to command buffer to receive generated commands.
                           *           The buffer size must be greater than or equal to mmlib_enc_av1_create_encoder_output.max_cmd_data_size. */
    uint32 cmd_data_size; /**< The size of command data in p_cmd_buffer. */
} mmlib_enc_av1_build_rate_quality_init_command_output;

typedef struct _mmlib_enc_av1_reference_frame_info
{
    mmlib_handle             reference_picture_obj;           /**< the handle to the reference picture. not used in partition mode. */
    uint32                   reference_picture_index;         /**< valid in partition mode. The index to the partition storing the reference picture. */
    mmlib_handle             frame_level_metadata_buffer_obj; /**< the buffer to store the frame level metadata associated with current reference picture. */
    mmlib_enc_av1_frame_type frame_type;                      /**< frame type. */
    uint32                   frame_id;                        /**< The frame_id */
    uint32                   order_hint;                      /**< The OrderHint */
} mmlib_enc_av1_reference_frame_info;

typedef struct _mmlib_enc_av1_encode_param
{
    uint32                                   task_id;                                                  /**< an ID to identify current encode task. This task ID will be returned in the feedback. This can be ignored if feedback parsing is not needed. */
    bool                                     initialize;                                               /**< If true, the initialize IB package will be sent to firmware with this submission. */
    uint32                                   frame_width;                                              /**< Frame width in pixels. */
    uint32                                   frame_height;                                             /**< Frame height in pixels. */
    uint32                                   temporal_layer_index;                                     /**< Temporal layer index. */
    bool                                     enable_palette_encoding;
    bool                                     enable_screen_content_auto_detection;
    uint32                                   screen_content_frame_perc_threshold;
    uint32                                   num_tile_cols;                                            /**< number of vertical partitions */
    uint32                                   num_tile_rows;                                            /**< number of horizontal partitions */
    uint32                                   context_update_tile_id;                                   /**< specifies which tile to use for the CDF update */
    mmlib_enc_speed_quality_preset           speed_quality_preset;                                     /**< Quality preset. */
    uint32                                   encode_latency;                                           /**< encode latency expectation in us; 0: no latency requirement */

    mmlib_enc_color_format_conversion_param* p_color_format_conversion_param;                          /**< color format conversion parameters. Can be null if color format conversion is not needed. */

    mmlib_enc_rate_quality_control_config*   p_rate_quality_control_config;                            /**< Rate quality control configuration. If NULL, configuration is ignored. */

    mmlib_handle                             bitstream_buffer_obj;                                     /**< the buffer to return the generated bitstream */
    uint32                                   bitstream_buffer_size;                                    /**< allocated size in bytes of bitstream_buffer_obj. Used to bound the HW bitstream output; if 0, the size is derived internally. */
    mmlib_handle                             feedback_buffer_obj;                                      /**< the buffer to return the feedback from encoding */
    mmlib_handle                             encode_software_context_buffer_obj;                       /**< the buffer to store encode software context. */
    mmlib_handle                             session_level_metadata_buffer_obj;                        /**< the buffer to store the session level metadata. */
    mmlib_handle                             session_level_encode_context_buffer_obj;                  /**< the buffer to store the encode context. */

    mmlib_handle                             cdf_default_tables_data_buffer_obj;                       /**< Buffer provides CDF default table data */

    mmlib_handle                             input_picture_handle;                                     /**< Handle of input picture. */
    mmlib_handle                             reconstructed_picture_dump_handle;                        /**< Handle of the picture to dump the reconstructed picture to. If NULL, no dump is done. */
    mmlib_handle                             qp_map_dump_handle;                                       /**< Handle of the picture to dump the block QPs to. If NULL, no dump is done. */

    mmlib_handle                             qp_map_handle;                                            /**< Handle of QP map. */
    mmlib_enc_qp_map_type                    qp_map_type;                                              /**< QP map type. */

    mmlib_handle                             search_center_map_buffer_obj;                             /**< Buffer providing search center map. If NULL, search center map is disabled. */
    uint32                                   search_center_map_buffer_size;                            /**< Size of search center map buffer. */

    uint32                                   hint_block_width;                                         /**< Hint block width for motion vector hint buffer layout. */
    uint32                                   hint_block_height;                                        /**< Hint block height for motion vector hint buffer layout. */
    uint32                                   hint_z_scan_order;                                        /**< Hint z-scan order for motion vector hint buffer layout. */

    mmlib_enc_intra_refresh_mode             intra_refresh_mode;                                       /**< IntraRefresh mode. */
    uint32                                   intra_refresh_offset;                                     /**< IntraRefresh offset. */
    uint32                                   intra_refresh_size;                                       /**< IntraRefresh size. */
    uint32                                   encode_statistics_types;                                  /**< Bitmap of encode statistics types to be collected. */
    mmlib_handle                             encode_statistics_handle;                                 /**< Buffer to hold the encode statistics. */

    mmlib_enc_av1_reference_frame_info*      references[MMLIB_ENC_AV1_REFERENCE_FRAME_MAX];            /**< an array of pointers to all reference frame info. The index of the array indicates the reference (ie. LAST, LAST2...) to which the reference frame storage maps.
                                                                                                        *   Only the references will be used by current frame's encoding are mapped. Entries with value equal to NULL are not used by encoding.
                                                                                                        *   This array must contains less than or equal to max_num_references valid entries. */
    mmlib_handle                             reconstructed_picture_obj;                                /**< not used in partition mode. Handle to the reconstructed picture object.
                                                                                                        *   Note that, in partition mode, this handle and all reference pictrue handles in list of references must be same. */
    mmlib_handle                             reconstructed_picture_metadata_buffer_obj;                /**< not used in partition mode. The buffer to store the frame level metadata associated with reconstructed picture. */
    uint32                                   reconstructed_picture_index;                              /**< valid in partition mode. The index to the partition storing the reconstructed picture. */

    mmlib_enc_av1_reference_frame_info*      references_first_pass[MMLIB_ENC_AV1_REFERENCE_FRAME_MAX]; /**< an array of pointers to all reference frame info for first pass encode in two-pass modes. The index of the array indicates the reference (ie. LAST, LAST2...) to which the reference frame storage maps.
                                                                                                        *   Only the references will be used by current frame's encoding are mapped. Entries with value equal to NULL are not used by encoding.
                                                                                                        *   Not used in partition mode. */
    mmlib_handle                             reconstructed_picture_first_pass_obj;                     /**< handle to the reconstructed picture object for first pass encode in two-pass mode. Not used in partition mode. */
    mmlib_handle                             reconstructed_picture_metadata_buffer_first_pass_obj;     /**< not used in partition mode. The buffer to store the frame level metadata associated with reconstructed picture in first pass encode. */

    mmlib_handle                             query_buffer_handle;                                      /**< handle to query buffer to support parsing of Vulkan query.If null, parsing is skipped. */
    mmlib_handle                             intra_bc_map_handle;                                      /**< handle to intra BC map. If NULL, intra BC will be disabled. */

    bool                                     is_reference;
    bool                                     code_obu_extension;                                       /**< If true, code OBU extension header. Decoupled from operating_point_count. */
    uint32                                   max_num_temporal_layers;                                  /**< Maximum number of temporal layers. */
    uint32                                   max_num_tile_outputs;                                     /**< Maximum number of tile outputs. Set to 1 for frame output. */

    bool                                     disable_header_coding;                                    /**< When true, mmlib does not code the OBU headers; they are written outside mmlib (e.g. by the application). */
} mmlib_enc_av1_encode_param;

typedef struct _mmlib_enc_av1_uncompressed_header_param
{
    bool                               code_obu_td;                                                /**< code OBU_TEMPORAL_DELIMITER for current frame */
    uint32                             frame_to_show_map_idx;
    uint32                             display_frame_id;
    mmlib_enc_av1_frame_type           frame_type;                                                 /**< frame type */
    bool                               show_frame;
    bool                               showable_frame;
    bool                               error_resilient_mode;
    bool                               disable_cdf_update;
    bool                               allow_screen_content_tools;
    bool                               force_integer_mv;
    uint32                             current_frame_id;
    uint32                             order_hint;
    mmlib_enc_av1_reference_frame      primary_reference_frame;                                    /**< the reference index(LAST, GOLD, etc.) pointing to the primary reference frame. */
    uint32*                            p_buffer_removal_time;                                      /**< point to an array of buffer_removal_time syntax values.
                                                                                                    *   The size of the array is mmlib_enc_av1_sequence_header_param.operating_point_count. Each elememt is correspong to each operating point.
                                                                                                    *   If NULL, buffer_removal_time_present_flag should be coded as 0. */
    uint32                             refresh_frame_flags;                                        /**< the lower 8bit contains refresh_frame_flags syntax value. */
    uint32                             ref_order_hint[MMLIB_ENC_AV1_NUM_REF_FRAMES];
    bool                               render_and_frame_size_different;
    uint32                             render_width_minus1;
    uint32                             render_height_minus1;
    bool                               allow_intra_bc;
    bool                               frame_refs_short_signaling;
    uint32                             last_frame_idx;
    uint32                             gold_frame_idx;
    uint32                             ref_frame_idx[MMLIB_ENC_AV1_REFERENCE_FRAME_MAX];
    uint32                             delta_frame_id_minus1[MMLIB_ENC_AV1_REFERENCE_FRAME_MAX];
    bool                               allow_high_precision_mv;
    mmlib_enc_av1_interpolation_filter interpolation_filter;
    bool                               is_motion_mode_switchable;
    bool                               use_ref_frame_mvs;
    bool                               disable_frame_end_update_cdf;
    int32                              y_dc_delta_q;                                               /**< Valid only when supportChromaDeltaQ in caps query is true. */
    int32                              u_dc_delta_q;                                               /**< Valid only when supportChromaDeltaQ in caps query is true. */
    int32                              u_ac_delta_q;                                               /**< Valid only when supportChromaDeltaQ in caps query is true. */
    int32                              v_dc_delta_q;                                               /**< Valid only when supportChromaDeltaQ in caps query is true. */
    int32                              v_ac_delta_q;                                               /**< Valid only when supportChromaDeltaQ in caps query is true. */
    bool                               delta_q_present;
    uint32                             delta_q_res;
    bool                               delta_lf_present;
    uint32                             delta_lf_res;
    bool                               delta_lf_multi;

    bool                               input_loop_filter_param_enabled;
    uint32                             loop_filter_level[MMLIB_ENC_AV1_NUM_LOOP_FILTER_LEVELS];
    uint32                             loop_filter_sharpness;
    uint32                             loop_filter_delta_enabled;
    uint32                             update_ref_delta[MMLIB_ENC_AV1_TOTAL_REFS_PER_FRAME];
    int32                              loop_filter_ref_deltas[MMLIB_ENC_AV1_TOTAL_REFS_PER_FRAME];
    uint32                             update_mode_delta[MMLIB_ENC_AV1_LOOP_FILTER_MODES];
    int32                              loop_filter_mode_deltas[MMLIB_ENC_AV1_LOOP_FILTER_MODES];

    uint32                             cdef_bits;
    bool                               enable_cdef_explicit_settings;
    uint32                             cdef_damping_minus3;
    uint32                             cdef_y_pri_strength[MMLIB_ENC_AV1_MAX_NUM_CDEF_FILTERS];
    uint32                             cdef_uv_pri_strength[MMLIB_ENC_AV1_MAX_NUM_CDEF_FILTERS];
    uint32                             cdef_y_sec_strength[MMLIB_ENC_AV1_MAX_NUM_CDEF_FILTERS];
    uint32                             cdef_uv_sec_strength[MMLIB_ENC_AV1_MAX_NUM_CDEF_FILTERS];

    mmlib_enc_av1_tx_mode              tx_mode;
    mmlib_enc_av1_reference_select     reference_select;
    bool                               skip_mode_present;
    bool                               allowed_warped_motion;
    bool                               reduced_tx_set;
} mmlib_enc_av1_uncompressed_header_param;

typedef struct _mmlib_enc_av1_show_existing_frame_param
{
    bool   code_obu_td;           /**< code OBU_TEMPORAL_DELIMITER for current frame */
    uint32 frame_to_show_map_idx;
    uint32 display_frame_id;
} mmlib_enc_av1_show_existing_frame_param;


typedef struct _mmlib_enc_av1_build_encode_command_input
{
    mmlib_enc_av1_encode_param*              p_encode_param;
    mmlib_enc_av1_uncompressed_header_param* p_uncompressed_header_param;
    mmlib_enc_av1_show_existing_frame_param* p_show_existing_frame_param; /**< If not NULL, append a show existing frame in the same output with current frame. */
    mmlib_enc_av1_sequence_header_param*     p_sequence_header_param;
    mmlib_handle                             p_pre_frame_obus;            /**< Pointer to pre-frame OBUs data. If NULL, no pre-frame OBUs are added. */
    uint32                                   pre_frame_obus_size;         /**< Size of pre-frame OBUs data. */
    mmlib_handle                             p_post_frame_obus;           /**< Pointer to post-frame OBUs data. If NULL, no post-frame OBUs are added. */
    uint32                                   post_frame_obus_size;        /**< Size of post-frame OBUs data. */
} mmlib_enc_av1_build_encode_command_input;

typedef struct _mmlib_enc_av1_build_encode_command_output
{
    void*  p_cmd_buffer;  /**< in/out: Pointer to command buffer to receive generated commands.
                           *           The buffer size must be greater than or equal to mmlib_enc_av1_create_encoder_output.max_cmd_data_size. */
    uint32 cmd_data_size; /**< The size of command data in p_cmd_buffer. */
} mmlib_enc_av1_build_encode_command_output;

typedef struct _mmlib_enc_av1_read_feedback_input
{
    const mmlib_hw_info* p_hw_info;           /**< Hardware info for hardware version routing */
    void*                p_feedback_buffer;   /**< Pointer to feedback buffer */
    uint32               feedback_index;      /**< Index of feedback slot to read */
    uint32               num_feedback_slots;  /**< Number of feedback slots in buffer (1 for linear mode, >1 for multislot mode) */
    uint32               feedback_slot_size;  /**< Size of each feedback slot in bytes (from caps query feedback_buffer_size). Required for multislot mode, can be 0 for linear mode. */
} mmlib_enc_av1_read_feedback_input;

typedef struct _mmlib_enc_av1_read_feedback_output
{
    uint32                    task_id;
    mmlib_enc_feedback_status status;
    bool                      is_first;
    bool                      is_last;
    uint32                    bitstream_offset;
    uint32                    bitstream_size;
    uint32                    filler_data_size;
    bool                      truncated;            /**< True if the generated bitstream exceeded bitstream_buffer_size and was truncated by the HW/FW. bitstream_size reflects the truncated (written) size. */
} mmlib_enc_av1_read_feedback_output;


/* ******************* Query Cap Function Parameter Defines ****************************** */

typedef struct _mmlib_enc_query_caps_input
{
    mmlib_enc_operation             operation;
    mmlib_enc_additional_feedback*  p_additional_feedback;  /**< Additional feedback configuration. Can be NULL if not needed. */
} mmlib_enc_query_caps_input;

typedef union _mmlib_enc_query_caps_output
{
    mmlib_enc_avc_caps*                             p_avc_caps;
    mmlib_enc_hevc_caps*                            p_hevc_caps;
    mmlib_enc_av1_caps*                             p_av1_caps;
} mmlib_enc_query_caps_output;


/* ************************************************************************************************
 * Encoder Engine Specific Interface functions of MMLIB.
 * ************************************************************************************************/

/* *********************** Common Functions ****************************** */

/** @brief Check if encode operation is supported
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       operation           Encode operation to check
 * @return          bool                True if supported, false otherwise
 */
typedef bool(mmlib_api_entry* pfn_mmlib_enc_is_operation_supported)(
    const mmlib_handle  engine_context_obj,
    mmlib_enc_operation operation);

/** @brief Query encoder capabilities
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to query input parameters
 * @param[out]      p_output            Pointer to capabilities output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_query_caps)(
    const mmlib_handle                engine_context_obj,
    const mmlib_enc_query_caps_input* p_input,
    mmlib_enc_query_caps_output*      p_output);

/** @brief Query encode context sizes
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to query input parameters
 * @param[out]      p_output            Pointer to context sizes output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_query_encode_context_sizes)(
    const mmlib_handle                                engine_context_obj,
    const mmlib_enc_query_encode_context_sizes_input* p_input,
    mmlib_enc_query_encode_context_sizes_output*      p_output);

/** @brief Get color format conversion metadata
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[out]      p_output            Pointer to metadata output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_get_color_format_conversion_metadata)(
    const mmlib_handle                                     engine_context_obj,
    mmlib_enc_get_color_format_conversion_metadata_output* p_output);

/** @brief Build resolve encoder metadata command (D3D12 only)
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to command input parameters
 * @param[out]      p_output            Pointer to command output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_build_resolve_encoder_metadata_command)(
    const mmlib_handle                                            engine_context_obj,
    const mmlib_enc_build_resolve_encoder_metadata_command_input* p_input,
    mmlib_enc_build_resolve_encoder_metadata_command_output*      p_output);

/** @brief Build copy error code command (D3D12 only)
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to command input parameters
 * @param[out]      p_output            Pointer to command output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_build_copy_error_code_command)(
    const mmlib_handle                                   engine_context_obj,
    const mmlib_enc_build_copy_error_code_command_input* p_input,
    mmlib_enc_build_copy_error_code_command_output*      p_output);

/* *********************** AVC Functions ****************************** */

/** @brief Create AVC encoder instance
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to encoder creation parameters
 * @param[out]      p_output            Pointer to encoder creation output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_avc_create_encoder)(
    const mmlib_handle                        engine_context_obj,
    const mmlib_enc_avc_create_encoder_input* p_input,
    mmlib_enc_avc_create_encoder_output*      p_output);

/** @brief Destroy AVC encoder instance
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       encoder_obj         Encoder handle to destroy
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_avc_destroy_encoder)(
    const mmlib_handle engine_context_obj,
    mmlib_handle       encoder_obj);

/** @brief Code AVC header
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to header input parameters
 * @param[out]      p_output            Pointer to header output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_avc_code_header)(
    const mmlib_handle                engine_context_obj,
    mmlib_enc_avc_code_header_input*  p_input,
    mmlib_enc_avc_code_header_output* p_output);

/** @brief Build AVC rate quality initialization command
 *
 * @param[in]       encoder_obj     Encoder handle
 * @param[in]       p_input         Pointer to command input parameters
 * @param[out]      p_output        Pointer to command output
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_avc_build_rate_quality_init_command)(
    const mmlib_handle                                    encoder_obj,
    mmlib_enc_avc_build_rate_quality_init_command_input*  p_input,
    mmlib_enc_avc_build_rate_quality_init_command_output* p_output);

/** @brief Build AVC encode command
 *
 * @param[in]       encoder_obj     Encoder handle
 * @param[in]       p_input         Pointer to encode input parameters
 * @param[out]      p_output        Pointer to encode output
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_avc_build_encode_command)(
    const mmlib_handle                         encoder_obj,
    mmlib_enc_avc_build_encode_command_input*  p_input,
    mmlib_enc_avc_build_encode_command_output* p_output);

/** @brief Initialize AVC feedback buffer
 *
 * @param[in]       p_hw_info           Hardware info for hardware version routing
 * @param[in]       p_feedback_buffer   Pointer to feedback buffer
 * @param[in]       num_feedback_slots  Number of feedback slots
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_avc_initialize_feedback_buffer)(
    const mmlib_hw_info* p_hw_info,
    void*                p_feedback_buffer,
    uint32               num_feedback_slots);

/** @brief Read AVC feedback write index
 *
 * @param[in]       p_hw_info               Hardware info for hardware version routing
 * @param[in]       p_feedback_buffer       Pointer to feedback buffer
 * @param[in]       num_feedback_slots      Number of feedback slots
 * @param[out]      p_feedback_write_index  Pointer to write index output
 * @return          mmlib_status            Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_avc_read_feedback_write_index)(
    const mmlib_hw_info* p_hw_info,
    void*                p_feedback_buffer,
    uint32               num_feedback_slots,
    uint32*              p_feedback_write_index);

/** @brief Read AVC feedback
 *
 * @param[in]       p_input         Pointer to feedback input parameters
 * @param[out]      p_output        Pointer to feedback output
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_avc_read_feedback)(
    const mmlib_enc_avc_read_feedback_input*  p_input,
    mmlib_enc_avc_read_feedback_output*       p_output);

/* *********************** HEVC Functions ****************************** */

/** @brief Create HEVC encoder instance
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to encoder creation parameters
 * @param[out]      p_output            Pointer to encoder creation output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_hevc_create_encoder)(
    const mmlib_handle                         engine_context_obj,
    const mmlib_enc_hevc_create_encoder_input* p_input,
    mmlib_enc_hevc_create_encoder_output*      p_output);

/** @brief Destroy HEVC encoder instance
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       encoder_obj         Encoder handle to destroy
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_hevc_destroy_encoder)(
    const mmlib_handle engine_context_obj,
    mmlib_handle       encoder_obj);

/** @brief Code HEVC header
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to header input parameters
 * @param[out]      p_output            Pointer to header output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_hevc_code_header)(
    const mmlib_handle                 engine_context_obj,
    mmlib_enc_hevc_code_header_input*  p_input,
    mmlib_enc_hevc_code_header_output* p_output);

/** @brief Build HEVC rate quality initialization command
 *
 * @param[in]       encoder_obj     Encoder handle
 * @param[in]       p_input         Pointer to command input parameters
 * @param[out]      p_output        Pointer to command output
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_hevc_build_rate_quality_init_command)(
    const mmlib_handle                                     encoder_obj,
    mmlib_enc_hevc_build_rate_quality_init_command_input*  p_input,
    mmlib_enc_hevc_build_rate_quality_init_command_output* p_output);

/** @brief Build HEVC encode command
 *
 * @param[in]       encoder_obj     Encoder handle
 * @param[in]       p_input         Pointer to encode input parameters
 * @param[out]      p_output        Pointer to encode output
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_hevc_build_encode_command)(
    const mmlib_handle                          encoder_obj,
    mmlib_enc_hevc_build_encode_command_input*  p_input,
    mmlib_enc_hevc_build_encode_command_output* p_output);

/** @brief Initialize HEVC feedback buffer
 *
 * @param[in]       p_hw_info           Hardware info for hardware version routing
 * @param[in]       p_feedback_buffer   Pointer to feedback buffer
 * @param[in]       num_feedback_slots  Number of feedback slots
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_hevc_initialize_feedback_buffer)(
    const mmlib_hw_info* p_hw_info,
    void*                p_feedback_buffer,
    uint32               num_feedback_slots);

/** @brief Read HEVC feedback write index
 *
 * @param[in]       p_hw_info               Hardware info for hardware version routing
 * @param[in]       p_feedback_buffer       Pointer to feedback buffer
 * @param[in]       num_feedback_slots      Number of feedback slots
 * @param[out]      p_feedback_write_index  Pointer to write index output
 * @return          mmlib_status            Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_hevc_read_feedback_write_index)(
    const mmlib_hw_info* p_hw_info,
    void*                p_feedback_buffer,
    uint32               num_feedback_slots,
    uint32*              p_feedback_write_index);

/** @brief Read HEVC feedback
 *
 * @param[in]       p_input         Pointer to feedback input parameters
 * @param[out]      p_output        Pointer to feedback output
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_hevc_read_feedback)(
    const mmlib_enc_hevc_read_feedback_input*  p_input,
    mmlib_enc_hevc_read_feedback_output*       p_output);

/* *********************** AV1 Functions ****************************** */

/** @brief Query AV1 tile configuration
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to query input parameters
 * @param[out]      p_output            Pointer to tile configuration output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_query_tile_configuration)(
    const mmlib_handle                             engine_context_obj,
    mmlib_enc_av1_query_tile_configuration_input*  p_input,
    mmlib_enc_av1_query_tile_configuration_output* p_output);

/** @brief Get AV1 CDF default table data
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[out]      p_data_size         Pointer to data size output
 * @param[out]      pp_data             Pointer to data pointer output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_get_cdf_default_table_data)(
    const mmlib_handle engine_context_obj,
    uint32*            p_data_size,
    const void**       pp_data);

/** @brief Create AV1 encoder instance
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to encoder creation parameters
 * @param[out]      p_output            Pointer to encoder creation output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_create_encoder)(
    const mmlib_handle                        engine_context_obj,
    const mmlib_enc_av1_create_encoder_input* p_input,
    mmlib_enc_av1_create_encoder_output*      p_output);

/** @brief Destroy AV1 encoder instance
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       encoder_obj         Encoder handle to destroy
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_destroy_encoder)(
    const mmlib_handle engine_context_obj,
    mmlib_handle       encoder_obj);

/** @brief Code AV1 header
 *
 * @param[in]       engine_context_obj  Engine context handle
 * @param[in]       p_input             Pointer to header input parameters
 * @param[out]      p_output            Pointer to header output
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_code_header)(
    const mmlib_handle                engine_context_obj,
    mmlib_enc_av1_code_header_input*  p_input,
    mmlib_enc_av1_code_header_output* p_output);

/** @brief Build AV1 rate quality initialization command
 *
 * @param[in]       encoder_obj     Encoder handle
 * @param[in]       p_input         Pointer to command input parameters
 * @param[out]      p_output        Pointer to command output
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_build_rate_quality_init_command)(
    const mmlib_handle                                    encoder_obj,
    mmlib_enc_av1_build_rate_quality_init_command_input*  p_input,
    mmlib_enc_av1_build_rate_quality_init_command_output* p_output);

/** @brief Build AV1 encode command
 *
 * @param[in]       encoder_obj     Encoder handle
 * @param[in]       p_input         Pointer to encode input parameters
 * @param[out]      p_output        Pointer to encode output
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_build_encode_command)(
    const mmlib_handle                         encoder_obj,
    mmlib_enc_av1_build_encode_command_input*  p_input,
    mmlib_enc_av1_build_encode_command_output* p_output);

/** @brief Initialize AV1 feedback buffer
 *
 * @param[in]       p_hw_info           Hardware info for hardware version routing
 * @param[in]       p_feedback_buffer   Pointer to feedback buffer
 * @param[in]       num_feedback_slots  Number of feedback slots
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_initialize_feedback_buffer)(
    const mmlib_hw_info* p_hw_info,
    void*                p_feedback_buffer,
    uint32               num_feedback_slots);

/** @brief Read AV1 feedback write index
 *
 * @param[in]       p_hw_info               Hardware info for hardware version routing
 * @param[in]       p_feedback_buffer       Pointer to feedback buffer
 * @param[in]       num_feedback_slots      Number of feedback slots
 * @param[out]      p_feedback_write_index  Pointer to write index output
 * @return          mmlib_status            Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_read_feedback_write_index)(
    const mmlib_hw_info* p_hw_info,
    void*                p_feedback_buffer,
    uint32               num_feedback_slots,
    uint32*              p_feedback_write_index);

/** @brief Read AV1 feedback
 *
 * @param[in]       p_input         Pointer to feedback input parameters
 * @param[out]      p_output        Pointer to feedback output
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_enc_av1_read_feedback)(
    const mmlib_enc_av1_read_feedback_input*  p_input,
    mmlib_enc_av1_read_feedback_output*       p_output);


typedef struct _mmlib_enc_func_table
{
    /* Common Functions */
    pfn_mmlib_enc_is_operation_supported                 pfn_is_operation_supported;
    pfn_mmlib_enc_query_caps                             pfn_query_caps;
    pfn_mmlib_enc_query_encode_context_sizes             pfn_query_encode_context_sizes;
    pfn_mmlib_enc_get_color_format_conversion_metadata   pfn_get_color_format_conversion_metadata;
    pfn_mmlib_enc_build_resolve_encoder_metadata_command pfn_build_resolve_encoder_metadata_command;
    pfn_mmlib_enc_build_copy_error_code_command          pfn_build_copy_error_code_command;

    /* AVC Functions */
    pfn_mmlib_enc_avc_create_encoder                     pfn_avc_create_encoder;
    pfn_mmlib_enc_avc_destroy_encoder                    pfn_avc_destroy_encoder;
    pfn_mmlib_enc_avc_code_header                        pfn_avc_code_header;
    pfn_mmlib_enc_avc_build_rate_quality_init_command    pfn_avc_build_rate_quality_init_command;
    pfn_mmlib_enc_avc_build_encode_command               pfn_avc_build_encode_command;
    pfn_mmlib_enc_avc_initialize_feedback_buffer         pfn_avc_initialize_feedback_buffer;
    pfn_mmlib_enc_avc_read_feedback_write_index          pfn_avc_read_feedback_write_index;
    pfn_mmlib_enc_avc_read_feedback                      pfn_avc_read_feedback;

    /* HEVC Functions */
    pfn_mmlib_enc_hevc_create_encoder                    pfn_hevc_create_encoder;
    pfn_mmlib_enc_hevc_destroy_encoder                   pfn_hevc_destroy_encoder;
    pfn_mmlib_enc_hevc_code_header                       pfn_hevc_code_header;
    pfn_mmlib_enc_hevc_build_rate_quality_init_command   pfn_hevc_build_rate_quality_init_command;
    pfn_mmlib_enc_hevc_build_encode_command              pfn_hevc_build_encode_command;
    pfn_mmlib_enc_hevc_initialize_feedback_buffer        pfn_hevc_initialize_feedback_buffer;
    pfn_mmlib_enc_hevc_read_feedback_write_index         pfn_hevc_read_feedback_write_index;
    pfn_mmlib_enc_hevc_read_feedback                     pfn_hevc_read_feedback;

    /* AV1 Functions */
    pfn_mmlib_enc_av1_query_tile_configuration           pfn_av1_query_tile_configuration;
    pfn_mmlib_enc_av1_get_cdf_default_table_data         pfn_av1_get_cdf_default_table_data;
    pfn_mmlib_enc_av1_create_encoder                     pfn_av1_create_encoder;
    pfn_mmlib_enc_av1_destroy_encoder                    pfn_av1_destroy_encoder;
    pfn_mmlib_enc_av1_code_header                        pfn_av1_code_header;
    pfn_mmlib_enc_av1_build_rate_quality_init_command    pfn_av1_build_rate_quality_init_command;
    pfn_mmlib_enc_av1_build_encode_command               pfn_av1_build_encode_command;
    pfn_mmlib_enc_av1_initialize_feedback_buffer         pfn_av1_initialize_feedback_buffer;
    pfn_mmlib_enc_av1_read_feedback_write_index          pfn_av1_read_feedback_write_index;
    pfn_mmlib_enc_av1_read_feedback                      pfn_av1_read_feedback;

    pfn_mmlib_build_preamble_cmd                         pfn_build_preamble_cmd;
    pfn_mmlib_build_postamble_cmd                        pfn_build_postamble_cmd;
    pfn_mmlib_build_predication_cmd                      pfn_build_predication_cmd;
    pfn_mmlib_build_marker_cmd                           pfn_build_marker_cmd;
    pfn_mmlib_build_end_query_cmd                        pfn_build_end_query_cmd;
    pfn_mmlib_build_resolve_query_cmd                    pfn_build_resolve_query_cmd;
    pfn_mmlib_get_cmd_size                               pfn_get_cmd_size;
    pfn_mmlib_build_write_memory_cmd                     pfn_build_write_memory_cmd;

} mmlib_enc_func_table;

#endif /* !_MMLIB_ENCODE_H */
