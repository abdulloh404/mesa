/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once
#pragma pack(push, 1)

/// Firmware Version Definitions
#define AMDENC_FIRMWARE_VERSION_MAJOR    1
#define AMDENC_FIRMWARE_VERSION_MINOR    5
#define AMDENC_FIRMWARE_VERSION_REVISION 0

/// IB Param Package Defines

/// Bit[31, 28]  : Interface         :   must be 1.
/// Bit[27, 24]  : Package category  :   0 - parameter package; 1 - operation package.
/// Bit[23, 20]  : Type              :   0 - Common; 1 - HEVC; 2 - H264; 3 - AV1;
/// Bit[19, 8]   : reserved
/// Bit[7, 0]    : Package type ID

#define IB_PARAM__SESSION_PACKAGE                           0x10000001  ///< IB parameter - enc_session_package_t
#define IB_PARAM__TASK_INFO                                 0x10000002  ///< IB parameter - enc_task_info_t
#define IB_PARAM__SESSION_INIT                              0x10000003  ///< IB parameter - enc_session_init_t
#define IB_PARAM__LAYER_CONTROL                             0x10000004  ///< IB parameter - enc_layer_control_t
#define IB_PARAM__LAYER_SELECT                              0x10000005  ///< IB parameter - enc_layer_select_t
#define IB_PARAM__BITSTREAM_INSTRUCTION                     0x10000006  ///< IB parameter - enc_bitstream_instruction_header_t
#define IB_PARAM__ENCODE_PARAMS                             0x10000007  ///< IB parameter - enc_encode_params_t
#define IB_PARAM__INTRA_REFRESH                             0x10000008  ///< IB parameter - enc_intra_refresh_t
#define IB_PARAM__RECONSTRUCTED_PICTURE                     0x10000009  ///< IB parameter - enc_reconstructed_picture_t
#define IB_PARAM__VIDEO_BITSTREAM_BUFFER                    0x1000000A  ///< IB parameter - enc_video_bitstream_buffer_t
#define IB_PARAM__QP_MAP                                    0x1000000B  ///< IB parameter - enc_qp_map_t
#define IB_PARAM__FEEDBACK_BUFFER                           0x1000000C  ///< IB parameter - enc_feedback_buffer_t
#define IB_PARAM__FEEDBACK_BUFFER_ADDITIONAL                0x1000000D  ///< IB parameter - enc_feedback_buffer_additional_t
#define IB_PARAM__RATE_CTL_SESSION_INIT                     0x1000000E  ///< IB parameter - enc_rate_ctl_session_init_t
#define IB_PARAM__RATE_CTL_LAYER_INIT                       0x1000000F  ///< IB parameter - enc_rate_ctl_layer_init_t
#define IB_PARAM__RATE_CTL_PER_PICTURE                      0x10000010  ///< IB parameter - enc_rate_ctl_per_picture_t
#define IB_PARAM__QUALITY_PARAMS                            0x10000011  ///< IB parameter - enc_quality_params_t
#define IB_PARAM__ENCODE_CONTEXT_BUFFER                     0x10000012  ///< IB parameter - enc_encode_context_buffer_t
#define IB_PARAM__MV_HINT_MAP                               0x10000013  ///< IB parameter - enc_mv_hint_map_t
#define IB_PARAM__VULKAN_QUERY_BUFFER                       0x10000014  ///< IB parameter - enc_query_buffer_t

#define IB_PARAM__HEVC_SLICE_CONTROL                        0x10100001  ///< IB parameter - enc_hevc_slice_control_t
#define IB_PARAM__HEVC_SPEC_MISC                            0x10100002  ///< IB parameter - enc_hevc_spec_misc_t
#define IB_PARAM__HEVC_ENCODE_PARAMS                        0x10100003  ///< IB parameter - enc_hevc_encode_params_t

#define IB_PARAM__H264_SLICE_CONTROL                        0x10200001  ///< IB parameter - enc_h264_slice_control_t
#define IB_PARAM__H264_SPEC_MISC                            0x10200002  ///< IB parameter - enc_h264_spec_misc_t
#define IB_PARAM__H264_ENCODE_PARAMS                        0x10200003  ///< IB parameter - enc_h264_encode_params_t

#define IB_PARAM__AV1_SPEC_MISC                             0x10300001  ///< IB parameter - enc_av1_spec_misc_t
#define IB_PARAM__AV1_ENCODE_PARAMS                         0x10300002  ///< IB parameter - enc_av1_encode_params_t
#define IB_PARAM__AV1_TILE_CONFIG                           0x10300003  ///< IB parameter - enc_av1_tile_config_t
#define IB_PARAM__CDF_DEFAULT_TABLE                         0x10300004  ///< IB parameter - enc_cdf_default_table_t

/// IB OP Defines
#define IB_OP__ENCODE                                       0x11000002  ///< IB operation package - Instruct firmware to encode a picture using existing settings
#define IB_OP__SET_BASE_ENCODING_MODE                       0x11000003  ///< Select BASE preset
#define IB_OP__SET_FAST_ENCODING_MODE                       0x11000004  ///< Select FAST preset

#define ENC__MAX_NUM_SLICES                                 32
#define ENC__MAX_NUM_RECONSTRUCTED_PICTURES                 17          ///< Maxum number of reconstracted pictures
#define ENC__MAX_NUM_ADDITIONAL_FEEDBACKS                   32
#define ENC__MAX_NUM_TEMPORAL_LAYERS                        4           ///< FW supports at most 4 temporal layers / RC instances

#define ENC_AV1__TOTAL_REFS_PER_FRAME                       8
#define ENC_AV1__LOOP_FILTER_EDGE_DIRECTIONS                2
#define ENC_AV1__LOOP_FILTER_MODE_TYPES                     2
#define ENC_AV1__CDEF_FILTERS                               8
#define ENC_AV1__MAX_SEGMENTS                               8
#define ENC_AV1__SEG_LVL_MAX                                8

// *** Encode standard defines for encode_standard ***
#define ENC__ENCODE_STANDARD__HEVC                          0
#define ENC__ENCODE_STANDARD__H264                          1
#define ENC__ENCODE_STANDARD__AV1                           2

// *** Picture Type Defines ***
#define ENC__PICTURE_TYPE__B                                0
#define ENC__PICTURE_TYPE__P                                1
#define ENC__PICTURE_TYPE__I                                2
#define ENC__PICTURE_TYPE__P_SKIP                           3
#define ENC__PICTURE_TYPE__B_SKIP                           4


// *** ENC Feedback Status Defines for status ***
#define ENC__FEEDBACK_STATUS__OK                            0x00000000
#define ENC__FEEDBACK_STATUS__BITSTREAM_TRUNCATED           0x00000001  ///< Warning: the encoded bitstream exceeded the allocated bitstream buffer and was truncated.
#define ENC__FEEDBACK_STATUS__FAIL                          0x10000001  ///< General failure.
#define ENC__FEEDBACK_STATUS__REPORT_ERRORCODE              0x10000002  ///< Encode error code is reported

// *** rate control mode defines for rate_control_method ***
#define ENC__RATE_CONTROL_METHOD__NONE                      0x00000000
#define ENC__RATE_CONTROL_METHOD__PEAK_CONSTRAINED_VBR      0x00000001
#define ENC__RATE_CONTROL_METHOD__CBR                       0x00000002
//#define ENC__RATE_CONTROL_METHOD__LATENCY_CONSTRAINED_VBR   0x00000003
//#define ENC__RATE_CONTROL_METHOD__QUALITY_VBR               0x00000004

typedef struct _enc_package_header_s
{
    unsigned int                    size;                                                   ///< Package size in bytes (including this header)
    unsigned int                    type;                                                   ///< Package Type
} enc_package_header_t;

/// Parameter package structure of session information
typedef struct _enc_session_package_s
{
    unsigned int                    sw_context_address_hi;                                  ///< Software context MSB
    unsigned int                    sw_context_address_lo;                                  ///< Software context LSB
    unsigned int                    interface_version;                                      ///< Revision # of IB format (MSB 16 bits: Major, LSB 16 bits: Minor)
    unsigned int                    is_fresh_session;                                       ///< Non-zero on a session's first job only: firmware starts from a zeroed context instead of reading sw_context_address_*. Must be 0 afterwards, or session and rate-control state is discarded.
} enc_session_package_t;

/// Parameter package structure of task information
typedef struct _enc_task_info_s
{
    unsigned int                    total_size_of_all_packages;                             ///< total size of all packages in current task.
    unsigned int                    task_id;                                                ///< task id identifies current task. It is required to put it in the feedback if feedback is needed for current task.
    unsigned int                    allowed_max_num_feedbacks;                              ///< maximum number of feedbacks allowed to be used for current task
} enc_task_info_t;

/// Parameter package structure containing session initialization parameters
#define ENC__CHROMA_SUBSAMPLING__420                        1
#define ENC__CHROMA_SUBSAMPLING__444                        2

#define ENC__BIT_DEPTH__8                                   8
#define ENC__BIT_DEPTH__10                                  10
typedef struct _enc_session_init_s
{
    unsigned int                    encode_standard;                                        ///< Encode standard
    unsigned int                    input_width;                                            ///< input picture width in pixels aligned to 8 pixel as required by hardware requirement. HW extrapolates to the coding size when necessary.
    unsigned int                    input_height;                                           ///< input picture height in pixels aligned to 8 pixel as required by hardware requirement. HW extrapolates to the coding size when necessary.
    unsigned int                    chroma_subsampling;                                     ///< chroma subsampling format of input picture. ENC__CHROMA_SUBSAMPLING__420 or ENC__CHROMA_SUBSAMPLING__444
    unsigned int                    bit_depth;                                              ///< bit depth of input picture. ENC__BIT_DEPTH__8 or ENC__BIT_DEPTH__10
    unsigned int                    slice_output_enabled;                                   ///< enable slice early send out when slice is done
    unsigned int                    slice_info_enabled;                                     ///< enable slice info metadata reporting for h264/hevc
} enc_session_init_t;

/// Parameter package structure containing SVC layer control parameters
typedef struct _enc_layer_control_s
{
    unsigned int                    max_num_temporal_layers;                                ///< Maximum number of temporal layers
    unsigned int                    num_temporal_layers;                                    ///< current number of temporal layers
    unsigned int                    enable_per_temporal_layer_rc;                           ///< 0: global RC (default), 1: per-temporal-layer RC
} enc_layer_control_t;

/// Parameter package structure containing parameters to select current sub layer for subsequent packages
typedef struct _enc_layer_select_s
{
    unsigned int                    temporal_layer_index;                                   ///< the temporal layer selected; all of the subsequent packages are applied to the selected layer if applicable
} enc_layer_select_t;

/// Parameter package structure containing encode parameters for all codecs
#define ENC__INPUT_FORMAT__NV12                             0
#define ENC__INPUT_FORMAT__P010                             1
#define ENC__INPUT_FORMAT__AYUV                             2
#define ENC__INPUT_FORMAT__Y410                             3
typedef struct _enc_encode_params_s
{
    unsigned int                    pic_type;                                               ///< picture type
    unsigned int                    input_format;                                           ///< The input format. The value must match the combination of chroma subsampling and bit depth specified in enc_session_init_t
    unsigned int                    luma_address_hi;                                        ///< High address of Luma buffer
    unsigned int                    luma_address_lo;                                        ///< Low address of Luma buffer
    unsigned int                    chroma_address_hi;                                      ///< High address of Chroma buffer
    unsigned int                    chroma_address_lo;                                      ///< Low address of Chroma buffer
    unsigned int                    luma_pitch;                                             ///< Luma horizontal pitch in bytes.
    unsigned int                    chroma_pitch;                                           ///< Chroma horizontal pitch in bytes.
    unsigned int                    reconstructed_picture_index;                            ///< index to picture storage (partition) in encode context buffer
    unsigned int                    allowed_max_bitstream_size;                             ///< maximum allowed bitstream output size for current encode task
    unsigned int                    reserved0;                                              ///< reserved, must be 0
} enc_encode_params_t;

/// H264 specific parameter package structure containing slice control parameters
#define ENC_H264__SLICE_CONTROL_MODE__VARIABLE_MBS          0x00000001                      ///< generate slices with variable MB sizes,
typedef struct _enc_h264_slice_control_s
{
    unsigned int                    slice_control_mode;                                     ///< slice control mode
    unsigned int                    num_slices;                                             ///< number of slices per frame
    struct _enc_h264_slice_info
    {
        unsigned int                num_mbs_per_slice;                                      ///< number of MBs per slice
    } slice_info[ENC__MAX_NUM_SLICES];
} enc_h264_slice_control_t;

/// H264 specific parameter package structure containing spec related miscellaneous parameters
typedef struct _enc_h264_spec_misc_s
{
    unsigned int                    constrained_intra_pred_flag;                            ///< same as constrained_intra_pred_flag syntax element in spec
    unsigned int                    entropy_coding_mode_flag;                               ///< same as entropy_coding_mode_flag syntax element in spec
    unsigned int                    cabac_init_idc;                                         ///< Same as cabc_init_idc syntax element in H.264 spec
    unsigned int                    transform_8x8_mode;                                     ///< enables 8x8 transforms
    unsigned int                    level_idc;                                              ///< the level idc
    unsigned int                    weighted_bipred_idc;                                    ///< same as weighted_pred_flag in the PPS in H264 spec. Only support 0(default) and 2(implicit)
    unsigned int                    direct_spatial_mv_pred_flag;                            ///< same as direct_spatial_mv_pred_flag in the slice header in H264 spec.
    unsigned int                    disable_deblocking_filter_idc;                          ///< 0: deblocking filter is enabled; 1: deblocking filter is disable; 2: deblocking filter is enabled but not allowed across slice boundary.
    int                             alpha_c0_offset_div2;                                   ///< slice_alpha_c0_offset_div2 in spec. only used if deblocking filter is not disabled
    int                             beta_offset_div2;                                       ///< slice_beta_offset_div2 in spec. only used if deblocking filter is not disabled
    int                             chroma_qp_index_offset;                                 ///< Cb QP offset used for deblocking purpose. Correspond to chroma_qp_index_offset used in deblocking in spec
    int                             second_chroma_qp_index_offset;                          ///< Cr QP offset used for deblocking purpose. Correspond to second_chroma_qp_index_offset used in deblocking in spec
} enc_h264_spec_misc_t;

/// Parameter package structure containing encode parameters for H264 encode
typedef struct _enc_h264_encode_params_s
{
    unsigned int                    input_pic_order_cnt;                                    ///< The absolute picture order count (i.e. PicOrderCnt() in the H.264 spec) of the input picture
    unsigned int                    is_reference;                                           ///< Is the current frame reference frame or not
    unsigned int                    num_active_references_l0;                               ///< number of active references in list0.
    unsigned int                    ref_list0[2];                                           ///< reference list0. The array index is reference picture index in list0 and the value is the index to array of reconstructed pictures built by IB_PARAM__RECONSTRUCTED_PICTURE IB packages.
    unsigned int                    num_active_references_l1;                               ///< number of active references in list1.
    unsigned int                    ref_list1[1];                                           ///< reference list1. The array index is reference picture index in list1 and the value is the index of array of reconstructed pictures built by IB_PARAM__RECONSTRUCTED_PICTURE IB packages.
} enc_h264_encode_params_t;

/// HEVC specific parameter package structure containing slice control parameters
#define ENC_HEVC__SLICE_CONTROL_MODE__VARIABLE_CTBS         0x00000001                      ///< generate slices with variable number of CTBs per slice segment
typedef struct _enc_hevc_slice_control_s
{
    unsigned int                    slice_control_mode;                                     ///< slice control mode
    unsigned int                    num_slice_segments;                                     ///< number of slice segments per frame
    struct _enc_hevc_slice_segment_info
    {
        unsigned int                num_ctbs_per_segment;                                   ///< number of CTBs per slice segment
        unsigned int                is_independent;                                         ///< 1: independent slice segment; 0: dependent slice segment
    } slice_segment_info[ENC__MAX_NUM_SLICES];
} enc_hevc_slice_control_t;

/// HEVC specific parameter package structure containing HEVC spec related miscellaneous parameters
typedef struct _enc_hevc_spec_misc_s
{
    unsigned int                    strong_intra_smoothing_enabled;                         ///< same as strong_intra_smoothing_enabled_flag syntax element in spec
    unsigned int                    constrained_intra_pred_enabled;                         ///< same as constrained_intra_pred_flag syntax element in spec
    unsigned int                    intra_pcm_enabled;                                      ///< encoder can choose to encode intra block as PCM
    unsigned int                    temporal_mvp_enabled;                                   ///< same as slice_temporal_mvp_enable_flag syntax element in spec

    unsigned int                    cabac_init_flag;                                        ///< same as cabac_init_flag syntax element in spec
    unsigned int                    cu_qp_delta_enabled;                                    ///< same as cu_qp_delta_enabled_flag syntax element in PPS
    unsigned int                    loop_filter_across_slices_enabled;                      ///< Loop filter across slices flag
    unsigned int                    deblocking_filter_disabled;                             ///< Deblocking filter disabled flag
    int                             beta_offset_div2;                                       ///< Deblocking parameter offsets for beta (divided by 2)
    int                             tc_offset_div2;                                         ///< Deblocking parameter offsets for tC (divided by 2)
    int                             cb_qp_offset;                                           ///< same as slice_cb_qp_offset syntax element in slice header
    int                             cr_qp_offset;                                           ///< same as slice_cr_qp_offset syntax element in slice header
    unsigned int                    disable_luma_sao;                                       ///< force disabling luma SAO
    unsigned int                    disable_chroma_sao;                                     ///< force disabling chroma SAO
    unsigned int                    diff_cu_qp_delta_depth;                                 ///< same as diff_cu_qp_delta_depth syntax element in PPS
    int                             pps_cb_qp_offset;                                       ///< same as pps_cb_qp_offset syntax element in PPS
    int                             pps_cr_qp_offset;                                       ///< same as pps_cr_qp_offset syntax element in PPS
} enc_hevc_spec_misc_t;

/// Parameter package structure containing encode parameters for HEVC encode
typedef struct _enc_hevc_encode_params_s
{
    unsigned int                    curr_poc;                                               ///< The picture order count (POC) of the current picture
    unsigned int                    is_reference;                                           ///< Is the current frame reference frame or not
    unsigned int                    num_active_references_l0;                               ///< number of active references in list0.
    unsigned int                    ref_list0[2];                                           ///< reference list0. The array index is reference picture index in list0 and the value is the index to array of reconstructed pictures built by IB_PARAM__RECONSTRUCTED_PICTURE IB packages.
    unsigned int                    num_active_references_l1;                               ///< number of active references in list1.
    unsigned int                    ref_list1[1];                                           ///< reference list1. The array index is reference picture index in list1 and the value is the index of array of reconstructed pictures built by IB_PARAM__RECONSTRUCTED_PICTURE IB packages.
} enc_hevc_encode_params_t;

/// AV1 specific parameter package structure containing AV1 spec related miscellaneous parameters
#define ENC_AV1__MV_PRECISION__ALLOW_HIGH_PRECISION         0x00                            ///< allow high precission mv. The final result is also determine by preset
#define ENC_AV1__MV_PRECISION__DISALLOW_HIGH_PRECISION      0x10                            ///< disallow high_precission_mv. 1/4 and 1/2 are allowed
#define ENC_AV1__MV_PRECISION__FORCE_INTEGER_MV             0x30                            ///< enable force_integer_mv

#define ENC_AV1__CDEF_MODE__DISABLE                         0                               ///< disable CDEF
#define ENC_AV1__CDEF_MODE__ENABLE_DEFAULT                  1                               ///< enable CDEF with default parameters.
typedef struct _enc_av1_spec_misc_s
{
    unsigned int                    palette_mode_enable;                                    ///< 1: enable palette mode; 0: disable palette mode
    unsigned int                    mv_precision;                                           ///< MV precission. valid values - ENC_AV1__MV_PRECISION__ALLOW_HIGH_PRECISION, ENC_AV1__MV_PRECISION__DISALLOW_HIGH_PRECISION, ENC_AV1__MV_PRECISION__FORCE_INTEGER_MV
    unsigned int                    cdef_mode;                                              ///< CDEF mode. Valid values - ENC_AV1__CDEF_MODE__DISABLE, ENC_AV1__CDEF_MODE__ENABLE_DEFAULT and ENC_AV1__CDEF_MODE__ENABLE_EXPLICIT
    unsigned int                    allow_intrabc;                                          ///< allow intrabc to be coded. Note that the intrabc is also determined by frame type and whether the intrabc map is provided.
    unsigned int                    disable_frame_end_update_cdf;                           ///< 1: disable frame end update CDF; 0: allow frame end update CDF
    unsigned int                    disallow_skip_mode;                                     ///< 1: skip_mode is not allowed in compound frame. 0: skip_mode is allowed in compound frame.
    int                             delta_q_y_dc;                                           ///< DeltaQYDc
    int                             delta_q_uv_dc;                                          ///< DeltaQUDc
    int                             delta_q_uv_ac;                                          ///< DeltaQUAc
    unsigned int                    use_ref_frame_mvs;                                      ///< 1: use reference frame mvs; 0: do not use reference frame mvs.
} enc_av1_spec_misc_t;

/// Parameter package structure containing encode parameters for AV1 encode
#define ENC_AV1__REFS_PER_FRAME                             7
typedef struct _enc_av1_encode_params_s
{
    unsigned int                    cur_order_hint;                                         ///< the order hint of the current frame.
    unsigned int                    is_reference;                                           ///< Is the current frame reference frame or not
    unsigned int                    reference_to_storage_map[ENC_AV1__REFS_PER_FRAME];      ///< reference to storage map. The array index is the value of (refFrame - LAST_FRAME).
                                                                                            ///< The value is reconstructed picture index in the list of reconstructed pictures that driver sent down.
    unsigned int                    reference_frame[2];                                     ///< The references used. If smaller than ENC_AV1__REFS_PER_FRAME, the value indicates that the correspoinding reference in reference_to_storage_map[] is valid as a reference.
                                                                                            ///< If valid, reference_frame[0] is the primary reference frame. Otherwise, primary reference frame is not used.
    unsigned int                    order_hint_bits;                                        ///< OrderHintBits of the order hints. 0: order hints are used as plain picture order counts.
} enc_av1_encode_params_t;

/// AV1 specific parameter package structure containing AV1 tile configuration parameters
#define ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_COLS             1                               ///< maximum supported number of tile columns.
#define ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_ROWS             16                              ///< maximum supported number of tile rows.

#define ENC_AV1__CONTEXT_UPDATE_TILE_ID_MODE__CUSTOMIZED    1                               ///< use the value specified in context_update_tile_id parameter
#define ENC_AV1__CONTEXT_UPDATE_TILE_ID_MODE__DEFAULT       2                               ///< decide by firmware.
typedef struct _enc_av1_tile_config_s
{
    unsigned int                    num_tile_cols;                                          ///< number of tile columns. Must be <= ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_COLS.
    unsigned int                    num_tile_rows;                                          ///< number of tile rows. Must be <= ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_ROWS.
    unsigned int                    tile_widths[ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_COLS];   ///< tile width in unit of SBs for each tile coloumn
    unsigned int                    tile_heights[ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_ROWS];  ///< tile height in unit of SBs for each tile rows
    unsigned int                    context_update_tile_id_mode;                            ///< The mode defined as ENC_AV1__CONTEXT_UPDATE_TILE_ID_MODE__*
    unsigned int                    context_update_tile_id;                                 ///< the context_update_tile_id syntax in AV1 spec.
    unsigned int                    tile_size_bytes_minus_1;                                ///< The tile_size_bytes_minus_1 syntax in AV1 spec. Only use if need firmware to code tile_group_obu()
} enc_av1_tile_config_t;

/// AV1 specific parameter package structure containing CDF default table parameters.
typedef struct _enc_cdf_default_table_s
{
    unsigned int                    use_cdf_default;                                        ///< 0: not use; 1: use
    unsigned int                    cdf_default_buffer_address_hi;                          ///< the high address of CDF default table buffer
    unsigned int                    cdf_default_buffer_address_lo;                          ///< the low address of CDF default table buffer
} enc_cdf_default_table_t;

// Parameter package structure containing bitstream instruction header
// This package is used to define the bitstream layout, it allows host to prepare the SPS/PPS/SEI/Sequence Header, etc
// and instruct FW to copy them to bitstream output buffer at proper position, modifying certain params as needed.
// It also allow host to pass in a template for slice header, instructing FW to insert the header/modifying certain params
// for each slice as needed. The bitstream instruction should be sent in as a continuous stream of instruction until signified by
// the end type. It is a requirement for host to only send in 1 stream of bitstream instruction for each encode task.
// Any extra stream of instructions will override the previous one.

// *** Common header instruction defines ***
#define ENC__BITSTREAM_INSTRUCTION__END                                             0x00000000  ///< Indicates instruction list end
#define ENC__BITSTREAM_INSTRUCTION__COPY                                            0x00000001  ///< Copy bitstream segment
#define ENC__BITSTREAM_INSTRUCTION__TEMPLATE_START                                  0x00000002  ///< Start of slice header template, any instructions between start/end will be inserted as slice header
#define ENC__BITSTREAM_INSTRUCTION__TEMPLATE_END                                    0x00000003  ///< End of slice header template
#define ENC__BITSTREAM_INSTRUCTION__ENCODE_FRAME                                    0x00000004  ///< Encoded bitstream should be located here

// *** HEVC header instruction defines ***
#define ENC_HEVC__BITSTREAM_INSTRUCTION__FIRST_SLICE                                0x00010001  ///< first_slice_segment_in_pic_flag syntax
#define ENC_HEVC__BITSTREAM_INSTRUCTION__DEPENDENT_SLICE_SEGMENT_FLAG               0x00010002  ///< dependent_slice_segment_flag syntax element
#define ENC_HEVC__BITSTREAM_INSTRUCTION__SLICE_QP_DELTA                             0x00010003  ///< slice_qp_delta syntaxes. Note that init_qp_minus26 will be always set to 0.
#define ENC_HEVC__BITSTREAM_INSTRUCTION__SAO_ENABLE                                 0x00010004  ///< slice: SAO luma/chroma enable flag
#define ENC_HEVC__BITSTREAM_INSTRUCTION__LOOP_FILTER_ACROSS_SLICES_ENABLE           0x00010005  ///< slice: loop filter across slice enable flag
#define ENC_HEVC__BITSTREAM_INSTRUCTION__SLICE_SEGMENT_ADDRESS                      0x00010006  ///< slice_segment_address only syntax element
#define ENC_HEVC__BITSTREAM_INSTRUCTION__DEPENDENT_SLICE_END                        0x00010007
#define ENC_HEVC__BITSTREAM_INSTRUCTION__SLICE_SEGMENT                              0x00010008

// *** H264 header instruction defines ***
#define ENC_H264__BITSTREAM_INSTRUCTION__FIRST_MB                                   0x00020000  ///< first_mb syntax
#define ENC_H264__BITSTREAM_INSTRUCTION__SLICE_QP_DELTA                             0x00020001  ///< slice_qp_delta syntaxes. Note that init_qp_minus26 will be always set to 0.

// *** AV1 header instruction defines ***
#define ENC_AV1__BITSTREAM_INSTRUCTION__OBU_START                                   0x00030002  ///< Mark the start of an OBU include obu_header(). payload defined in ENC_AV1_bitstream_instruction_obu_start_payload_t.
#define ENC_AV1__BITSTREAM_INSTRUCTION__OBU_SIZE                                    0x00030003  ///< instruct to code obu_size. No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__OBU_END                                     0x00030004  ///< Mark the end of an OBU. No payload. Firmware adds trailing_bits() if obu_type is OBU_FRAME_HEADER.
#define ENC_AV1__BITSTREAM_INSTRUCTION__ALLOW_HIGH_PRECISION_MV                     0x00030005  ///< Instruct to code allow_high_precision_mv. No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__DELTA_LF_PARAMS                             0x00030006  ///< Instruct to code delta_lf_params(). No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__READ_INTERPOLATION_FILTER                   0x00030007  ///< Instruct to code read_interpolation_filter( ). No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__LOOP_FILTER_PARAMS                          0x00030008  ///< Instruct to code loop_filter_params( ). No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__CONTEXT_UPDATE_TILE_ID                      0x00030009  ///< Instruct to code context_update_tile_id syntax. No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__BASE_Q_IDX                                  0x0003000a  ///< Instruct to code base_q_idx. No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__DELTA_Q_PARAMS                              0x0003000b  ///< Instruct to code delta_q_params( ). No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__CDEF_PARAMS                                 0x0003000c  ///< Instruct to code cdef_params( ). No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__READ_TX_MODE                                0x0003000d  ///< Instruct to code read_tx_mode( ). No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__TILE_GROUP_OBU                              0x0003000e  ///< Instruct to code tile_group_obu(). No payload. Firmware adds byte_alignment() if obu_type is OBU_FRAME.
#define ENC_AV1__BITSTREAM_INSTRUCTION__FORCE_INTEGER_MV                            0x0003000f  ///< Instruct to code force_integer_mv. No payload.
#define ENC_AV1__BITSTREAM_INSTRUCTION__SEGMENTATION_PARAMS                         0x00030010  ///< Instruct to code segmentation_params( ). No payload.

typedef struct _enc_bitstream_instruction_header_s
{
    unsigned int                    size;                                                   ///< The DWORD aligned size of entire package including the header and payload in bytes.
    unsigned int                    type;                                                   ///< the type of the package
} enc_bitstream_instruction_header_t;

typedef struct _enc_bitstream_instruction_copy_payload_s
{
    unsigned int                    num_bits;                                               ///< number of bits to copy
    unsigned int                    bitstream_data[1];                                      ///< should convert to unsigned int* to access bitstream data.
    ///< The data size is determined by num_bits. The memory size is aligned to DWORD.
} enc_bitstream_instruction_copy_payload_t;

#define ENC_AV1__OBU_TYPE___OBU_FRAME                                   1
#define ENC_AV1__OBU_TYPE___OBU_FRAME_HEADER                            2
#define ENC_AV1__OBU_TYPE___OBU_TILE_GROUP                              3

typedef struct _enc_av1_bitstream_instruction_obu_start_payload_s
{
    unsigned int                    obu_type;                                               ///< the type of the obu.
} enc_av1_bitstream_instruction_obu_start_payload_t;



#define ENC__INTRA_REFRESH_MODE__NONE                                   0                   ///< No intra refresh in current picture
#define ENC__INTRA_REFRESH_MODE__CTB_MB_ROWS                            1                   ///< do intra refresh in CTB/MB rows
#define ENC__INTRA_REFRESH_MODE__CTB_MB_COLUMNS                         2                   ///< do intra refresh in CTB/MB columns

/// Parameter package structure containing intra refresh settings
typedef struct _enc_intra_refresh_s
{
    unsigned int                    intra_refresh_mode;                                     ///< Intra refresh mode
    unsigned int                    offset;                                                 ///< the offset of rows or columns intra refresh starts with
    unsigned int                    region_size;                                            ///< number of rows or columns according to intraRefreshMode
} enc_intra_refresh_t;

/// structure of reconstructed picture parameters
/// each reconstructed picture will be sent in separately with following structure
/// it is resposbility of driver to make sure all required reoncstructed picture are sent in the same
/// task package. There should be no duplicate index for reconstructed pictures in the same task.
typedef struct _enc_reconstructed_picture_s
{
    unsigned int                    index;                                                  ///< index to identify the picture

    unsigned int                    address_hi;                                             ///< High address of the reconstructed picture
    unsigned int                    address_lo;                                             ///< Low address of the reconstructed picture

    unsigned int                    frame_context_buffer_addr_hi;                           ///< The high address of context buffer for the frame
    unsigned int                    frame_context_buffer_addr_lo;                           ///< The low address of context buffer for the frame

    unsigned int                    is_longterm;                                            ///< indicates whether the picture is marked as long term reference
} enc_reconstructed_picture_t;

typedef struct _enc_encode_context_buffer_s
{
    unsigned int                    encode_context_address_hi;                              ///< High address for encode context buffer
    unsigned int                    encode_context_address_lo;                              ///< Low address of encode context buffer
} enc_encode_context_buffer_t;


/// Parameter package structure containing video bitstream buffer parameters
#define ENC__VIDEO_BITSTREAM_BUFFER_MODE__LINEAR                        0
#define ENC__VIDEO_BITSTREAM_BUFFER_MODE__CIRCULAR                      1
typedef struct _enc_video_bitstream_buffer_s
{
    unsigned int                    mode;                                                   ///< video bitstream buffer mode
    unsigned int                    video_bitstream_buffer_address_hi;                      ///< high address of video bitstream buffer
    unsigned int                    video_bitstream_buffer_address_lo;                      ///< low address of video bitstream buffer
    unsigned int                    video_bitstream_buffer_size;                            ///< When mode is ENC__VIDEO_BITSTREAM_BUFFER_MODE__CIRCULAR, it is the size of video bitstream
                                                                                            ///< ring buffer in units of bytes. When mode is ENC__VIDEO_BITSTREAM_BUFFER_MODE__LINEAR,
                                                                                            ///< it is the maximum size of the bitstream data each encode job can output.
    unsigned int                    video_bitstream_data_offset;                            ///< Only valid when mode is ENC__VIDEO_BITSTREAM_BUFFER_MODE__LINEAR.
                                                                                            ///< the offset in the bitstream buffer from which the bitstream output starts.
} enc_video_bitstream_buffer_t;

/// Parameter package structure containing qp map information
///
/// The map holds one value per 16x16 block in raster order for every codec, so HEVC and AV1 can vary
/// the QP inside a 64x64 CTB/superblock. It is ENC__QP_MAP_WIDTH() x ENC__QP_MAP_HEIGHT() blocks.
/// A host with a coarser map repeats each value over the 16x16 blocks it covers.
/// HEVC/H264 values are in QP units, AV1 values are in q-index units.
/// ENC__QP_MAP__DELTA values are added to the picture QP; ENC__QP_MAP__ABSOLUTE values replace it.
/// Firmware clamps every resulting QP to the codec's range and to the picture's min/max QP.
/// HEVC applies the map at the PPS diff_cu_qp_delta_depth granularity: depth 0 or 1 averages the
/// blocks of each 64x64 or 32x32 quantization group. AV1 represents sub-64x64 variation with the 8
/// frame segments: when the blocks need more distinct offsets than the segments can hold, firmware
/// uses the nearest segment. With VBAQ on, VBAQ owns the AV1 segments, so the map is averaged per
/// 64x64 superblock and adds to VBAQ's offsets; H264/HEVC VBAQ combines with the full map.
/// The map applies to every encode in a task that carries this package with a qp_map_type other
/// than ENC__QP_MAP__NONE; the buffer address is then used as given.
#define ENC__QP_MAP__NONE                                               0
#define ENC__QP_MAP__DELTA                                              1
#define ENC__QP_MAP__ABSOLUTE                                           2

#define ENC__QP_MAP_FORMAT__INT16_Q7                                    0   ///< int16 per block with 7 fractional bits (value = QP * 128); block 2n in bits [15:0] of a DWORD, block 2n+1 in bits [31:16]
#define ENC__QP_MAP_FORMAT__INT8                                        1   ///< int8 per block, integer QP; four blocks per DWORD, lowest block index in bits [7:0]

#define ENC__QP_MAP_MAX_PITCH_DWORDS                                    4096

#define ENC__QP_MAP_BLOCK_SIZE(encode_standard)                         16  ///< the same for every encode_standard
#define ENC__QP_MAP_WIDTH(encode_standard, input_width)                 (((input_width) + ENC__QP_MAP_BLOCK_SIZE(encode_standard) - 1) / ENC__QP_MAP_BLOCK_SIZE(encode_standard))
#define ENC__QP_MAP_HEIGHT(encode_standard, input_height)               (((input_height) + ENC__QP_MAP_BLOCK_SIZE(encode_standard) - 1) / ENC__QP_MAP_BLOCK_SIZE(encode_standard))

typedef struct _enc_qp_map_s
{
    unsigned int                    qp_map_type;                                            ///< ENC__QP_MAP__*: 0: disable 1: Delta map, 2: Absolute map
    unsigned int                    qp_map_buffer_address_hi;                               ///< high address of qp map buffer
    unsigned int                    qp_map_buffer_address_lo;                               ///< low address of qp map buffer
    unsigned int                    qp_map_pitch;                                           ///< qp map buffer pitch size in unit of 32-bit (DWORD), at most ENC__QP_MAP_MAX_PITCH_DWORDS.
                                                                                            ///< if set to zero, firmware will treat the map as a buffer with each row aligned to 32-bit.
    unsigned int                    qp_map_format;                                          ///< ENC__QP_MAP_FORMAT__*: layout of each value in the map
} enc_qp_map_t;

/// Parameter package structure containing feedback buffer parameters
#define ENC__FEEDBACK_BUFFER_MODE__LINEAR                               0
#define ENC__FEEDBACK_BUFFER_MODE__MULTISLOT                            1
typedef struct _enc_feedback_buffer_s
{
    unsigned int                    mode;                                                   ///< indicates if feedback buffer is in circular mode
    unsigned int                    feedback_buffer_address_hi;                             ///< High address of feedback buffer
    unsigned int                    feedback_buffer_address_lo;                             ///< Low address of feedback buffer
    unsigned int                    feedback_buffer_size;                                   ///< Size of the feedback buffer in units of feedbacks.
    unsigned int                    feedback_data_size;                                     ///< Data size of a feedback.
} enc_feedback_buffer_t;

/// structure defines feedback parameters
typedef struct _enc_feedback_s
{
    // driver handshake
    unsigned int                    task_id;                                                ///< The task id identifying current task. It must be same as task_id of the corresponding enc_task_info_t
    unsigned int                    first_in_task;                                          ///< indicates current feedback is the first in current task
    unsigned int                    last_in_task;                                           ///< indicates current feedback is the last in current task
    unsigned int                    status;                                                 ///< warning, minor error, severe error, needs external reset...
    unsigned int                    has_bitstream;                                          ///< video stream present
    unsigned int                    bitstream_offset;                                       ///< bitstream start point inside bitstream ring
    unsigned int                    bitstream_size;                                         ///< size of the bitstream data including extra bytes and space for filler data.
    unsigned int                    filler_data_size;                                       ///< size of the filler data in bytes
    unsigned int                    extra_bytes;                                            ///< padding alignment
    unsigned int                    reserved0[3];                                           ///< reserved
    unsigned int                    written_subregions_count;                               ///< Subregions count for output metadata
    unsigned int                    error_code;                                             ///< Encode error code for output metadata
    unsigned int                    subregion_header_size;                                  ///< Subregion header size
    unsigned int                    metadata_feedback;                                      ///< indicates metadata feedback types. Firmware uses it internally for D3D12 video encode support.
    unsigned int                    bitstream_truncated;                                    ///< 0 - bitstream fit within the allocated bitstream buffer; 1 - bitstream was truncated to fit.
} enc_feedback_t;

/// Parameter package structure containing additional feedback buffer parameters
#define ENC__FEEDBACK_TYPE__NONE                                        0x00000000
#define ENC__FEEDBACK_TYPE__D3D12_METADATA                              0x00000001
#define ENC__FEEDBACK_TYPE__D3D12_METADATA_AV1                          0x00000002
#define ENC__FEEDBACK_TYPE__PERFORMANCE_PROFILING                       0x00000003

/// Performance profiling additional feedback payload
typedef struct _enc_performance_profiling_feedback_s
{
    unsigned int                    frameType;                  ///< Picture type (ENC__PICTURE_TYPE__*)
    unsigned int                    fw_overhead_cycles;         ///< Total FW overhead: pre-encode (IB→HW kickoff) + post-encode (HW done→feedback write)
    unsigned int                    enc_cycles;                 ///< Total HW encode cycles, all slices/tiles
    unsigned int                    enc_clk_mhz;                ///< Encoder clock frequency in MHz requested for this frame; 0 before the first request
} enc_performance_profiling_feedback_t;

typedef struct _enc_feedback_buffer_additional_s
{
    /// structure defines additional feedback parameters
    struct {
        unsigned int                feedback_type;                          ///< Feedback type
        unsigned int                feedback_data_size;                     ///< Feedback data size
    } additional_feedback_table[ENC__MAX_NUM_ADDITIONAL_FEEDBACKS];
} enc_feedback_buffer_additional_t;

/// Parameter package structure containing parameters for vulkan query buffer
typedef struct enc_query_buffer_s
{
    unsigned int                    query_buffer_address_hi;                ///< High address of query buffer
    unsigned int                    query_buffer_address_lo;                ///< Low address of query buffer
} enc_query_buffer_t;

/// Parameter package structure containing status defines for query status
#define ENC__VULKAN_QUERY_STATUS__NOT_READY                             0   ///< Picture is not encoded yet
#define ENC__VULKAN_QUERY_STATUS__OK                                    1   ///< Ready to query after frame is encoded
typedef struct enc_query_output_s
{
    unsigned int                    status;                                 ///< One of ENC__VULKAN_QUERY_STATUS__*
    unsigned int                    bitstream_offset;                       ///< Bitstream start point inside bitstream ring
    unsigned int                    bitstream_size;                         ///< Size of the bitstream data including extra bytes and space for filler data.
    unsigned int                    hasOverrides;                           ///< 0: No overrides in bitstream; 1: There are overrides in bitstream.
} enc_query_output_t;

typedef struct _enc_rate_ctl_session_init_s
{
    unsigned int                    rate_control_method;    ///< rate control method to be used
    unsigned int                    vbv_buffer_level;       ///< initial VBV buffer fullness
} enc_rate_ctl_session_init_t;

/// Rate Control parameters intended to be used for RC init for the selected layer
typedef struct _enc_rate_ctl_layer_init_s
{
    unsigned int                    target_bit_rate;                                ///< target bit rate
    unsigned int                    peak_bit_rate;                                  ///< peak bit rate
    unsigned int                    frame_rate_num;                                 ///< target frame rate (numerator)
    unsigned int                    frame_rate_den;                                 ///< target frame rate (denominator, 1 by default, this is support fractional frame rate)
    unsigned int                    vbv_buffer_size;                                ///< VBV buffer size
    unsigned int                    avg_target_bits_per_picture;                    ///< target average bits per picture
    unsigned int                    peak_bits_per_picture_integer;                  ///< integer part of the peak bits per picture
    unsigned int                    peak_bits_per_picture_fractional;               ///< fractional part of the peak bits per picture
} enc_rate_ctl_layer_init_t;

// rate control parameters intended to be used for rc init and sent in encode task for the selected layer when updated
typedef struct _enc_rate_ctl_per_picture_s
{
    int                             qp_I;                                           // the QP for I picture
    int                             qp_P;                                           // the QP for P picture
    int                             qp_B;                                           // the QP for B picture
    int                             min_qp_I;                                       // minimum QP value for I.
    int                             max_qp_I;                                       // maximum QP value for I.
    int                             min_qp_P;                                       // minimum QP value for P.
    int                             max_qp_P;                                       // maximum QP value for P.
    int                             min_qp_B;                                       // minimum QP value for B.
    int                             max_qp_B;                                       // maximum QP value for B.
    unsigned int                    max_au_size_I;                                  // maximum AU size in bits for I picture
    unsigned int                    max_au_size_P;                                  // maximum AU size in bits for P picture
    unsigned int                    max_au_size_B;                                  // maximum AU size in bits for B picture
    unsigned int                    enabled_filler_data;                            // enable filler data
    unsigned int                    skip_frame_enable;                              // enable skip frame for rate control
    unsigned int                    enforce_hrd;                                    // disable constraints on QP variation within a picture to meet HRD
    unsigned int                    qvbr_quality_level;                             // Quality level used in FW QVBR RC Mode
} enc_rate_ctl_per_picture_t;

#define ENC__VBAQ_MODE__NONE            0
#define ENC__VBAQ_MODE__AUTO            1
#define ENC__VBAQ_MODE__FRAME_ADAPTIVE  2

/// Parameter package structure containing quality parameters
typedef struct _enc_quality_params_s
{
    unsigned int                    vbaq_mode;                                      ///< variance based adaptive quantization mode
} enc_quality_params_t;

/// Parameter package structure containing Motion Vector hint map parameters
#define ENC__MV_HINT_MAP_MODE__NONE         0
#define ENC__MV_HINT_MAP_MODE__HARDWARE     1
typedef struct enc_mv_hint_map_s
{
    unsigned int                    map_mode;                                       ///< The map mode
    unsigned int                    map_address_hi;                                 ///< the high address of inter map
    unsigned int                    map_address_lo;                                 ///< the low address of inter map
    unsigned int                    hint_block_width;                               ///< hint block width in pixels
    unsigned int                    hint_block_height;                              ///< hint block height in pixels
    unsigned int                    hint_z_scan_order;                              ///< hint buffer scan order
} enc_mv_hint_map_t;

/// Following are the defines for size calculations of firmware internal buffers. The layout detials are supposed to be opaque to host.
/// Host should use these macros directly to calculate the buffer size for corresponding buffers without trying to interpret the layout of these buffers.
/// Firmware may change the layout of these buffers without notice.
/// The calculated buffer size should be treated as minimum required size for the corresponding buffer. Host can allocate larger buffer if needed,
/// but it is not allowed to allocate smaller buffer than the calculated size.

/// The buffer size of SW context referred by enc_session_package_t.sw_context_address_*.
#define ENC__SW_CONTEXT_BUFFER_SIZE 131072  // 128 * 1024

/// The buffer size of reconstructed picture referred by enc_reconstructed_picture_t.address_*.
#define ENC__CALCULATE_RECONSTRUCTED_PICTURE_BUFFER_SIZE(encode_standard, input_width, input_height, chroma_subsampling, bit_depth, total_buffer_size) \
{ \
    unsigned int width_alignment = 64; \
    unsigned int height_alignment = encode_standard == ENC__ENCODE_STANDARD__H264 ? 16 : 64; \
    unsigned int luma_size = ((input_width + width_alignment - 1) / width_alignment) * width_alignment * ((input_height + height_alignment - 1) / height_alignment) * height_alignment * bit_depth / 8; \
    total_buffer_size = luma_size * 3 / (chroma_subsampling == ENC__CHROMA_SUBSAMPLING__420 ? 2 : 1); \
}

/// The buffer size of frame context buffer referred by enc_reconstructed_picture_t.frame_context_buffer_addr_*.
#define ENC__CALCULATE_FRAME_CONTEXT_BUFFER_SIZE(encode_standard, input_width, input_height, total_buffer_size) \
{ \
    unsigned int metadata_size = 1024; \
    unsigned int cdf_table_size = encode_standard == ENC__ENCODE_STANDARD__AV1 ? 16384 : 0; \
    unsigned int width_alignment = encode_standard == ENC__ENCODE_STANDARD__H264 ? 16 : 64; \
    unsigned int height_alignment = encode_standard == ENC__ENCODE_STANDARD__H264 ? 16 : 64; \
    unsigned int mv_per_block_size = encode_standard == ENC__ENCODE_STANDARD__H264 ? 32 : (encode_standard == ENC__ENCODE_STANDARD__HEVC ? 256 : 1024); \
    unsigned int mv_buffer_size = ((input_width + width_alignment - 1) / width_alignment) * ((input_height + height_alignment - 1) / height_alignment) * mv_per_block_size; \
    total_buffer_size = metadata_size + cdf_table_size + mv_buffer_size; \
}

/// The buffer size of encode context buffer referred by enc_encode_context_buffer_t.encode_context_address_*.
#define ENC__CALCULATE_ENCODE_CONTEXT_BUFFER_SIZE(encode_standard, input_width, input_height, total_buffer_size) \
{ \
    unsigned int lambda_table_size = 256; \
    unsigned int scaling_list_size = 25856; \
    unsigned int width_alignment = encode_standard == ENC__ENCODE_STANDARD__H264 ? 16 : 64; \
    unsigned int height_alignment = encode_standard == ENC__ENCODE_STANDARD__H264 ? 16 : 64; \
    unsigned int qp_per_block_size = encode_standard == ENC__ENCODE_STANDARD__H264 ? 4 : 32; \
    unsigned int qp_buffer_size = 64 + ((input_width + width_alignment - 1) / width_alignment) * ((input_height + height_alignment - 1) / height_alignment) * qp_per_block_size; \
    total_buffer_size = lambda_table_size + scaling_list_size + qp_buffer_size; \
}

/// The buffer size of the QP map referred by enc_qp_map_t.qp_map_buffer_address_*.
/// qp_map_pitch is in DWORDs; zero selects rows packed to the next DWORD boundary.
#define ENC__CALCULATE_QP_MAP_BUFFER_SIZE(encode_standard, input_width, input_height, qp_map_format, qp_map_pitch, total_buffer_size) \
{ \
    unsigned int map_width = ENC__QP_MAP_WIDTH(encode_standard, input_width); \
    unsigned int map_height = ENC__QP_MAP_HEIGHT(encode_standard, input_height); \
    unsigned int bytes_per_block = (qp_map_format) == ENC__QP_MAP_FORMAT__INT8 ? 1 : 2; \
    unsigned int pitch_dwords = (qp_map_pitch) != 0 ? (qp_map_pitch) : (map_width * bytes_per_block + 3) / 4; \
    total_buffer_size = pitch_dwords * 4 * map_height; \
}

#pragma pack(pop)
