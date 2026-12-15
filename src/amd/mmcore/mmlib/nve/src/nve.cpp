/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

// nve.cpp : Defines the common functions for all the queues supported by NVE.

#include "mmlib.h"
#include "mmlib_nve.h"
#include "mmlib_encode.h"
#include "mmlib_decode.h"
#include "mmlib_nve_enc.h"

/**************************************************************************************************************
*   MMlibNVEEngine::MMlibNVEEngine
*   @brief
*       Constructor for NVE Engine
***************************************************************************************************************/
MMlibNVEEngine::MMlibNVEEngine(const mmlib_init_input* pInput)
    :
    m_initInputInfo(*pInput),
    m_allocator{m_initInputInfo.allocator},
    m_encodeConfig{nullptr, nullptr, nullptr}
{

}

/**************************************************************************************************************
*   MMlibNVEEngine::~MMlibNVEEngine
*   @brief
*       Destructor for NVE Engine
***************************************************************************************************************/
MMlibNVEEngine::~MMlibNVEEngine()
{

}

#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/**************************************************************************************************************
*   mmlib_nve_create_engine_context()
*   @brief
*       Function called by client to create NVE Engine context.
***************************************************************************************************************/
mmlib_status mmlib_nve_create_engine_context(const mmlib_init_input* input, mmlib_init_output* output)
{
    mmlib_status status = mmlib_status::MMLIB_STATUS_FAIL;

    // Do not validate ASIC family ID or device ID since they are only used by MMLIB to do potential workarounds
    if ((input != nullptr) &&
        (output != nullptr) &&
        (input->allocator.pfn_mmlib_zalloc != nullptr) &&
        (input->allocator.pfn_mmlib_free != nullptr)   &&
        (input->allocator.alloc_ctx != nullptr))
    {
        // Create NVE engine
        output->handle = new MMlibNVEEngine(input);
        status = mmlib_status::MMLIB_STATUS_OK;

        // Set the supported queue type based on the platform
        output->supported_queue = static_cast<mmlib_queue_type_support>(
            mmlib_queue_type_support::MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_ENCODE);
    }
    return status;
}

/**************************************************************************************************************
*   mmlib_nve_destroy_engine_context()
*   @brief
*       Function called by client to destroy the NVE Engine context after it's use is done.
***************************************************************************************************************/
mmlib_status mmlib_nve_destroy_engine_context(mmlib_handle handle)
{
    mmlib_status  result = mmlib_status::MMLIB_STATUS_OK;

    // TODO: Add handling to ensure all the decode objects associated with this engine context are destroyed
    // before the engine is destroyed.

    result = static_cast<MMlibNVEEngine*>(handle)->destroy_enc_config();
    delete static_cast<MMlibNVEEngine*>(handle);
    return result;
}

/**************************************************************************************************************
*   mmlib_nve_get_cmd_size
*   @brief
*       Build End Query command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_get_cmd_size(
    mmlib_handle        engine,
    mmlib_cmd_type      type,
    mmlib_cmd_size*     cmd_size)
{
    return MMLIB_STATUS_UNSUPPORTED;
}

/**************************************************************************************************************
    *   mmlib_nve_build_preamble_cmd()
    *   @brief
    *       TBD
    ***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_build_preamble_cmd(mmlib_handle in, mmlib_handle out)
{
    mmlib_status result = mmlib_status::MMLIB_STATUS_OK;

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_build_postamble_cmd
*   @brief
*       TBD
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_build_postamble_cmd(mmlib_handle in, mmlib_handle out)
{
    mmlib_status result = mmlib_status::MMLIB_STATUS_OK;

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_build_predication_cmd
*   @brief
*       Build prediction command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_build_predication_cmd(
    mmlib_handle  engine,
    uint32*       pCmdPtr,
    mmlib_buffer* pPredicationBuf,
    uint8         predPolarity)
{
    return MMLIB_STATUS_UNSUPPORTED;
}

/**************************************************************************************************************
*   mmlib_nve_build_marker_cmd
*   @brief
*       Build marker command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_build_marker_cmd(
    mmlib_handle    engine,
    uint32*         pCmdPtr,
    mmlib_buffer*   pTsBuf)
{
    return MMLIB_STATUS_UNSUPPORTED;
}

/**************************************************************************************************************
*   mmlib_nve_build_end_query_cmd
*   @brief
*       Build End Query command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_build_end_query_cmd(
    mmlib_handle            engine,
    mmlib_end_query_info    endQueryInfo,
    mmlib_cmd_buffer*       pCmdBuf,
    uint32*                 pCmdPtr)
{
    return MMLIB_STATUS_UNSUPPORTED;
}

/**************************************************************************************************************
*   mmlib_nve_build_resolve_query_cmd
*   @brief
*       Build Resolve Query command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_build_resolve_query_cmd(
    mmlib_handle                engine,
    mmlib_resolve_query_info    resolveQueryInfo,
    mmlib_cmd_buffer*           pCmdBuf,
    uint32*                     pCmdPtr)
{
    return MMLIB_STATUS_UNSUPPORTED;
}


/**************************************************************************************************************
*   mmlib_nve_fill_func_table
*   @brief
*       Function to set the function table with all the appropriate function pointers for different queues.
***************************************************************************************************************/
void mmlib_nve_fill_func_table(mmlib_handle handle, mmlib_queue_type queueType, uint32 instance, void* pFnTable)
{
    switch (queueType)
    {
        case mmlib_queue_type::MMLIB_QUEUE_TYPE_VIDEO_ENCODE:
        {
            mmlib_enc_func_table* pTable = (mmlib_enc_func_table*)pFnTable;
            pTable->pfn_is_operation_supported                 = mmlib_nve_enc_is_operation_supported;
            pTable->pfn_query_caps                             = mmlib_nve_enc_query_caps;
            pTable->pfn_query_encode_context_sizes             = mmlib_nve_enc_query_encode_context_sizes;
            pTable->pfn_get_color_format_conversion_metadata   = mmlib_nve_enc_get_color_format_conversion_metadata;
            pTable->pfn_build_resolve_encoder_metadata_command = mmlib_nve_enc_build_resolve_encoder_metadata_command;
            pTable->pfn_build_copy_error_code_command          = mmlib_nve_enc_build_copy_error_code_command;
            pTable->pfn_avc_create_encoder                     = mmlib_nve_enc_avc_create_encoder;
            pTable->pfn_avc_destroy_encoder                    = mmlib_nve_enc_avc_destroy_encoder;
            pTable->pfn_avc_code_header                        = mmlib_nve_enc_avc_code_header;
            pTable->pfn_avc_build_rate_quality_init_command    = mmlib_nve_enc_avc_build_rate_quality_init_command;
            pTable->pfn_avc_build_encode_command               = mmlib_nve_enc_avc_build_encode_command;
            pTable->pfn_avc_initialize_feedback_buffer         = mmlib_nve_enc_avc_initialize_feedback_buffer;
            pTable->pfn_avc_read_feedback_write_index          = mmlib_nve_enc_avc_read_feedback_write_index;
            pTable->pfn_avc_read_feedback                      = mmlib_nve_enc_avc_read_feedback;
            pTable->pfn_hevc_create_encoder                    = mmlib_nve_enc_hevc_create_encoder;
            pTable->pfn_hevc_destroy_encoder                   = mmlib_nve_enc_hevc_destroy_encoder;
            pTable->pfn_hevc_code_header                       = mmlib_nve_enc_hevc_code_header;
            pTable->pfn_hevc_build_rate_quality_init_command   = mmlib_nve_enc_hevc_build_rate_quality_init_command;
            pTable->pfn_hevc_build_encode_command              = mmlib_nve_enc_hevc_build_encode_command;
            pTable->pfn_hevc_initialize_feedback_buffer        = mmlib_nve_enc_hevc_initialize_feedback_buffer;
            pTable->pfn_hevc_read_feedback_write_index         = mmlib_nve_enc_hevc_read_feedback_write_index;
            pTable->pfn_hevc_read_feedback                     = mmlib_nve_enc_hevc_read_feedback;
            pTable->pfn_av1_query_tile_configuration           = mmlib_nve_enc_av1_query_tile_configuration;
            pTable->pfn_av1_get_cdf_default_table_data         = mmlib_nve_enc_av1_get_cdf_default_table_data;
            pTable->pfn_av1_create_encoder                     = mmlib_nve_enc_av1_create_encoder;
            pTable->pfn_av1_destroy_encoder                    = mmlib_nve_enc_av1_destroy_encoder;
            pTable->pfn_av1_code_header                        = mmlib_nve_enc_av1_code_header;
            pTable->pfn_av1_build_rate_quality_init_command    = mmlib_nve_enc_av1_build_rate_quality_init_command;
            pTable->pfn_av1_build_encode_command               = mmlib_nve_enc_av1_build_encode_command;
            pTable->pfn_av1_initialize_feedback_buffer         = mmlib_nve_enc_av1_initialize_feedback_buffer;
            pTable->pfn_av1_read_feedback_write_index          = mmlib_nve_enc_av1_read_feedback_write_index;
            pTable->pfn_av1_read_feedback                      = mmlib_nve_enc_av1_read_feedback;
            pTable->pfn_build_preamble_cmd                     = mmlib_nve_build_preamble_cmd;
            pTable->pfn_build_postamble_cmd                    = mmlib_nve_build_postamble_cmd;
            pTable->pfn_build_predication_cmd                  = mmlib_nve_build_predication_cmd;
            pTable->pfn_build_marker_cmd                       = mmlib_nve_build_marker_cmd;
            pTable->pfn_build_end_query_cmd                    = mmlib_nve_build_end_query_cmd;
            pTable->pfn_build_resolve_query_cmd                = mmlib_nve_build_resolve_query_cmd;
            pTable->pfn_get_cmd_size                           = mmlib_nve_get_cmd_size;

            break;
        }
        default:
        {
            mmlib_dec_func_table* pDecTable = (mmlib_dec_func_table*)pFnTable;
            mmlib_enc_func_table* pEncTable = (mmlib_enc_func_table*)pFnTable;

            pDecTable->pfn_query_caps                             = nullptr;
            pDecTable->pfn_create_decoder                         = nullptr;
            pDecTable->pfn_destroy_decoder                        = nullptr;
            pDecTable->pfn_get_decoder_size                       = nullptr;
            pDecTable->pfn_get_decoder_buffer_requirement         = nullptr;
            pDecTable->pfn_get_create_cmd_size                    = nullptr;
            pDecTable->pfn_get_decode_cmd_size                    = nullptr;
            pDecTable->pfn_get_ref_requirement                    = nullptr;
            pDecTable->pfn_get_target_requirement                 = nullptr;
            pDecTable->pfn_init_session_buffer                    = nullptr;
            pDecTable->pfn_build_create_cmd                       = nullptr;
            pDecTable->pfn_build_decode_cmd                       = nullptr;
            pDecTable->pfn_get_cmd_size                           = nullptr;
            pDecTable->pfn_build_preamble_cmd                     = nullptr;
            pDecTable->pfn_build_postamble_cmd                    = nullptr;
            pDecTable->pfn_build_predication_cmd                  = nullptr;
            pDecTable->pfn_build_marker_cmd                       = nullptr;
            pDecTable->pfn_build_end_query_cmd                    = nullptr;
            pDecTable->pfn_build_resolve_query_cmd                = nullptr;
            pDecTable->pfn_get_stat_info                          = nullptr;
            pDecTable->pfn_read_stat                              = nullptr;

            pEncTable->pfn_is_operation_supported                 = nullptr;
            pEncTable->pfn_query_caps                             = nullptr;
            pEncTable->pfn_query_encode_context_sizes             = nullptr;
            pEncTable->pfn_get_color_format_conversion_metadata   = nullptr;
            pEncTable->pfn_build_resolve_encoder_metadata_command = nullptr;
            pEncTable->pfn_build_copy_error_code_command          = nullptr;
            pEncTable->pfn_avc_create_encoder                     = nullptr;
            pEncTable->pfn_avc_destroy_encoder                    = nullptr;
            pEncTable->pfn_avc_code_header                        = nullptr;
            pEncTable->pfn_avc_build_rate_quality_init_command    = nullptr;
            pEncTable->pfn_avc_build_encode_command               = nullptr;
            pEncTable->pfn_avc_initialize_feedback_buffer         = nullptr;
            pEncTable->pfn_avc_read_feedback_write_index          = nullptr;
            pEncTable->pfn_avc_read_feedback                      = nullptr;
            pEncTable->pfn_hevc_create_encoder                    = nullptr;
            pEncTable->pfn_hevc_destroy_encoder                   = nullptr;
            pEncTable->pfn_hevc_code_header                       = nullptr;
            pEncTable->pfn_hevc_build_rate_quality_init_command   = nullptr;
            pEncTable->pfn_hevc_build_encode_command              = nullptr;
            pEncTable->pfn_hevc_initialize_feedback_buffer        = nullptr;
            pEncTable->pfn_hevc_read_feedback_write_index         = nullptr;
            pEncTable->pfn_hevc_read_feedback                     = nullptr;
            pEncTable->pfn_av1_query_tile_configuration           = nullptr;
            pEncTable->pfn_av1_get_cdf_default_table_data         = nullptr;
            pEncTable->pfn_av1_create_encoder                     = nullptr;
            pEncTable->pfn_av1_destroy_encoder                    = nullptr;
            pEncTable->pfn_av1_code_header                        = nullptr;
            pEncTable->pfn_av1_build_rate_quality_init_command    = nullptr;
            pEncTable->pfn_av1_build_encode_command               = nullptr;
            pEncTable->pfn_av1_initialize_feedback_buffer         = nullptr;
            pEncTable->pfn_av1_read_feedback_write_index          = nullptr;
            pEncTable->pfn_av1_read_feedback                      = nullptr;
            pEncTable->pfn_build_preamble_cmd                     = nullptr;
            pEncTable->pfn_build_postamble_cmd                    = nullptr;
            pEncTable->pfn_build_predication_cmd                  = nullptr;
            pEncTable->pfn_build_marker_cmd                       = nullptr;
            pEncTable->pfn_build_end_query_cmd                    = nullptr;
            pEncTable->pfn_build_resolve_query_cmd                = nullptr;
            pEncTable->pfn_get_cmd_size                           = nullptr;

            break;
        }
    }
}

#ifdef __cplusplus
}
#endif // __cplusplus
