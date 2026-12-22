/*
 * SPDX-License-Identifier: MIT
 */

// Defines the common functions for all the queues supported by NVE.

#include "mmlib_nve_jpeg.h"
#include "nve_jpeg.h"
#include "mmlib_nve_helper.h"
#include "nveDecoderFwTypes.h"
#include "string.h"

using namespace NveFirmware;
using namespace Nve;

static const mmlib_dec_profile nve_jpeg_profile[] = {
    // codec,   {width, height}, { 420,   422,   444,   400 }, max bit depth, flags
    { MMLIB_DECODE_TYPE_MJPEG, {8192, 8192},    {true, true, true, true },   8, {{1, 0}} },
};

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveJpegEngine::MMlibNveJpegEngine(const mmlib_init_input* pInput)
    :
    MMlibNveDecodeEngine(pInput)
{
}


/**************************************************************************************************************
*   MMlibNveJpegEngine::get_nve_jpeg_properties
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveJpegEngine::get_nve_jpeg_properties(
    mmlib_hw_info* hw_info,
    mmlib_dec_capability** mmlib_dec_cap,
    mmlib_nve_jpeg_engine_properties* mmlib_nve_jpeg_engine_properties)
{
    mmlib_status result = MMLIB_STATUS_OK;

    result = query_decode_capability(mmlib_dec_cap, nve_jpeg_profile, sizeof(nve_jpeg_profile));

    mmlib_nve_jpeg_engine_properties->min_dpb_pitch_alignment = 1;        ///< Min pitch alignment for dpb.
    mmlib_nve_jpeg_engine_properties->flags.support_bank_pipe_swizzle = 0;
    mmlib_nve_jpeg_engine_properties->flags.support_dynamic_feedback_buffer = 0;
    mmlib_nve_jpeg_engine_properties->flags.support_luma_histogram = 0;
    mmlib_nve_jpeg_engine_properties->flags.support_array_of_textures = 0;
    mmlib_nve_jpeg_engine_properties->flags.support_unified_decode_target = 0;

    return result;
}

#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/**************************************************************************************************************
*   mmlib_nve_jpeg_create_engine_context()
*   @brief
*       Function called by client to create NVE Engine context.
***************************************************************************************************************/
mmlib_status mmlib_nve_jpeg_create_engine_context(const mmlib_init_input* input, mmlib_init_output* output)
{
    mmlib_status result = MMLIB_STATUS_FAIL;

    // Do not validate ASIC family ID or device ID since they are only used by MMLIB to do potential workarounds
    if ((input != nullptr) &&
        (output != nullptr) &&
        (input->allocator.pfn_mmlib_zalloc != nullptr) &&
        (input->allocator.pfn_mmlib_free != nullptr)   &&
        (input->allocator.alloc_ctx != nullptr))
    {
        // Create nve jpeg engine
        output->handle = mmlib_new<MMlibNveJpegEngine>(&input->allocator, input);
        result = MMLIB_STATUS_OK;

        // Set the supported queue type based on the platform
        output->supported_queue = mmlib_queue_type_support::MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_DECODE;
    }

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_destroy_engine_context()
*   @brief
*       Function called by client to destroy the NVE Engine context after it's use is done.
***************************************************************************************************************/
mmlib_status mmlib_nve_jpeg_destroy_engine_context(mmlib_handle handle)
{
    mmlib_status  result = MMLIB_STATUS_OK;

    // TODO: Add handling to ensure all the decode objects associated with this engine context are destroyed
    // before the engine is destroyed.

    MMlibNveJpegEngine *pJpegEngine = static_cast<MMlibNveJpegEngine*>(handle);
    mmlib_allocator allocator = pJpegEngine->get_allocator();
    mmlib_delete<MMlibNveJpegEngine>(pJpegEngine, &allocator);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_query_capability
*   @brief
*       Function to get the capability of the decoder
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_query_capability(mmlib_handle engineContextObj, mmlib_dec_capability** cap)
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveJpegEngine* pEngine = reinterpret_cast<MMlibNveJpegEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->query_decode_capability(cap, nve_jpeg_profile, sizeof(nve_jpeg_profile));

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_create_decoder
*   @brief
*       Function to create a decoder object
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_create_decoder(mmlib_handle handle,
    const mmlib_dec_session_param  param,  // in: Description of decode session
    mmlib_handle* decoder)                 // out: Created decode session object
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveJpegEngine* pEngine = reinterpret_cast<MMlibNveJpegEngine*>(handle);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->create_decoder(param, decoder);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_destroy_decoder
*   @brief
*       Function to destroy a decoder object
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_destroy_decoder(mmlib_handle decoder)    // in: Decode session object to be destroyed
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveJpegDecoder* pDecoder = reinterpret_cast<MMlibNveJpegDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    mmlib_allocator allocator = pDecoder->get_allocator();
    mmlib_delete<MMlibNveJpegDecoder>(pDecoder, &allocator);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_get_decoder_size
*   @brief
*       Function to get the decoder object size
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_get_decoder_size(mmlib_handle engineContextObj,
    uint32* size)                      // in/out: Size of the memory required
{
    mmlib_status    result = MMLIB_STATUS_OK;

    *size = 0;
    MMlibNveJpegEngine* pEngine = reinterpret_cast<MMlibNveJpegEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->get_decoder_size(size);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_get_decoder_buffer_requirement
*   @brief
*       Function to get the internal memory required by the HW decoder per session
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_get_decoder_buffer_requirement(mmlib_handle engineContextObj,
    const mmlib_dec_session_param  param, // in: Description of the session
    mmlib_dec_buffer_requirements* req)  // in/out: Attributes of the memory required
{
    mmlib_status    result = MMLIB_STATUS_OK;

    *req = {};
    MMlibNveJpegEngine* pEngine = reinterpret_cast<MMlibNveJpegEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->get_decoder_buffer_requirement(param, req);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_get_create_cmd_size
*   @brief
*       Function to get the internal memory required for each create command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_get_create_cmd_size(mmlib_handle decoder,               // in: Decoder object
    mmlib_cmd_size* size)                               // in/out: Sizes required for the Cmd
{
    mmlib_status    result = MMLIB_STATUS_OK;

    // Reset the parameters
    size->cmd_size = 0;
    size->cmd_patch_size = 0;
    size->embedded_patch_size = 0;
    size->embedded_size = 0;

    MMlibNveJpegDecoder* pDecoder = reinterpret_cast<MMlibNveJpegDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pDecoder->get_create_cmd_size(size);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_get_decode_cmd_size
*   @brief
*       Function to get the internal memory required for each decode command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_get_decode_cmd_size(mmlib_handle decoder,             // in: Decoder object
    const mmlib_dec_cmd_param  param,                 // in: Description of the Cmd
    mmlib_cmd_size* size)                             // in/out: Sizes required for the Cmd
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveJpegDecoder* pDecoder = reinterpret_cast<MMlibNveJpegDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pDecoder->get_decode_cmd_size(param, size);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_get_ref_requirement
*   @brief
*       Function to get the reference image requirements for the decode session
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_get_ref_requirement(mmlib_handle engineContextObj,
    const mmlib_dec_session_param  param,      // in: Description of the session
    mmlib_dec_image_requirements*  req)        // in/out: Reference image requirements
{
    mmlib_status    result = MMLIB_STATUS_OK;
    req = nullptr;

    MMlibNveJpegEngine* pEngine = reinterpret_cast<MMlibNveJpegEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->get_dec_ref_requirement(param, req);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_get_target_requirement
*   @brief
*       Function to get the target requirements for the decode session
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_get_target_requirement(mmlib_handle engineContextObj,
    const mmlib_dec_session_param  param,   // in: Description of the session
    mmlib_dec_image_requirements*  req)     // in/out: Target image requirements
{
    mmlib_status    result = MMLIB_STATUS_OK;
    if (req == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    *req = {};

    MMlibNveJpegEngine* pEngine = reinterpret_cast<MMlibNveJpegEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->get_dec_target_requirement(param, req);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_init_session_buffer
*   @brief
*       Function to initialize session buffer
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_init_session_buffer(mmlib_handle decoder,                   // in: Decoder object
    void* cpu_ptr                                         // in/out: CPU mapped address of session buffer
)
{
    // placeholder for now
    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_build_create_cmd
*   @brief
*       Function to record the commands to execute the create command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_build_create_cmd(mmlib_handle decoder,                   // in: Decoder object
    mmlib_dec_cmd_buffer* buffer                          // in/out: Buffers used for the cmd
)
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveJpegDecoder* pDecoder = reinterpret_cast<MMlibNveJpegDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pDecoder->build_create_cmd(*buffer);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_build_decode_cmd
*   @brief
*       Function to record the commands to execute the decode command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_build_decode_cmd(mmlib_handle decoder,                   // in: Decoder object
    const mmlib_dec_cmd_param  param,                      // in: Description of cmd
    mmlib_dec_cmd_buffer* buffer                           // in/out: Buffers used for the cmd
)
{
    mmlib_status result = MMLIB_STATUS_OK;

    MMlibNveJpegDecoder* pDecoder = reinterpret_cast<MMlibNveJpegDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pDecoder->build_decode_cmd(param, *buffer);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_get_cmd_size
*   @brief
*       Get cmd size
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_get_cmd_size(
    mmlib_handle        engine,
    mmlib_cmd_type      type,
    mmlib_cmd_size*     cmd_size)
{
    mmlib_status result = MMLIB_STATUS_OK;

    MMlibNveJpegEngine* pEngine = reinterpret_cast<MMlibNveJpegEngine*>(engine);
    result = pEngine->get_cmd_size(type, cmd_size);

    return result;
}

/**************************************************************************************************************
    *   mmlib_nve_jpeg_build_preamble_cmd()
    *   @brief
    *       Build preamble cmd
    ***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_build_preamble_cmd(mmlib_handle in, mmlib_handle out)
{
    // It is ok to do nothing here.
    mmlib_status result = MMLIB_STATUS_OK;

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_build_postamble_cmd
*   @brief
*       Build postamble cmd
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_build_postamble_cmd(mmlib_handle in, mmlib_handle out)
{
    // It is ok to do nothing here.
    mmlib_status result = MMLIB_STATUS_OK;

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_build_predication_cmd
*   @brief
*       Build prediction command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_build_predication_cmd(mmlib_handle engine,
    uint32* pCmdPtr,
    mmlib_buffer* pPredicationBuf,
    uint8 predPolarity)
{
    mmlib_status result = MMLIB_STATUS_OK;

    MMlibNveJpegEngine* pEngine = reinterpret_cast<MMlibNveJpegEngine*>(engine);
    result = pEngine->build_predication_cmd(
        pCmdPtr,
        pPredicationBuf,
        predPolarity);

    return result;
}


/**************************************************************************************************************
*   mmlib_nve_jpeg_build_marker_cmd
*   @brief
*       Build marker command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_build_marker_cmd(
    mmlib_handle  engine,
    uint32*       pCmdPtr,
    mmlib_buffer* pTsBuf)
{
    mmlib_status result = MMLIB_STATUS_OK;

    MMlibNveJpegEngine* pEngine = reinterpret_cast<MMlibNveJpegEngine*>(engine);
    result = pEngine->build_marker_cmd(
        pCmdPtr,
        pTsBuf);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_build_end_query_cmd
*   @brief
*       Build End Query command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_build_end_query_cmd(
    mmlib_handle            engine,
    mmlib_end_query_info    endQueryInfo,
    mmlib_cmd_buffer*       pCmdBuf,
    uint32*                 pCmdPtr)
{
    mmlib_status result = MMLIB_STATUS_OK;

    // Depending on the query type, call the appropriate function to build the end query command
    if (endQueryInfo.cmd_type == MMLIB_QUERY_CMD_TYPE_TIMESTAMP)
    {
        result = MMLIB_STATUS_OK;
    }
    else
    {
        result = MMLIB_STATUS_OK;
    }

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_jpeg_build_resolve_query_cmd
*   @brief
*       Build Resolve Query command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_jpeg_build_resolve_query_cmd(
    mmlib_handle                engine,
    mmlib_resolve_query_info    resolveQueryInfo,
    mmlib_cmd_buffer*          pCmdBuf,
    uint32*                     pCmdPtr)
{
    mmlib_status result = MMLIB_STATUS_OK;

    // Depending on the query type, call the appropriate function to build the resolve query command
    if (resolveQueryInfo.cmd_type == MMLIB_QUERY_CMD_TYPE_TIMESTAMP)
    {
        result = MMLIB_STATUS_OK;
    }
    else if (resolveQueryInfo.cmd_type == MMLIB_QUERY_CMD_TYPE_DECODE_STATISTICS)
    {
        result = MMLIB_STATUS_OK;
    }

    return result;
}


/**************************************************************************************************************
*   mmlib_nve_jpeg_fill_func_table
*   @brief
*       Function to set the function table with all the appropriate function pointers for different queues.
***************************************************************************************************************/
void mmlib_nve_jpeg_fill_func_table(mmlib_handle handle, mmlib_queue_type queueType, void* pFnTable)
{
    switch (queueType)
    {
        case mmlib_queue_type::MMLIB_QUEUE_TYPE_VIDEO_DECODE:
        {
            mmlib_dec_func_table* pTable = (mmlib_dec_func_table*)pFnTable;
            pTable->pfn_query_caps                      = mmlib_nve_jpeg_query_capability;
            pTable->pfn_create_decoder                  = mmlib_nve_jpeg_create_decoder;
            pTable->pfn_destroy_decoder                 = mmlib_nve_jpeg_destroy_decoder;
            pTable->pfn_get_decoder_size                = mmlib_nve_jpeg_get_decoder_size;
            pTable->pfn_get_decoder_buffer_requirement  = mmlib_nve_jpeg_get_decoder_buffer_requirement;
            pTable->pfn_get_create_cmd_size             = mmlib_nve_jpeg_get_create_cmd_size;
            pTable->pfn_get_decode_cmd_size             = mmlib_nve_jpeg_get_decode_cmd_size;
            pTable->pfn_get_ref_requirement             = mmlib_nve_jpeg_get_ref_requirement;
            pTable->pfn_get_target_requirement          = mmlib_nve_jpeg_get_target_requirement;
            pTable->pfn_init_session_buffer             = mmlib_nve_jpeg_init_session_buffer;
            pTable->pfn_build_create_cmd                = mmlib_nve_jpeg_build_create_cmd;
            pTable->pfn_build_decode_cmd                = mmlib_nve_jpeg_build_decode_cmd;
            pTable->pfn_get_cmd_size                    = mmlib_nve_jpeg_get_cmd_size;
            pTable->pfn_build_preamble_cmd              = mmlib_nve_jpeg_build_preamble_cmd;
            pTable->pfn_build_postamble_cmd             = mmlib_nve_jpeg_build_postamble_cmd;
            pTable->pfn_build_predication_cmd           = mmlib_nve_jpeg_build_predication_cmd;
            pTable->pfn_build_marker_cmd                = mmlib_nve_jpeg_build_marker_cmd;
            pTable->pfn_build_end_query_cmd             = mmlib_nve_jpeg_build_end_query_cmd;
            pTable->pfn_build_resolve_query_cmd         = mmlib_nve_jpeg_build_resolve_query_cmd;
            pTable->pfn_get_stat_info                   = nullptr;
            pTable->pfn_read_stat                       = nullptr;
            break;
        }
        default:
            break;
    }
}

#ifdef __cplusplus
}
#endif // __cplusplus
