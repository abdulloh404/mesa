/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once
#pragma pack(push, 1)

/// IB Param Package Defines

/// Bit[31, 28]  : Interface         :   must be 2.
/// Bit[27, 24]  : Package category  :   0 - parameter package; 1 - operation package.
/// Bit[23, 20]  : Type              :   0 - Common; 1 - HEVC; 2 - H264; 3 - AV1;
/// Bit[19, 8]   : reserved
/// Bit[7, 0]    : Package type ID

#define IB_PARAM__H264_SPEC_MISC_INST                       0x20200001  ///< IB parameter - enc_h264_spec_misc_inst_t
#define IB_PARAM__AV1_SPEC_MISC_INST                        0x20300001  ///< IB parameter - enc_av1_spec_misc_inst_t
#define IB_PARAM__RECONSTRUCTED_PIC_OUTPUT_INST             0x20000001  ///< IB parameter - enc_reconstructed_pic_output_inst_t


/// H264 specific parameter package structure containing spec related miscellaneous parameters for instrumental use.
typedef struct _enc_h264_spec_misc_inst_s
{
    unsigned int                    intra_pcm_enable;                                       ///< encoder can choose to encode intra block as PCM
} enc_h264_spec_misc_inst_t;

/// AV1 specific parameter package structure containing AV1 spec related miscellaneous parameters for instrumental use.
#define ENC_AV1__CDEF_MODE__ENABLE_EXPLICIT                 2                               ///< enable CDEF with explicit parameter values.
typedef struct _enc_av1_spec_misc_inst_s
{
    unsigned int                    cdef_damping_minus_3;                                   ///< cdef_damping_minus_3 in AV1 spec. Valid only when cdef_mode = ENC_AV1__CDEF_MODE__ENABLE_EXPLICIT
    unsigned int                    cdef_y_pri_strength[4];                                 ///< cdef_y_pri_strength[] in AV1 spec. Valid only when cdef_mode = ENC_AV1__CDEF_MODE__ENABLE_EXPLICIT
    unsigned int                    cdef_y_sec_strength[4];                                 ///< cdef_y_sec_strength[] in AV1 spec. Valid only when cdef_mode = ENC_AV1__CDEF_MODE__ENABLE_EXPLICIT

    unsigned int                    input_loop_filter_param_enabled;                // 0: use default loop filter settings; 1: use specified loop filter settings
    unsigned int                    loop_filter_level[4];                           // loop_filter_level[4]. Indices: 0: horizontal; 1: vertical; 2: U; 3: V. Used when input_loop_filter_param_enabled == 1.
    unsigned int                    loop_filter_sharpness;                          // loop_filter_sharpness. Used when input_loop_filter_param_enabled == 1.
} enc_av1_spec_misc_inst_t;

/// Host reconstructed-picture dump: enable flag and patched host buffer base; FW copies tiled engine recon (layout from session macros).
typedef struct _enc_reconstructed_pic_output_inst_s
{
    unsigned int                    reconstructed_pic_output_enabled;                       ///< 1: enable dump to host buffer; 0: disabled
    unsigned int                    address_hi;                                           ///< Host buffer base, high dword (patched)
    unsigned int                    address_lo;                                           ///< Host buffer base, low dword (patched)
} enc_reconstructed_pic_output_inst_t;

#pragma pack(pop)
