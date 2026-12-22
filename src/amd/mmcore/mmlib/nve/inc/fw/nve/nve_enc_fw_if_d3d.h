/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once
#pragma pack(push, 1)

#include "nve_enc_fw_if.h"

/// IB Param Package Defines

/// Bit[31, 28]  : Interface         :   must be 3.
/// Bit[27, 24]  : Package category  :   0 - parameter package; 1 - operation package.
/// Bit[23, 20]  : Type              :   0 - Common; 1 - HEVC; 2 - H264; 3 - AV1;
/// Bit[19, 8]   : reserved
/// Bit[7, 0]    : Package type ID

#define IB_PARAM__D3D12_ENCODE_PARAMS                       0x30300001  ///< IB parameter - enc_d3d12_encode_params_t

/// IB OP Defines
#define IB_OP__D3D12_RESOLVE_OUTPUT_METADATA                0x31000001  ///< IB operation package - Instruct firmware to perform resolve output metadata command for D3D12
#define IB_OP__D3D12_COPY_ERROR_CODE                        0x31000002  ///< IB operation package - Instruct firmware to perform copy error code command for D3D12

// Operation package structure containing resolve output metadata command parameters
typedef struct _enc_d3d12_resolve_output_metadata_s
{
    unsigned int    feedback_buffer_address_hi;                                     ///< High address of feedback buffer
    unsigned int    feedback_buffer_address_lo;                                     ///< Low address of feedback buffer
    unsigned int    metadata_buffer_address_hi;                                     ///< High address of metadata buffer
    unsigned int    metadata_buffer_address_lo;                                     ///< Low address of metadata buffer
    unsigned int    output_format_version;                                          ///< The version of output data format
} enc_d3d12_resolve_output_metadata_t;

// Operation package structure containing copy error code command parameters
typedef struct _enc_d3d12_copy_error_code_s
{
    unsigned int    feedback_buffer_address_hi;                                     ///< High address of feedback buffer
    unsigned int    feedback_buffer_address_lo;                                     ///< Low address of feedback buffer
    unsigned int    error_code;                                                     ///< Error code
} enc_d3d12_copy_error_code_t;

/// Parameter package structure containing encode parameters for D3D12 encode
typedef struct _enc_d3d12_encode_params_s
{
    unsigned int av1_reference_indices[ENC_AV1__REFS_PER_FRAME]; ///< Reference frame indices used for D3D12 use case to fill the reference_indices in enc_d3d12_metadata_feedback_av1_t
} enc_d3d12_encode_params_t;

typedef struct _enc_d3d12_metadata_header_s
{
    unsigned int metadata_type; ///< The type of metadata, defined as ENC__METADATA_TYPE_*
    unsigned int size;          ///< The size of the metadata in bytes, excluding this header
} enc_d3d12_metadata_header_t;

typedef struct _enc_d3d12_metadata_feedback_av1_s
{
    // D3D12DDI_VIDEO_ENCODER_METADATA_STATISTICS_0083_0
    unsigned int average_qp;
    unsigned int intra_coding_units_count;
    unsigned int inter_coding_units_count;
    unsigned int skip_coding_units_count;
    unsigned int average_motion_estimation_x_direction;
    unsigned int average_motion_estimation_y_direction;

    // D3D12DDI_VIDEO_ENCODER_FRAME_SUBREGION_METADATA_0083_0
    struct
    {
        unsigned int bitstream_size;         // Subregion size in bytes including subregion initial padding, the subregion header and the subregion payload
        unsigned int bitstream_start_offset; // Padding size in bytes that needs to be skipped at the beginning of every subregion
        unsigned int bitstream_header_size;  // Subregion header size in bits
    } subregion_metadata[ENC__MAX_NUM_SLICES];

    // D3D12DDI_VIDEO_ENCODER_AV1_PICTURE_CONTROL_SUBREGIONS_LAYOUT_DATA_TILES_0095
    unsigned int row_count;
    unsigned int col_count;
    unsigned int row_heights[ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_ROWS]; // In SBs
    unsigned int col_widths[ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_COLS];  // In SBs
    unsigned int context_update_tile_id;

    // *** all post encode values ***
    unsigned int compound_prediction_enabled;// 1: Compound prediction enabled; 0: Compound prediction disabled;

    // D3D12DDI_VIDEO_ENCODER_CODEC_AV1_LOOP_FILTER_CONFIG_0095
    unsigned int loop_filter_level[ENC_AV1__LOOP_FILTER_EDGE_DIRECTIONS];
    unsigned int loop_filter_level_u;
    unsigned int loop_filter_level_v;
    unsigned int loop_filter_sharpness_level;
    unsigned int loop_filter_delta_enabled;
    unsigned int update_ref_delta;
    int          ref_deltas[ENC_AV1__TOTAL_REFS_PER_FRAME];
    unsigned int update_mode_delta;
    int          mode_deltas[ENC_AV1__LOOP_FILTER_MODE_TYPES];

    // D3D12DDI_VIDEO_ENCODER_CODEC_AV1_LOOP_FILTER_DELTA_CONFIG_0095
    unsigned int delta_lf_present;
    unsigned int delta_lf_multi;
    unsigned int delta_lf_res;

    // D3D12DDI_VIDEO_ENCODER_CODEC_AV1_QUANTIZATION_CONFIG_0095
    unsigned int base_q_index;
    int          y_dc_delta_q;
    int          u_dc_delta_q;
    int          u_ac_delta_q;
    int          v_dc_delta_q;
    int          v_ac_delta_q;
    unsigned int using_q_matrix;
    unsigned int qm_y;
    unsigned int qm_u;
    unsigned int qm_v;

    // D3D12DDI_VIDEO_ENCODER_CODEC_AV1_QUANTIZATION_DELTA_CONFIG_0095
    unsigned int delta_q_present;
    unsigned int delta_q_res;

    // D3D12DDI_VIDEO_ENCODER_AV1_CDEF_CONFIG_0095
    unsigned int cdef_bits;
    unsigned int cdef_damping_minus3;
    unsigned int cdef_y_pri_strength[ENC_AV1__CDEF_FILTERS];
    unsigned int cdef_uv_pri_strength[ENC_AV1__CDEF_FILTERS];
    unsigned int cdef_y_sec_strength[ENC_AV1__CDEF_FILTERS];
    unsigned int cdef_uv_sec_strength[ENC_AV1__CDEF_FILTERS];

    // D3D12DDI_VIDEO_ENCODER_AV1_SEGMENTATION_CONFIG_0095
    unsigned int update_map;
    unsigned int temporal_update;
    unsigned int update_data;
    unsigned int num_segments;
    // D3D12DDI_VIDEO_ENCODER_AV1_SEGMENT_DATA_0095
    struct
    {
        unsigned int enabled_features;
        int          feature_value[ENC_AV1__SEG_LVL_MAX];
    } segment_data[ENC_AV1__MAX_SEGMENTS];

    unsigned int primary_ref_frame;
    unsigned int reference_indices[ENC_AV1__REFS_PER_FRAME];
} enc_d3d12_metadata_feedback_av1_t;

typedef struct _enc_d3d12_metadata_feedback_s
{
    // D3D12DDI_VIDEO_ENCODER_METADATA_STATISTICS_0083_0
    unsigned int bitstream_written_bytes_count;
    unsigned int average_qp;
    unsigned int intra_coding_units_count;
    unsigned int inter_coding_units_count;
    unsigned int skip_coding_units_count;
    unsigned int average_motion_estimation_x_direction;
    unsigned int average_motion_estimation_y_direction;

    // D3D12DDI_VIDEO_ENCODER_FRAME_SUBREGION_METADATA_0083_0
    struct
    {
        unsigned int bitstream_size;         // Subregion size in bytes including subregion initial padding, the subregion header and the subregion payload
        unsigned int bitstream_start_offset; // Padding size in bytes that needs to be skipped at the beginning of every subregion
        unsigned int bitstream_header_size;  // Subregion header size in bits
    } subregion_metadata[ENC__MAX_NUM_SLICES];
} enc_d3d12_metadata_feedback_t;

typedef struct _enc_d3d12_metadata_optional_frame_psnr_feedback_s
{
    unsigned int optional_metadata_type;
    unsigned int size;
    float y;
    float u;
    float v;
} enc_d3d12_metadata_optional_frame_psnr_feedback_t;

typedef struct enc_d3d12_metadata_optional_subregion_psnr_feedback_s
{
    unsigned int optional_metadata_type;
    unsigned int size;
    struct
    {
        float y;
        float u;
        float v;
    } subregion_psnr[ENC__MAX_NUM_SLICES];
} enc_d3d12_metadata_optional_subregion_psnr_feedback_t;

#pragma pack(pop)
