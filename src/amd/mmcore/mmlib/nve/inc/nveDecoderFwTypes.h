/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace NveFirmware
{
    // IB structure
    enum
    {
        mmUVD_GPCOM_VCPU_CMD = 0x3bc3,        // driver/firmware interface command
        mmUVD_GPCOM_VCPU_DATA0 = 0x3bc4,      // driver/firmware interface data
        mmUVD_GPCOM_VCPU_DATA1 = 0x3bc5,      // driver/firmware interface data
        mmUVD_ENGINE_CNTL = 0x3bc6,           // UVD_ENGINE_CNTL
        mmUVD_ENGINE_CNTL_ENABLE = 0x1
    };

    // driver/firmware interface data
    struct UVD_GPCOM_VCPU_DATA0
    {
        union
        {
            struct
            {
                unsigned int DATA0;    // (rw) This is used together with UVD_GPCOM_VCPU_CMD to instruct the firmware to perform a task. Usually contains the address or data related to the operation.
            } data0;
            unsigned int u32All;
            int i32All;
            float f32All;
        };
    };


    // driver/firmware interface data
    struct UVD_GPCOM_VCPU_DATA1
    {
        union
        {
            struct
            {
                unsigned int  DATA1;    // (rw) This is used together with UVD_GPCOM_VCPU_CMD to instruct the firmware to perform a task. Usually contains the address or data related to the operation.
            } data1;
            unsigned int u32All;
            int i32All;
            float f32All;
        };
    };


    // UVD_ENGINE_CNTL
    struct UVD_ENGINE_CNTL
    {
        union
        {
            struct
            {
                unsigned int               ENGINE_START : 1; // (rw) Write '1' to start UVD engine
                unsigned int          ENGINE_START_MODE : 1; // (rw) 0 = UVD engine is started through ring buffer controller. 1 = UVD engine is started through register write. This is only used for debugging and validation purpose. For real application, this register field must be set to 0 and UVD engine is started through ring buffer controller.
                unsigned int        NJ_PF_HANDLE_ENABLE : 1; // (rw) 1'b1 - NACK!=0 is treated as page fault. 1'b0 - NACK!=0 is treated as unmapped tile, normal complete. For Non-JPEG
            } cntl;
            unsigned int u32All;
            int i32All;
            float f32All;
        };
    };

    struct UVD_GPCOM_VCPU_CMD
    {
        union
        {
            struct
            {
                unsigned int                   CMD_SEND : 1; // (rw) Write 0x0 to this bit will cause an interrupt to decoder's embedded CPU (VCPU)
                unsigned int                   CMD : 30; // (rw) Command to firmware:\0x0 : fence operation. Write UVD_GPCOM_VCPU_DATA1 to memory address pointed by UVD_GPCOM_VCPU_DATA0 and wait until the write is committed. \0x1 : Trap operation. Write UVD_GPCOM_VCPU_DATA0 to UVD_GPCOM_SYS_DATA0 and UVD_GPCOM_VCPU_DATA1 to UVD_GPCOM_SYS_DATA1 and Trap instruction code to UVD_GPCOM_SYS_CMD. \0x2 : Decoded picture buffer address for H.264/VC-1 engine.  Set address base of decoded picture buffer, which includes all reference frames and current frame decode buffer. Maximum buffer size that may be required is 12MB. The address is taken from UVD_GPCOM_VCPU_DATA0. \0x3 : Macroblock context buffer address. Set address base for the macroblock context buffer for H.264/VC-1 engines. Up to 17 buffers in continuous space. The address is taken from UVD_GPCOM_VCPU_DATA0. \0x4 : IT buffer address. Set address base of the IT surface. The address is taken from UVD_GPCOM_VCPU_DATA0. \0x5 : Display buffer address. Set address base of the H.264/VC-1 display buffer - UVD_DBW_ADR. The address is taken from UVD_GPCOM_VCPU_DATA0. \0x6 : EOD (End of Decoding) request. Message to firmware that the bitstream of H.264/VC-1 has been decoded even though the EOS token may not been found in the last access unit. \0x7 : Display buffer pitch register. Sets the display buffer pitch for H.264/VC-1 engine, which may different from image width, using the value in UVD_GPCOM_VCPU_DATA0. \0x8 : Display buffer tiling mode. Sets the tiling mode used for the display buffer using the value in UVD_GPCOM_VCPU_DATA0. Sets the UVD_ADDR_MODE.ADDR_MODE_DBW field. Tiling settings match the target register field. \0x9 : Input bitstream base address. Writes the base address of the input bitstream by writing the value in UVD_GPCOM_VCPU_DATA0 to UVD_LBSI_ADDR_0. \0xA : Input bitstream size. Writes the size of the input bitstream by writing the value in UVD_GPCOM_VCPU_DATA0 to UVD_LBSI_LEN_0. \0x10 : Surface Probe. Send surface-probe cycles to MC. There are up to 2 addresses can be specified by one command. One address is taken from UVD_GPCOM_VCPU_DATA0 and the other from UVD_GPCOM_VCPU_DATA1. If the value in the data register is 0, no probing will happen for this address. \0x11 : Wait for probe. Firmware will wait for all the probing cycles coming back before it releases RBC for the next PM4 command.
                unsigned int                 CMD_SOURCE : 1; // (rw) If HIGH it indicates the command came from RB, else the command came from IB.
            } cmd;
            unsigned int u32All;
            int i32All;
            float f32All;
        };
    };

    // IB Buffer Types
    enum
    {
        CMD_MSG_BUFFER = 0x00000000,             // MSG_BUFFER command
        CMD_DPB_BUFFER = 0x00000001,             // All VLD decoder
        CMD_DECODING_TARGET_BUFFER = 0x00000002, // Decode target buffer Always needed, points to a uvd_dt_buffer_t
        CMD_FEEDBACK_BUFFER = 0x00000003,        // Internal Feedback
        CMD_PROB_TBL_BUFFER = 0x00000004,        // VP9 only
        CMD_RESERVED1 = 0x00000005,              // Reserved for future use
        CMD_RESERVED2 = 0x00000006,              // Reserved for future use
        CMD_RESERVED3 = 0x00000007,              // Reserved for future use
        CMD_RESERVED4 = 0x00000008,              // Reserved for future use
        CMD_DRIVER_FENCE = 0x00000009,           // Fence command from the driver for sync
        CMD_SESSION_CONTEXT_BUFFER = 0x0000000a, // Session context buffer
        CMD_FENCE_BUFFER = 0x0000000b,           // Fence buffer
        CMD_FW_STATUS_BUFFER = 0x0000000c,       // Firmware status buffer
        CMD_COMMON_OP_BUFFER = 0x0000000d,       // Common operation descriptor (nve_common_op_*)
        CMD_BITSTREAM_BUFFER = 0x00000100,       //  H.264/H265/VP9/AV1
        CMD_IT_SCALING_TABLE_BUFFER = 0x00000204, // H265 only
        CMD_CONTEXT_BUFFER = 0x00000206,         // H264/H265/VP9/AV1

        CMD_POSTPROC_BUFFER = 0x00000207,        // Post processing parameters buffer for H264/H265/VP9/AV1
        CMD_POSTPROC_HIST_Y_BUFFER = 0x00000208, // Y histogram output buffer (POSTPROC_HIST_BUFFER_SIZE bytes) for H264/H265/VP9/AV1
        CMD_POSTPROC_HIST_U_BUFFER = 0x00000209, // U histogram output buffer (POSTPROC_HIST_BUFFER_SIZE bytes) for H264/H265/VP9/AV1
        CMD_POSTPROC_HIST_V_BUFFER = 0x0000020a, // V histogram output buffer (POSTPROC_HIST_BUFFER_SIZE bytes) for H264/H265/VP9/AV1
    };

    // H264 SPS/PPS flags
    enum
    {
        PPS_INFO_H264_ENTROPY_CODING_MODE_FLAG_SHIFT = 8,
        PPS_INFO_H264_PIC_ORDER_PRESENT_FLAG_SHIFT = 7,
        PPS_INFO_H264_WEIGHTED_PRED_FLAG_SHIFT = 6,
        PPS_INFO_H264_WEIGHTED_BIPRED_IDC_SHIFT = 4,
        PPS_INFO_H264_DEBLOCKING_FILTER_CONTROL_PRESENT_FLAG_SHIFT = 3,
        PPS_INFO_H264_CONSTRAINED_INTRA_PRED_FLAG_SHIFT = 2,
        PPS_INFO_H264_REDUNDANT_PIC_CNT_PRESENT_FLAG_SHIFT = 1,
        PPS_INFO_H264_TRANSFORM_8X8_MODE_FLAG_SHIFT = 0,

        PPS_INFO_H264_ENTROPY_CODING_MODE_FLAG_MASK = 0x00000100,
        PPS_INFO_H264_PIC_ORDER_PRESENT_FLAG_MASK = 0x00000080,
        PPS_INFO_H264_WEIGHTED_PRED_FLAG_MASK = 0x00000040,
        PPS_INFO_H264_WEIGHTED_BIPRED_IDC_MASK = 0x00000030,
        PPS_INFO_H264_DEBLOCKING_FILTER_CONTROL_PRESENT_FLAG_MASK = 0x00000008,
        PPS_INFO_H264_CONSTRAINED_INTRA_PRED_FLAG_MASK = 0x00000004,
        PPS_INFO_H264_REDUNDANT_PIC_CNT_PRESENT_FLAG_MASK = 0x00000002,
        PPS_INFO_H264_TRANSFORM_8X8_MODE_FLAG_MASK = 0x00000001,
    };

    enum
    {
        SPS_INFO_H264_FIRST_PICTURE_AFTER_SEEK_FLAG_SHIFT = 6,
        SPS_INFO_H264_GAPS_IN_FRAME_NUM_VALUE_ALLOWED_FLAG_SHIFT = 5,
        SPS_INFO_H264_RESIDUAL_COLOUR_TRANSFORM_FLAG_SHIFT = 4,
        SPS_INFO_H264_DELTA_PIC_ORDER_ALWAYS_ZERO_FLAG_SHIFT = 3,
        SPS_INFO_H264_FRAME_MBS_ONLY_FLAG_SHIFT = 2,
        SPS_INFO_H264_MB_ADAPTIVE_FRAME_FIELD_FLAG_SHIFT = 1,
        SPS_INFO_H264_DIRECT_8X8_INFERENCE_FLAG_SHIFT = 0,

        SPS_INFO_H264_FIRST_PICTURE_AFTER_SEEK_FLAG_MASK = 0x00000040,
        SPS_INFO_H264_GAPS_IN_FRAME_NUM_VALUE_ALLOWED_FLAG_MASK = 0x00000020,
        SPS_INFO_H264_RESIDUAL_COLOUR_TRANSFORM_FLAG_MASK = 0x00000010,
        SPS_INFO_H264_DELTA_PIC_ORDER_ALWAYS_ZERO_FLAG_MASK = 0x00000008,
        SPS_INFO_H264_FRAME_MBS_ONLY_FLAG_MASK = 0x00000004,
        SPS_INFO_H264_MB_ADAPTIVE_FRAME_FIELD_FLAG_MASK = 0x00000002,
        SPS_INFO_H264_DIRECT_8X8_INFERENCE_FLAG_MASK = 0x00000001
    };

    // HEVC SPS flags
    enum
    {
        SPS_INFO_HEVC_VAAPI_DIRECT_REFLIST_FLAG_SHIFT = 10,
        SPS_INFO_HEVC_NA_REF_CZ_WORKAROUND_FLAG_SHIFT = 9,
        SPS_INFO_HEVC_SEPARATE_COLOUR_PLANE_FLAG_SHIFT = 8,
        SPS_INFO_HEVC_STRONG_INTRA_SMOOTHING_ENABLED_FLAG_SHIFT = 7,
        SPS_INFO_HEVC_SPS_TEMPORAL_MVP_ENABLED_FLAG_SHIFT = 6,
        SPS_INFO_HEVC_LONG_TERM_REF_PICS_PRESENT_FLAG_SHIFT = 5,
        SPS_INFO_HEVC_PCM_LOOP_FILTER_DISABLE_FLAG_SHIFT = 4,
        SPS_INFO_HEVC_PCM_ENABLED_FLAG_SHIFT = 3,
        SPS_INFO_HEVC_SAMPLE_ADAPTIVE_OFFSET_ENABLED_FLAG_SHIFT = 2,
        SPS_INFO_HEVC_AMP_ENABLED_FLAG_SHIFT = 1,
        SPS_INFO_HEVC_SCALING_LIST_ENABLED_FLAG_SHIFT = 0,

        SPS_INFO_HEVC_VAAPI_DIRECT_REFLIST_FLAG_MASK = 0x00000400,
        SPS_INFO_HEVC_NA_REF_CZ_WORKAROUND_FLAG_MASK = 0x00000200,
        SPS_INFO_HEVC_SEPARATE_COLOUR_PLANE_FLAG_MASK = 0x00000100,
        SPS_INFO_HEVC_STRONG_INTRA_SMOOTHING_ENABLED_FLAG_MASK = 0x00000080,
        SPS_INFO_HEVC_SPS_TEMPORAL_MVP_ENABLED_FLAG_MASK = 0x00000040,
        SPS_INFO_HEVC_LONG_TERM_REF_PICS_PRESENT_FLAG_MASK = 0x00000020,
        SPS_INFO_HEVC_PCM_LOOP_FILTER_DISABLE_FLAG_MASK = 0x00000010,
        SPS_INFO_HEVC_PCM_ENABLED_FLAG_MASK = 0x00000008,
        SPS_INFO_HEVC_SAMPLE_ADAPTIVE_OFFSET_ENABLED_FLAG_MASK = 0x00000004,
        SPS_INFO_HEVC_AMP_ENABLED_FLAG_MASK = 0x00000002,
        SPS_INFO_HEVC_SCALING_LIST_ENABLED_FLAG_MASK = 0x00000001
    };


    // HEVC PPS flags
    enum
    {
        PPS_INFO_HEVC_CHROMA_QP_OFFSET_LIST_ENABLED_FLAG_SHIFT = 22,
        PPS_INFO_HEVC_CROSS_COMPONENT_PREDICTION_ENABLED_FLAG_SHIFT = 21,
        PPS_INFO_HEVC_RANGE_EXTENSION_PRESENT_FLAG_SHIFT = 20,
        PPS_INFO_HEVC_SLICE_SEGMENT_HEADER_EXTENSION_PRESENT_FLAG_SHIFT = 19,
        PPS_INFO_HEVC_LISTS_MODIFICATION_PRESENT_FLAG_SHIFT = 18,
        PPS_INFO_HEVC_PPS_DEBLOCKING_FILTER_DISABLED_FLAG_SHIFT = 17,
        PPS_INFO_HEVC_DEBLOCKING_FILTER_OVERRIDE_ENABLED_FLAG_SHIFT = 16,
        PPS_INFO_HEVC_PPS_LOOP_FILTER_ACROSS_SLICES_ENABLED_FLAG_SHIFT = 15,
        PPS_INFO_HEVC_LOOP_FILTER_ACROSS_TILES_ENABLED_FLAG_SHIFT = 14,
        PPS_INFO_HEVC_UNIFORM_SPACING_FLAG_SHIFT = 13,
        PPS_INFO_HEVC_ENTROPY_CODING_SYNC_ENABLED_FLAG_SHIFT = 12,
        PPS_INFO_HEVC_TILES_ENABLED_FLAG_SHIFT = 11,
        PPS_INFO_HEVC_TRANSQUANT_BYPASS_ENABLED_FLAG_SHIFT = 10,
        PPS_INFO_HEVC_WEIGHTED_BIPRED_FLAG_SHIFT = 9,
        PPS_INFO_HEVC_WEIGHTED_PRED_FLAG_SHIFT = 8,
        PPS_INFO_HEVC_PPS_SLICE_CHROMA_QP_OFFSETS_PRESENT_FLAG_SHIFT = 7,
        PPS_INFO_HEVC_CU_QP_DELTA_ENABLED_FLAG_SHIFT = 6,
        PPS_INFO_HEVC_TRANSFORM_SKIP_ENABLED_FLAG_SHIFT = 5,
        PPS_INFO_HEVC_CONSTRAINED_INTRA_PRED_FLAG_SHIFT = 4,
        PPS_INFO_HEVC_CABAC_INIT_PRESENT_FLAG_SHIFT = 3,
        PPS_INFO_HEVC_SIGN_DATA_HIDING_ENABLE_FLAG_SHIFT = 2,
        PPS_INFO_HEVC_OUTPUT_FLAG_PRESENT_FLAG_SHIFT = 1,
        PPS_INFO_HEVC_DEPENDENT_SLICE_SEGMENTS_ENABLED_FLAG_SHIFT = 0,

        PPS_INFO_HEVC_CHROMA_QP_OFFSET_LIST_ENABLED_FLAG_MASK = 0x00400000,
        PPS_INFO_HEVC_CROSS_COMPONENT_PREDICTION_ENABLED_FLAG_MASK = 0x00200000,
        PPS_INFO_HEVC_RANGE_EXTENSION_PRESENT_FLAG_MASK = 0x00100000,
        PPS_INFO_HEVC_SLICE_SEGMENT_HEADER_EXTENSION_PRESENT_FLAG_MASK = 0x00080000,
        PPS_INFO_HEVC_LISTS_MODIFICATION_PRESENT_FLAG_MASK = 0x00040000,
        PPS_INFO_HEVC_PPS_DEBLOCKING_FILTER_DISABLED_FLAG_MASK = 0x00020000,
        PPS_INFO_HEVC_DEBLOCKING_FILTER_OVERRIDE_ENABLED_FLAG_MASK = 0x00010000,
        PPS_INFO_HEVC_PPS_LOOP_FILTER_ACROSS_SLICES_ENABLED_FLAG_MASK = 0x00008000,
        PPS_INFO_HEVC_LOOP_FILTER_ACROSS_TILES_ENABLED_FLAG_MASK = 0x00004000,
        PPS_INFO_HEVC_UNIFORM_SPACING_FLAG_MASK = 0x00002000,
        PPS_INFO_HEVC_ENTROPY_CODING_SYNC_ENABLED_FLAG_MASK = 0x00001000,
        PPS_INFO_HEVC_TILES_ENABLED_FLAG_MASK = 0x00000800,
        PPS_INFO_HEVC_TRANSQUANT_BYPASS_ENABLED_FLAG_MASK = 0x00000400,
        PPS_INFO_HEVC_WEIGHTED_BIPRED_FLAG_MASK = 0x00000200,
        PPS_INFO_HEVC_WEIGHTED_PRED_FLAG_MASK = 0x00000100,
        PPS_INFO_HEVC_PPS_SLICE_CHROMA_QP_OFFSETS_PRESENT_FLAG_MASK = 0x00000080,
        PPS_INFO_HEVC_CU_QP_DELTA_ENABLED_FLAG_MASK = 0x00000040,
        PPS_INFO_HEVC_TRANSFORM_SKIP_ENABLED_FLAG_MASK = 0x00000020,
        PPS_INFO_HEVC_CONSTRAINED_INTRA_PRED_FLAG_MASK = 0x00000010,
        PPS_INFO_HEVC_CABAC_INIT_PRESENT_FLAG_MASK = 0x00000008,
        PPS_INFO_HEVC_SIGN_DATA_HIDING_ENABLE_FLAG_MASK = 0x00000004,
        PPS_INFO_HEVC_OUTPUT_FLAG_PRESENT_FLAG_MASK = 0x00000002,
        PPS_INFO_HEVC_DEPENDENT_SLICE_SEGMENTS_ENABLED_FLAG_MASK = 0x00000001
    };

    // VP9 Frame header flags
    enum
    {
        FRAME_HDR_INFO_VP9_USE_PREV_IN_FIND_MV_REFS_SHIFT = 13,
        FRAME_HDR_INFO_VP9_MODE_REF_DELTA_UPDATE_SHIFT = 12,
        FRAME_HDR_INFO_VP9_MODE_REF_DELTA_ENABLED_SHIFT = 11,
        FRAME_HDR_INFO_VP9_SEGMENTATION_UPDATE_DATA_SHIFT = 10,
        FRAME_HDR_INFO_VP9_SEGMENTATION_TEMPORAL_UPDATE_SHIFT = 9,
        FRAME_HDR_INFO_VP9_SEGMENTATION_UPDATE_MAP_SHIFT = 8,
        FRAME_HDR_INFO_VP9_SEGMENTATION_ENABLED_SHIFT = 7,
        FRAME_HDR_INFO_VP9_FRAME_PARALLEL_DECODING_MODE_SHIFT = 6,
        FRAME_HDR_INFO_VP9_REFRESH_FRAME_CONTEXT_SHIFT = 5,
        FRAME_HDR_INFO_VP9_ALLOW_HIGH_PRECISION_MV_SHIFT = 4,
        FRAME_HDR_INFO_VP9_INTRA_ONLY_SHIFT = 3,
        FRAME_HDR_INFO_VP9_ERROR_RESILIENT_MODE_SHIFT = 2,
        FRAME_HDR_INFO_VP9_FRAME_TYPE_SHIFT = 1,
        FRAME_HDR_INFO_VP9_SHOW_EXISTING_FRAME_SHIFT = 0,

        FRAME_HDR_INFO_VP9_USE_PREV_IN_FIND_MV_REFS_MASK = 0x00002000,
        FRAME_HDR_INFO_VP9_MODE_REF_DELTA_UPDATE_MASK = 0x00001000,
        FRAME_HDR_INFO_VP9_MODE_REF_DELTA_ENABLED_MASK = 0x00000800,
        FRAME_HDR_INFO_VP9_SEGMENTATION_UPDATE_DATA_MASK = 0x00000400,
        FRAME_HDR_INFO_VP9_SEGMENTATION_TEMPORAL_UPDATE_MASK = 0x00000200,
        FRAME_HDR_INFO_VP9_SEGMENTATION_UPDATE_MAP_MASK = 0x00000100,
        FRAME_HDR_INFO_VP9_SEGMENTATION_ENABLED_MASK = 0x00000080,
        FRAME_HDR_INFO_VP9_FRAME_PARALLEL_DECODING_MODE_MASK = 0x00000040,
        FRAME_HDR_INFO_VP9_REFRESH_FRAME_CONTEXT_MASK = 0x00000020,
        FRAME_HDR_INFO_VP9_ALLOW_HIGH_PRECISION_MV_MASK = 0x00000010,
        FRAME_HDR_INFO_VP9_INTRA_ONLY_MASK = 0x00000008,
        FRAME_HDR_INFO_VP9_ERROR_RESILIENT_MODE_MASK = 0x00000004,
        FRAME_HDR_INFO_VP9_FRAME_TYPE_MASK = 0x00000002,
        FRAME_HDR_INFO_VP9_SHOW_EXISTING_FRAME_MASK = 0x00000001
    };

    // AV1 Frame header flags
    enum
    {
        FRAME_HDR_INFO_AV1_DISABLE_REF_FRAME_MVS_SHIFT = 31,
        FRAME_HDR_INFO_AV1_SKIP_REFERENCE_UPDATE_SHIFT = 30,
        FRAME_HDR_INFO_AV1_SWITCHABLE_SKIP_MODE_SHIFT = 29,
        FRAME_HDR_INFO_AV1_DELTA_LF_MULTI_SHIFT = 28,
        FRAME_HDR_INFO_AV1_SEGMENTATION_TEMPORAL_UPDATE_SHIFT = 27,
        FRAME_HDR_INFO_AV1_SEGMENTATION_UPDATE_MAP_SHIFT = 26,
        FRAME_HDR_INFO_AV1_SEGMENTATION_ENABLED_SHIFT = 25,
        FRAME_HDR_INFO_AV1_REDUCED_TX_SET_USED_SHIFT = 24,
        FRAME_HDR_INFO_AV1_DELTA_LF_PRESENT_FLAG_SHIFT = 23,
        FRAME_HDR_INFO_AV1_DELTA_Q_PRESENT_FLAG_SHIFT = 22,
        FRAME_HDR_INFO_AV1_MODE_REF_DELTA_UPDATE_SHIFT = 21,
        FRAME_HDR_INFO_AV1_MODE_REF_DELTA_ENABLED_SHIFT = 20,
        FRAME_HDR_INFO_AV1_CUR_FRAME_FORCE_INTEGER_MV_SHIFT = 19,
        FRAME_HDR_INFO_AV1_ALLOW_SCREEN_CONTENT_TOOLS_SHIFT = 18,
        FRAME_HDR_INFO_AV1_ALLOW_REF_FRAME_MVS_SHIFT = 17,
        FRAME_HDR_INFO_AV1_ENABLE_JNT_COMP_SHIFT = 16,
        FRAME_HDR_INFO_AV1_ENABLE_ORDER_HINT_SHIFT = 15,
        FRAME_HDR_INFO_AV1_ENABLE_DUAL_FILTER_SHIFT = 14,
        FRAME_HDR_INFO_AV1_ALLOW_WARPED_MOTION_SHIFT = 13,
        FRAME_HDR_INFO_AV1_ENABLE_MASKED_COMPOUND_SHIFT = 12,
        FRAME_HDR_INFO_AV1_ENABLE_INTERINTRA_COMPOUND_SHIFT = 11,
        FRAME_HDR_INFO_AV1_ENABLE_INTRA_EDGE_FILTER_SHIFT = 10,
        FRAME_HDR_INFO_AV1_ENABLE_FILTER_INTRA_SHIFT = 9,
        FRAME_HDR_INFO_AV1_USING_QMATRIX_SHIFT = 8,
        FRAME_HDR_INFO_AV1_SKIP_MODE_FLAG_SHIFT = 7,
        FRAME_HDR_INFO_AV1_MONOCHROME_SHIFT = 6,
        FRAME_HDR_INFO_AV1_ALLOW_HIGH_PRECISION_MV_SHIFT = 5,
        FRAME_HDR_INFO_AV1_ALLOW_INTRABC_SHIFT = 4,
        FRAME_HDR_INFO_AV1_INTRA_ONLY_SHIFT = 3,
        FRAME_HDR_INFO_AV1_REFRESH_FRAME_CONTEXT_SHIFT = 2,
        FRAME_HDR_INFO_AV1_DISABLE_CDF_UPDATE_SHIFT = 1,
        FRAME_HDR_INFO_AV1_SHOW_FRAME_SHIFT = 0,

        FRAME_HDR_INFO_AV1_DISABLE_REF_FRAME_MVS_MASK = 0x80000000,
        FRAME_HDR_INFO_AV1_SKIP_REFERENCE_UPDATE_MASK = 0x40000000,
        FRAME_HDR_INFO_AV1_SWITCHABLE_SKIP_MODE_MASK = 0x20000000,
        FRAME_HDR_INFO_AV1_DELTA_LF_MULTI_MASK = 0x10000000,
        FRAME_HDR_INFO_AV1_SEGMENTATION_TEMPORAL_UPDATE_MASK = 0x08000000,
        FRAME_HDR_INFO_AV1_SEGMENTATION_UPDATE_MAP_MASK = 0x04000000,
        FRAME_HDR_INFO_AV1_SEGMENTATION_ENABLED_MASK = 0x02000000,
        FRAME_HDR_INFO_AV1_REDUCED_TX_SET_USED_MASK = 0x01000000,
        FRAME_HDR_INFO_AV1_DELTA_LF_PRESENT_FLAG_MASK = 0x00800000,
        FRAME_HDR_INFO_AV1_DELTA_Q_PRESENT_FLAG_MASK = 0x00400000,
        FRAME_HDR_INFO_AV1_MODE_REF_DELTA_UPDATE_MASK = 0x00200000,
        FRAME_HDR_INFO_AV1_MODE_REF_DELTA_ENABLED_MASK = 0x00100000,
        FRAME_HDR_INFO_AV1_CUR_FRAME_FORCE_INTEGER_MV_MASK = 0x00080000,
        FRAME_HDR_INFO_AV1_ALLOW_SCREEN_CONTENT_TOOLS_MASK = 0x00040000,
        FRAME_HDR_INFO_AV1_ALLOW_REF_FRAME_MVS_MASK = 0x00020000,
        FRAME_HDR_INFO_AV1_ENABLE_JNT_COMP_MASK = 0x00010000,
        FRAME_HDR_INFO_AV1_ENABLE_ORDER_HINT_MASK = 0x00008000,
        FRAME_HDR_INFO_AV1_ENABLE_DUAL_FILTER_MASK = 0x00004000,
        FRAME_HDR_INFO_AV1_ALLOW_WARPED_MOTION_MASK = 0x00002000,
        FRAME_HDR_INFO_AV1_ENABLE_MASKED_COMPOUND_MASK = 0x00001000,
        FRAME_HDR_INFO_AV1_ENABLE_INTERINTRA_COMPOUND_MASK = 0x00000800,
        FRAME_HDR_INFO_AV1_ENABLE_INTRA_EDGE_FILTER_MASK = 0x00000400,
        FRAME_HDR_INFO_AV1_ENABLE_FILTER_INTRA_MASK = 0x00000200,
        FRAME_HDR_INFO_AV1_USING_QMATRIX_MASK = 0x00000100,
        FRAME_HDR_INFO_AV1_SKIP_MODE_FLAG_MASK = 0x00000080,
        FRAME_HDR_INFO_AV1_MONOCHROME_MASK = 0x00000040,
        FRAME_HDR_INFO_AV1_ALLOW_HIGH_PRECISION_MV_MASK = 0x00000020,
        FRAME_HDR_INFO_AV1_ALLOW_INTRABC_MASK = 0x00000010,
        FRAME_HDR_INFO_AV1_INTRA_ONLY_MASK = 0x00000008,
        FRAME_HDR_INFO_AV1_REFRESH_FRAME_CONTEXT_MASK = 0x00000004,
        FRAME_HDR_INFO_AV1_DISABLE_CDF_UPDATE_MASK = 0x00000002,
        FRAME_HDR_INFO_AV1_SHOW_FRAME_MASK = 0x00000001
    };

    // UVD stream types
    enum
    {
        UVD_CODEC_H264 = 0x00000000,
        UVD_CODEC_MJPEG = 0x00000008,
        UVD_CODEC_H265 = 0x00000010,
        UVD_CODEC_VP9 = 0x00000011,
        UVD_CODEC_AV1 = 0x00000013,
    };
    // UVD message types
    enum
    {
        MSG_CREATE = 0x00000000,
        MSG_DECODE = 0x00000001,
        MSG_DESTROY = 0x00000002,
    };

    enum
    {
        DPB_MODEL_WORST_CASE = 0x0, // Worst case DPB allocation which maybe used for non reference frames. Firmware will partition buffer as needed.
        DPB_MODEL_TIER1 = 0x1, // DPB will hold only reference frames using a texture array. Firmware will partition as needed.
        DPB_MODEL_TIER2 = 0x2, // Only required reference frames are passed to firmware using array of textures.
    };

    //  Buffer sizes
    static const unsigned int  HW_CONTEXT_BUFFER_SIZE_MAX = 600 * 1024 * 1024; // 600MB to support 8K
    static const unsigned int  HW_CONTEXT_BUFFER_SIZE_UHD = 150 * 1024 * 1024; // 150MB to support UHD
    static const unsigned int  HW_CONTEXT_BUFFER_SIZE_HD  = 100 * 1024 * 1024; // 100MB to support HD or lower
    static const unsigned int  SESSION_CONTEXT_BUFFER_SIZE = 128 * 1024;
    static const unsigned int  DPB_WORST_CASE_BUFFER_SIZE = 4096 * 3000 * 3 / 2 * 9 * 3 / 2;
    static const unsigned int  DPB_WORST_CASE_BUFFER_SIZE_8K = 7680 * 4320 * 3 / 2 * 9 * 3 / 2;


    // Buffers definitions

	// DPB AOT structure for tier2 model
    static const unsigned int  MAX_DPB_ENTRIES = 16;    // Max DPB entries of reference frames for tier2 model.
    typedef struct dpb_tier2_s {
        unsigned int        dpbConfigFlags;             ///< Config flags
        unsigned int        dpbLumaPitch;               ///< DPB current frame luma pitch
        unsigned int        dpbLumaAlignedHeight;       ///< DPB current frame luma aligned height
        unsigned int        dpbLumaAlignedSize;         ///< DPB current frame luma depth pitch
        unsigned int        dpbChromaPitch;             ///< DPB current frame chroma pitch
        unsigned int        dpbChromaAlignedHeight;     ///< DPB current frame chroma aligned height
        unsigned int        dpbChromaAlignedSize;       ///< DPB current frame chroma depth pitch

        unsigned int        dpbArraySize;               ///< Number of supplied DPB slots, including invalid entries.

        unsigned int        dpbCurrLo;                  ///< DPB current frame address lo
        unsigned int        dpbCurrHi;                  ///< DPB current frame address hi
        unsigned int        dpbAddrLo[MAX_DPB_ENTRIES]; ///< DPB ref frame address lo
        unsigned int        dpbAddrHi[MAX_DPB_ENTRIES]; ///< DPB ref frame address hi
    } dpb_tier2_t;

    // Decode target descriptor, pointed to by CMD_DECODING_TARGET_BUFFER.
    typedef struct uvd_dt_buffer_s
    {
        unsigned int size;              // sizeof(uvd_dt_buffer_t); lets the descriptor grow without breaking the interface
        unsigned int dt_luma_addr_lo;   // decode target luma plane VA, low 32 bits
        unsigned int dt_luma_addr_hi;   // decode target luma plane VA, high 32 bits
        unsigned int dt_chroma_addr_lo; // decode target chroma (CbCr) or Cb plane VA, low 32 bits; 0 for single-plane targets
        unsigned int dt_chroma_addr_hi; // decode target chroma (CbCr) or Cb plane VA, high 32 bits
        unsigned int dt_chroma2_addr_lo; // decode target Cr plane VA (3-plane / planar 4:4:4 output), low 32 bits; 0 if no separate Cr plane
        unsigned int dt_chroma2_addr_hi; // decode target Cr plane VA, high 32 bits
        unsigned int reserved[1];        // total size stays 32 bytes
    } uvd_dt_buffer_t;

    // AV1 specific structures
    typedef enum {
        AV1_IDENTITY = 0,
        AV1_TRANSLATION = 1,
        AV1_ROTZOOM = 2,
        AV1_AFFINE = 3,
        AV1_HORTRAPEZOID = 4,
        AV1_VERTRAPEZOID = 5,
        AV1_HOMOGRAPHY = 6,
        AV1_TRANS_TYPES = 7,
    } transformation_type_e;

    typedef struct {
        transformation_type_e wmtype;
        int wmmat[8];
        short alpha, beta, gamma, delta;
    } warped_motion_params_t;

    typedef struct {
        unsigned char   apply_grain;

        unsigned char scaling_points_y[14][2];
        unsigned char num_y_points;

        unsigned char scaling_points_cb[10][2];
        unsigned char num_cb_points;

        unsigned char scaling_points_cr[10][2];
        unsigned char num_cr_points;

        unsigned char scaling_shift;

        unsigned char ar_coeff_lag;

        signed char ar_coeffs_y[24];
        signed char ar_coeffs_cb[25];
        signed char ar_coeffs_cr[25];

        unsigned char ar_coeff_shift;

        unsigned char cb_mult;
        unsigned char cb_luma_mult;
        unsigned short cb_offset;

        unsigned char cr_mult;
        unsigned char cr_luma_mult;
        unsigned short cr_offset;

        unsigned char overlap_flag;

        unsigned char clip_to_restricted_range;

        unsigned char bit_depth_minus_8;

        unsigned char chroma_scaling_from_luma;

        unsigned char grain_scale_shift;

        unsigned short random_seed;
    } film_grain_params_t;

    typedef struct av1_tile_info_s {
        unsigned int offset;
        unsigned int size;
    } av1_tile_info_t;


    typedef struct uvd_msg_s
    {
        unsigned int size;                          // structure size. For version control
        unsigned int msg_type;                      // message id
        unsigned int stream_handle;                 // unique identifier of the stream
        unsigned int status_report_feedback_number; // Number will be put back to the feedback buffer

        union
        {
            struct
            {
                unsigned int stream_type;
                unsigned int session_flags; // Per session flag. Used to turn on/off different features
                unsigned int asic_id;       // TBD: pack family id, chip id, rev id info.
                unsigned int width_in_samples;
                unsigned int height_in_samples;
                unsigned int dpb_buffer;
                unsigned int dpb_size;
                unsigned int dpb_model;
                unsigned int version_info; // For runtime version control.
            } create;

            struct
            {
                unsigned int stream_type; // The information are duplicated in order to handle context lost
                unsigned int decode_flags;
                unsigned int width_in_samples;
                unsigned int height_in_samples;

                unsigned int dpb_buffer;   // placeholder is intended to be used by firmware
                unsigned int dpb_size;     // decoded picture buffer + MB context buffer + IT surface
                unsigned int dpb_model;    // buffer allocation model
                unsigned int dpb_reserved; // used to pass the context buffer size

                // Driver will calculate DPB buffer requirement based on tiling format and provide tiling information to firmware
                unsigned int db_offset_alignment; // Internal reference buffer alignment
                unsigned int db_pitch;            // Internal reference buffer pitch
                unsigned int db_tiling_mode;      // Internal reference buffer tiling mode
                unsigned int db_array_mode;       // Internal reference buffer array mode; For Vega10 and above, it is used as db_swizzle_mode
                unsigned int db_field_mode;       // Internal reference buffer field mode
                unsigned int db_surf_tile_config; // Internal reference surface tiling config(Used for Evergreen)
                unsigned int db_aligned_height;   // Internal reference buffer aligned height
                unsigned int db_reserved;         //

                unsigned int use_addr_macro; // UVD_ADDR_MODE[21]

                unsigned int bsd_buffer; // placeholder
                unsigned int bsd_size;   // bitstream buffer size

                unsigned int pic_param_buffer; // placeholder
                unsigned int pic_param_size;   // picture parameter buffer size
                unsigned int mb_cntl_buffer;   // placeholder
                unsigned int mb_cntl_size;     // macroblock control buffer size

                unsigned int dt_buffer;               // placeholder
                unsigned int dt_pitch;                // decode target(display) pitch
                unsigned int dt_tiling_mode;          // decode target(display) tiling mode
                unsigned int dt_array_mode;           // decode target(display) array mode
                unsigned int dt_field_mode;           // decode target(display) field mode
                unsigned int dt_surf_tile_config;     // decode target(display) Y surface tiling config(used for evergreen)
                unsigned int dt_surf_tile_config_uv;  // decode target(display) UV surface tiling config(used for evergreen)
                unsigned int skippedStartCodeCount;   // number of start codes to skip for un-aligned bitstream

                unsigned int dt_reserved[2];  // dt_reserved[0]: if set, it is UV pitch; otherwise use dt_pitch/2
                unsigned int dpb_max_frames;  // tier 1: frames the session's DPB is sized for, current picture included; 0 = not provided
                unsigned int dt_reserved2[18];

                union
                {
                    struct
                    {
                        unsigned int profile;
                        unsigned int level;

                        unsigned int sps_info_flags;
                        unsigned int pps_info_flags;
                        unsigned char chroma_format;
                        unsigned char bit_depth_luma_minus8;
                        unsigned char bit_depth_chroma_minus8;
                        unsigned char log2_max_frame_num_minus4;

                        unsigned char pic_order_cnt_type;
                        unsigned char log2_max_pic_order_cnt_lsb_minus4;
                        unsigned char num_ref_frames;
                        unsigned char reserved_8bit;

                        char pic_init_qp_minus26;
                        char pic_init_qs_minus26;
                        char chroma_qp_index_offset;
                        char second_chroma_qp_index_offset;

                        unsigned char num_slice_groups_minus1;
                        unsigned char slice_group_map_type;
                        unsigned char num_ref_idx_l0_active_minus1;
                        unsigned char num_ref_idx_l1_active_minus1;

                        unsigned short slice_group_change_rate_minus1;
                        unsigned short reserved_16bit_1;

                        // The scaling list in raster scan order
                        unsigned char scaling_list_4x4[6][16];
                        unsigned char scaling_list_8x8[2][64];

                        // PHASE TWO
                        // frame_num_list and field_order_cnt_list can be used to identify each
                        // reference frame. They are unique and will not change for all the slices of
                        // the same frame. Bit 31 of the frame_num_list will be used to convey
                        // the AssociatedFlag info. Firmware should use the information to establish
                        // the mapping of reference frames. The firmware can basically based on frame_num,
                        // frame_num_list, curr_field_order_cnt_list as well as field_order_cnt_list
                        // to initialize reference list. Besides sending down these information,
                        // a matching array of 16 surface buffer offset as well as MB context buffer
                        // offset will also be sending down. For VC1. The first two offset will be
                        // used for forward and backward reference.
                        unsigned int frame_num;
                        unsigned int frame_num_list[16];
                        int curr_field_order_cnt_list[2];
                        int field_order_cnt_list[16][2];

                        // decode surface index provided by player
                        unsigned int decoded_pic_idx;

                        // number of reference frame of the current picture.
                        unsigned int curr_pic_ref_frame_num;

                        // ref frame index and long term reference flag (this indicates which entry is valid)
                        unsigned char ref_frame_list[16];

                        // Bit i marks a non-existing AVC reference in slot i.
                        unsigned int non_existing_frames;

                        // Reserved fields for future expansion which allows for the mvc structure to be
                        // moved at a later time.
                        unsigned int reserved[156];
                    } avc;

                    struct
                    {
                        unsigned int sps_info_flags;
                        unsigned int pps_info_flags;
                        unsigned char chroma_format;
                        unsigned char bit_depth_luma_minus8;
                        unsigned char bit_depth_chroma_minus8;
                        unsigned char log2_max_pic_order_cnt_lsb_minus4;

                        unsigned char sps_max_dec_pic_buffering_minus1;
                        unsigned char log2_min_luma_coding_block_size_minus3;
                        unsigned char log2_diff_max_min_luma_coding_block_size;
                        unsigned char log2_min_transform_block_size_minus2;

                        unsigned char log2_diff_max_min_transform_block_size;
                        unsigned char max_transform_hierarchy_depth_inter;
                        unsigned char max_transform_hierarchy_depth_intra;
                        unsigned char pcm_sample_bit_depth_luma_minus1;

                        unsigned char pcm_sample_bit_depth_chroma_minus1;
                        unsigned char log2_min_pcm_luma_coding_block_size_minus3;
                        unsigned char log2_diff_max_min_pcm_luma_coding_block_size;
                        unsigned char num_extra_slice_header_bits;

                        unsigned char num_short_term_ref_pic_sets;
                        unsigned char num_long_term_ref_pic_sps;
                        unsigned char num_ref_idx_l0_default_active_minus1;
                        unsigned char num_ref_idx_l1_default_active_minus1;

                        signed char pps_cb_qp_offset;
                        signed char pps_cr_qp_offset;
                        signed char pps_beta_offset_div2;
                        signed char pps_tc_offset_div2;

                        unsigned char diff_cu_qp_delta_depth;
                        unsigned char num_tile_columns_minus1;
                        unsigned char num_tile_rows_minus1;
                        unsigned char log2_parallel_merge_level_minus2;

                        unsigned short column_width_minus1[19];
                        unsigned short row_height_minus1[21];

                        signed char init_qp_minus26;
                        unsigned char num_delta_pocs_ref_rps_idx;
                        unsigned char curr_idx;
                        unsigned char reserved[1];
                        int curr_poc;
                        unsigned char ref_pic_list[16];
                        int poc_list[16];
                        unsigned char ref_pic_set_st_curr_before[8];
                        unsigned char ref_pic_set_st_curr_after[8];
                        unsigned char ref_pic_set_lt_curr[8];

                        unsigned char ucScalingListDCCoefSizeID2[6];
                        unsigned char ucScalingListDCCoefSizeID3[2];

                        unsigned char highestTid;
                        unsigned char isNonRef;

                        unsigned char p010_mode;
                        unsigned char msb_mode;
                        unsigned char luma_10to8;
                        unsigned char chroma_10to8;

                        unsigned char sclr_luma_10to8;
                        unsigned char sclr_chroma_10to8;

                        unsigned char direct_reflist[2][15];

                        struct {
                            union {
                                struct {
                                    unsigned short transform_skip_rotation_enabled_flag : 1;
                                    unsigned short transform_skip_context_enabled_flag : 1;
                                    unsigned short implicit_rdpcm_enabled_flag : 1;
                                    unsigned short explicit_rdpcm_enabled_flag : 1;
                                    unsigned short extended_precision_processing_flag : 1;
                                    unsigned short intra_smoothing_disabled_flag : 1;
                                    unsigned short persistent_rice_adaptation_enabled_flag : 1;
                                    unsigned short high_precision_offsets_enabled_flag : 1;
                                    unsigned short cabac_bypass_alignment_enabled_flag : 1;
                                    unsigned short cross_component_prediction_enabled_flag : 1;
                                    unsigned short chroma_qp_offset_list_enabled_flag : 1;
                                    unsigned short ReservedBits8 : 5;
                                };
                                unsigned short dwRangeExtensionFlags;
                            };
                        unsigned char diff_cu_chroma_qp_offset_depth;
                        unsigned char log2_sao_offset_scale_luma;
                        unsigned char log2_sao_offset_scale_chroma;
                        unsigned char log2_max_transform_skip_block_size_minus2;
                        char cb_qp_offset_list[6];
                        char cr_qp_offset_list[6];
                        unsigned char chroma_qp_offset_list_len_minus1;
                        } rext;
                    } hevc;

                    struct
                    {
                        unsigned int frame_header_flags;

                        unsigned char frame_context_idx;
                        unsigned char reset_frame_context;

                        unsigned char curr_pic_idx;  // current picture index
                        unsigned char interp_filter; // interprediction filter type

                        unsigned char filter_level;          // loopfilter base level
                        unsigned char sharpness_level;       // loopfilter sharpness level
                        unsigned char lf_adj_level[8][4][2]; // loopfilter adjusted level
                        unsigned char base_qindex;
                        signed char y_dc_delta_q;
                        signed char uv_ac_delta_q;
                        signed char uv_dc_delta_q;

                        unsigned char log2_tile_cols;
                        unsigned char log2_tile_rows;
                        unsigned char tx_mode;
                        unsigned char reference_mode;
                        unsigned char chroma_format;

                        unsigned char ref_frame_map[8]; // contains reference picture index.
                        // 0x7F indicates the reference is not valid.
                        unsigned char frame_refs[3];    // contains index value for the ref_frame_map[]
                        // 0: LAST_FRAME; 1: GOLDEN_FRAME; 2: ALTREF_FRAME
                        unsigned char ref_frame_sign_bias[3];
                        unsigned char frame_to_show; // index value for frame to show.
                        unsigned char bit_depth_luma_minus8;
                        unsigned char bit_depth_chroma_minus8;

                        unsigned char p010_mode;
                        unsigned char msb_mode;
                        unsigned char luma_10to8;
                        unsigned char chroma_10to8;
                        unsigned int uncompressed_header_size_byte_aligned;
                        unsigned int compressed_header_size_in_bytes;
                        unsigned char ref_deltas[4];
                        unsigned char mode_deltas[2];
                    } vp9;

                    struct
                    {
                        unsigned int            frame_header_flags;
                        unsigned int            current_frame_id;
                        unsigned int            frame_offset;

                        unsigned char           profile;
                        unsigned char           is_annexb;
                        unsigned char           frame_type;
                        unsigned char           primary_ref_frame;
                        unsigned char           curr_pic_idx;               // current picture index

                        unsigned char           sb_size;
                        unsigned char           interp_filter;              // interprediction filter type
                        unsigned char           filter_level[2];               // loopfilter base level
                        unsigned char           filter_level_u;
                        unsigned char           filter_level_v;
                        unsigned char           sharpness_level;            // loopfilter sharpness level
                        signed char             ref_deltas[8];
                        signed char             mode_deltas[2];
                        unsigned char           base_qindex;
                        signed char             y_dc_delta_q;
                        signed char             u_dc_delta_q;
                        signed char             v_dc_delta_q;
                        signed char             u_ac_delta_q;
                        signed char             v_ac_delta_q;
                        signed char             qm_y;
                        signed char             qm_u;
                        signed char             qm_v;
                        signed char             delta_q_res;
                        signed char             delta_lf_res;

                        unsigned char           tile_cols;
                        unsigned char           tile_rows;
                        unsigned char           tx_mode;
                        unsigned char           reference_mode;
                        unsigned char           chroma_format;
                        unsigned int            tile_size_bytes;
                        unsigned int            context_update_tile_id;
                        unsigned int            tile_col_start_sb[65];
                        unsigned int            tile_row_start_sb[65];
                        unsigned int            max_width;
                        unsigned int            max_height;
                        unsigned int            width;
                        unsigned int            height;
                        unsigned int            superres_upscaled_width;
                        unsigned char           superres_scale_denominator;
                        unsigned char           order_hint_bits;

                        unsigned char           ref_frame_map[8];           // contains reference picture index. This is the DPB
                        // 0x7F indicates the reference is not valid.
                        unsigned int            ref_frame_offset[8];        // corresponding frame offset for reference.
                        unsigned char           frame_refs[7];              // contains reference picture index
                        // 0: LAST; 1: LAST2; 2: LAST3; 3: GOLDEN; 4: BWDREF; 5: ALTREF2 6: ALTREF
                        // if invalid(0x7F), the reference is missing.
                        unsigned char           ref_frame_sign_bias[7];
                        unsigned char           bit_depth_luma_minus8;
                        unsigned char           bit_depth_chroma_minus8;
                        int                     feature_data[8][8];
                        unsigned char           feature_mask[8];

                        unsigned char           cdef_damping;
                        unsigned char           cdef_bits;
                        unsigned short          cdef_strengths[16];
                        unsigned short          cdef_uv_strengths[16];
                        unsigned char           frame_restoration_type[3];
                        unsigned char           log2_restoration_unit_size_minus5[3];
                        unsigned char           p010_mode;
                        unsigned char           msb_mode;
                        unsigned char           luma_10to8;
                        unsigned char           chroma_10to8;
                        unsigned char           preskip_segid;
                        unsigned char           last_active_segid;
                        unsigned char           seg_lossless_flag;
                        unsigned char           coded_lossless;
                        film_grain_params_t     film_grain;
                        unsigned int            uncompressed_header_size;
                        warped_motion_params_t  global_motion[8];
                        av1_tile_info_t         tile_info[256];   // support max 256 tiles
                    } av1;

                    struct
                    {
                        unsigned char lossless;
                        unsigned char chroma_mode;
                        unsigned char bit_depth;

                        char luma_hi;
                        char luma_vi;
                        char chroma_hi;
                        char chroma_vi;
                        char quant_tab_selectY;
                        char quant_tab_selectC[2];
                    } jpeg;

                    unsigned int codec_info[1024];
                };

            } decode;

            // Destroy does not need additional information. No struct is defined for destroy.
        };

    } uvd_msg_t;

    typedef struct uvd_its_hevc_s
    {
        //Quantization matrix buffer for hevc
        unsigned char ucScalingList0[6][16];
        unsigned char ucScalingList1[6][64];
        unsigned char ucScalingList2[6][64];
        unsigned char ucScalingList3[2][64];
        unsigned char ucScalingListDCCoefSizeID2[6];
        unsigned char ucScalingListDCCoefSizeID3[2];

    } uvd_its_hevc_t;

    typedef struct uvd_feedback_s { //2048 bytes
        unsigned int    size;
        unsigned int    status_report_feedback_number;  // The number is obtained from the message buffer
        unsigned int    status;
        unsigned int    value;
        unsigned int    enableProfiling;
        unsigned int    decodingTime;
        unsigned int    decodePlusOverhead;
        unsigned int    masterTimerHits;
        unsigned int    uvdLBSIREWaitCount;
        //MPC
        unsigned int    avgMPCMemLatency;       // average latency for cache set/way
        unsigned int    maxMPCMemLatency;
        unsigned int    uvdMPCLumaHits;
        unsigned int    uvdMPCLumaHitPend;
        unsigned int    uvdMPCLumaSearch;
        unsigned int    uvdMPCChromaHits;
        unsigned int    uvdMPCChromaHitPend;
        unsigned int    uvdMPCChromaSearch;
        //LMI
        unsigned int    uvdLMIPerfCountLo;
        unsigned int    uvdLMIPerfCountHi;
        unsigned int    uvdLMIAvgLatCntrEnvHit; // does not mask out lower 16 bits
        unsigned int    uvdLMILatCntr;
        //CRC
        unsigned int    frameCRC0;
        unsigned int    frameCRC1;
        unsigned int    frameCRC2;
        unsigned int    frameCRC3;

        // Control registers
        unsigned int    uvdLMIPerfMonCtrl;
        unsigned int    uvdLMILatCtrl;
        unsigned int    uvdMPCCntl;

        unsigned int    reserved0[4];
        unsigned int    decoderID;
        unsigned int    codec;

        // Error values
        unsigned int    errorBits;

        //MIF-Based CRC32
        unsigned int    dmaHwCrc32Enable;
        unsigned int    dmaHwCrc32Value;

        unsigned int    reserved1[11];

        unsigned int    remData[464];           // remaining data, padding - for future use
    } uvd_feedback_t;

    // Values of uvd_feedback_t.status. Below NVE_FEEDBACK_STATUS_FIRST_ERROR the frame
    // decoded; from it on the decode failed or the bitstream had errors.
    enum
    {
        NVE_FEEDBACK_STATUS_OK                        = 0,
        NVE_FEEDBACK_STATUS_OK_SKIP_FRAME             = 1,  // Frame skipped on purpose
        NVE_FEEDBACK_STATUS_FIRST_ERROR               = 8,
        NVE_FEEDBACK_STATUS_UNSUPPORTED_FORMAT        = 8,
        NVE_FEEDBACK_STATUS_INVALID_SLICE_PARAM       = 9,
        NVE_FEEDBACK_STATUS_SLICE_HEADER_DECODE_ERROR = 10,
        NVE_FEEDBACK_STATUS_SLICE_OR_FRAME_CONCEALED  = 11,
        NVE_FEEDBACK_STATUS_INVALID_ADDRESS           = 12,
        NVE_FEEDBACK_STATUS_OUT_OF_MEMORY             = 13,
        NVE_FEEDBACK_STATUS_INVALID_IB_FORMAT         = 14,
        NVE_FEEDBACK_STATUS_WATCHDOG_TIMEOUT          = 15
    };

    // =====================================================================================================================
    // Common operations (CMD_COMMON_OP_BUFFER)
    //
    // The IB command carries the 64-bit GPU address of one descriptor in the driver's embedded data; every descriptor
    // starts with nve_common_op_header_t. Operations execute in submission order: an operation runs once every decode
    // submitted before it has completed, and before the completion fence of its own submission.
    // =====================================================================================================================
    enum
    {
        NVE_COMMON_OP_VERSION = 1
    };

    enum
    {
        NVE_COMMON_OP_END_QUERY_DECODE_STATS = 1, // Write the feedback of the session's last decode into a query slot
        NVE_COMMON_OP_RESOLVE_DECODE_STATS   = 2, // Convert query slots into decode statistics results
        NVE_COMMON_OP_TIMESTAMP              = 3, // Reserved, not implemented yet
        NVE_COMMON_OP_COPY_MEMORY            = 4, // Reserved, not implemented yet
        NVE_COMMON_OP_WRITE_MEMORY           = 5, // Reserved, not implemented yet
        NVE_COMMON_OP_PREDICATION            = 6  // Reserved, not implemented yet
    };

    typedef struct nve_common_op_header_s
    {
        unsigned int op_type;    // NVE_COMMON_OP_*
        unsigned int version;    // NVE_COMMON_OP_VERSION
        unsigned int size_bytes; // Size of the whole descriptor, header included
        unsigned int reserved;
    } nve_common_op_header_t;

    // NVE_COMMON_OP_END_QUERY_DECODE_STATS
    // The query slot receives the uvd_feedback_t of the most recent decode of the session. If that decode is still
    // pending, the firmware writes its record into the slot when it completes; if it already completed, the
    // firmware writes it right away. Records are written field by field from the firmware's own state; the firmware
    // writes no other driver memory. Without a prior decode in the session, the slot receives an error status.
    typedef struct nve_common_op_end_query_decode_stats_s
    {
        nve_common_op_header_t header;
        unsigned int session_context_address_lo; // Session context buffer of the decoder (CMD_SESSION_CONTEXT_BUFFER)
        unsigned int session_context_address_hi;
        unsigned int query_slot_address_lo;      // Destination: one sizeof(uvd_feedback_t) query slot
        unsigned int query_slot_address_hi;
    } nve_common_op_end_query_decode_stats_t;

    // NVE_COMMON_OP_RESOLVE_DECODE_STATS
    // Writes one nve_decode_stats_result_t per query slot, in slot order.
    // It runs when the PRB of its IB completes: every decode submitted before it on the queue has written its
    // query slots by then.
    typedef struct nve_common_op_resolve_decode_stats_s
    {
        nve_common_op_header_t header;
        unsigned int query_slot_address_lo;      // First source query slot
        unsigned int query_slot_address_hi;
        unsigned int query_slot_stride;          // Bytes between source slots, >= sizeof(uvd_feedback_t)
        unsigned int query_count;                // Number of slots to resolve
        unsigned int result_address_lo;          // First destination result
        unsigned int result_address_hi;
        unsigned int result_stride;              // Bytes between results, >= sizeof(nve_decode_stats_result_t)
        unsigned int reserved;
    } nve_common_op_resolve_decode_stats_t;

    // Decode status of a resolved result (values of D3D12_VIDEO_DECODE_STATUS)
    enum
    {
        NVE_DECODE_STATS_STATUS_OK                    = 0,
        NVE_DECODE_STATS_STATUS_CONTINUE              = 1,
        NVE_DECODE_STATS_STATUS_CONTINUE_SKIP_DISPLAY = 2,
        NVE_DECODE_STATS_STATUS_RESTART               = 3,
        NVE_DECODE_STATS_STATUS_RATE_EXCEEDED         = 4
    };

    // Resolved decode statistics, laid out as D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS (64-bit fields as lo/hi pairs)
    typedef struct nve_decode_stats_result_s
    {
        unsigned int status_lo;                   // NVE_DECODE_STATS_STATUS_*
        unsigned int status_hi;
        unsigned int num_macroblocks_affected_lo;
        unsigned int num_macroblocks_affected_hi;
        unsigned int frame_rate_numerator;
        unsigned int frame_rate_denominator;
        unsigned int bit_rate;
        unsigned int reserved;                    // Pads the result to 32 bytes
    } nve_decode_stats_result_t;

    static_assert(sizeof(nve_common_op_header_t) == 16, "nve_common_op_header_t layout is shared with the firmware");
    static_assert(sizeof(nve_common_op_end_query_decode_stats_t) == 32,
                  "nve_common_op_end_query_decode_stats_t layout is shared with the firmware");
    static_assert(sizeof(nve_common_op_resolve_decode_stats_t) == 48,
                  "nve_common_op_resolve_decode_stats_t layout is shared with the firmware");
    static_assert(sizeof(nve_decode_stats_result_t) == 32,
                  "nve_decode_stats_result_t must match D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS");

    // VP9 specific structures
    enum
    {
        VP9_DEFAULT_PROBS_SIZE = 4928,
        VP9_DEFAULT_LUT_SIZE = 256
    };

    typedef struct vp9_probs_segment_s {
        union {
            struct {
                unsigned int feature_data[8];
                unsigned char tree_probs[7];
                unsigned char pred_probs[3];
                unsigned char abs_delta;
                unsigned char feature_mask[8];
            } seg;
            unsigned char segment_data[256];
        };

        unsigned char default_probs[VP9_DEFAULT_PROBS_SIZE];
        unsigned char default_lut[VP9_DEFAULT_LUT_SIZE];
    } vp9_probs_segment_t;

    // Post processor related structures

    enum postproc_plane_mode
    {
        POSTPROC_PLANE_MODE_PLANAR = 0,
        POSTPROC_PLANE_MODE_SEMIPLANAR = 1,
        POSTPROC_PLANE_MODE_INTERLEAVED = 2
    };


    // Decode histogram output: each enabled component is written to its own buffer, supplied with
    // CMD_POSTPROC_HIST_Y/U/V_BUFFER, as POSTPROC_HIST_NUM_BINS 32-bit counters.
    static const unsigned int POSTPROC_HIST_NUM_BINS    = 256;
    static const unsigned int POSTPROC_HIST_BUFFER_SIZE = POSTPROC_HIST_NUM_BINS * 4;

    typedef struct postproc_buffer_s {
        union {
            struct {
                unsigned char enableFormatConversion : 1;
                unsigned char enableHistogramY : 1;     // Requires CMD_POSTPROC_HIST_Y_BUFFER in the same IB
                unsigned char enableHistogramU : 1;     // Requires CMD_POSTPROC_HIST_U_BUFFER in the same IB
                unsigned char enableHistogramV : 1;     // Requires CMD_POSTPROC_HIST_V_BUFFER in the same IB
            };

            unsigned char flags; // Bitmask for the above flags
        };

        struct {
            unsigned char outputPlaneMode;      // 0 = planar, 1 = Semi-Planar, 2 = interleaved
            unsigned int outputPitch;           // Pitch of the output frame in bytes
        } formatConversion;

    } postproc_buffer_t;

} // NveFirmware
