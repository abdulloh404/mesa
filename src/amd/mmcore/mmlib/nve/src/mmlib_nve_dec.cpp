/*
 * SPDX-License-Identifier: MIT
 */

// Defines the common functions for all the queues supported by NVE.

#include "mmlib_nve_dec.h"
#include "nve_dec.h"
#include "nve_jpeg.h"
#include "mmlib_nve_helper.h"
#include "nveDecoderFwTypes.h"
#include <cstring>
#include <cmath>
#include <atomic>

using namespace NveFirmware;
using namespace Nve;

static const mmlib_dec_profile nve_decode_profile[] = {
    // codec,   {width, height}, { 420,   422,   444,   400 }, max bit depth, flags
    { MMLIB_DECODE_TYPE_H264, {4096, 2160},    {true, false,  true, false },  10, {{0, 0}} },
    { MMLIB_DECODE_TYPE_HEVC, {7680, 4320},    {true, true,   true, false },  10, {{1, 0}} },
    // VP9/AV1 width is limited to 7680.
    { MMLIB_DECODE_TYPE_VP9,  {7680, 4352},    {true, false, false, false },  10, {{0, 0}} },
    { MMLIB_DECODE_TYPE_AV1,  {7680, 4352},    {true, false,  true, true  },  10, {{0, 0}} }
};

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveDecodeEngine::MMlibNveDecodeEngine(const mmlib_init_input* pInput)
    :
    m_initInputInfo(*pInput),
    m_allocator(m_initInputInfo.allocator)
{
}

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveDecodeEngine::~MMlibNveDecodeEngine()
{
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::query_decode_capability
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::query_decode_capability(mmlib_dec_capability** cap,
    const mmlib_dec_profile* profile, uint32 buffer_size)
{
    *cap = static_cast<mmlib_dec_capability*>(m_allocator.pfn_mmlib_zalloc(
        m_allocator.alloc_ctx, sizeof(mmlib_dec_capability)));
    if (*cap == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    (*cap)->num_profile = static_cast<uint8>(buffer_size / sizeof(mmlib_dec_profile));

    (*cap)->profile = static_cast<mmlib_dec_profile*>(m_allocator.pfn_mmlib_zalloc(
        m_allocator.alloc_ctx, sizeof(mmlib_dec_profile) * (*cap)->num_profile));
    if ((*cap)->profile == nullptr)
    {
        m_allocator.pfn_mmlib_free(m_allocator.alloc_ctx, *cap);
        *cap = nullptr;
        return MMLIB_STATUS_FAIL;
    }

    memcpy((*cap)->profile, profile, sizeof(mmlib_dec_profile) * (*cap)->num_profile);
    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::create_decoder
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::create_decoder(const mmlib_dec_session_param& param,
    mmlib_handle* decoder)
{
    switch (param.codec)
    {
    case MMLIB_DECODE_TYPE_H264:
        *decoder = mmlib_new<MMlibNveDecoderH264>(&m_allocator, this, param);
        break;

    case MMLIB_DECODE_TYPE_HEVC:
        *decoder = mmlib_new<MMlibNveDecoderHEVC>(&m_allocator, this, param);
        break;

    case MMLIB_DECODE_TYPE_VP9:
        *decoder = mmlib_new<MMlibNveDecoderVP9>(&m_allocator, this, param);
        break;

    case MMLIB_DECODE_TYPE_AV1:
        *decoder = mmlib_new<MMlibNveDecoderAV1>(&m_allocator, this, param);
        break;

    case MMLIB_DECODE_TYPE_MJPEG:
        *decoder = mmlib_new<MMlibNveJpegDecoder>(&m_allocator, this, param);
        break;

    default:
        *decoder = nullptr;
        break;
    }

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::get_decoder_size
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::get_decoder_size(uint32* size)
{
    // TODO: this API is currently not called, missing codec info.
    *size = sizeof(MMlibNveDecoder);
    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::get_decoder_buffer_requirement
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::get_decoder_buffer_requirement(const mmlib_dec_session_param& param,
    mmlib_dec_buffer_requirements* req)
{
    uint32 buffer_size = get_sw_context_size();

    // For MJPEG decode, only SW context buffer is needed. For other codecs, both SW and HW context buffers are needed.
    if (param.codec != MMLIB_DECODE_TYPE_MJPEG)
    {
        buffer_size += get_hw_context_size(param);
    }

    req->size = buffer_size;

    // No need to CPU access for context buffers.
    req->cpu_access = 0;

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::get_sw_context_size
*   @brief
*       SW context size for session context
***************************************************************************************************************/
uint32 MMlibNveDecodeEngine::get_sw_context_size()
{
    return Nve::Helper::AlignValue(SESSION_CONTEXT_BUFFER_SIZE, Nve::Helper::SessionAlignment);
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::get_hw_context_size
*   @brief
*       HW context size for command context
***************************************************************************************************************/
uint32 MMlibNveDecodeEngine::get_hw_context_size(const mmlib_dec_session_param& param)
{
    uint32 buffer_size;
    uint32 video_resolution = param.max_extent.width * param.max_extent.height;

    if (video_resolution > Nve::Helper::WidthUHD * Nve::Helper::HeightUHD)
    {
        buffer_size = HW_CONTEXT_BUFFER_SIZE_MAX;
    }
    else if (video_resolution > 1920 * 1088)
    {
        buffer_size = HW_CONTEXT_BUFFER_SIZE_UHD;
    }
    else
    {
        buffer_size = HW_CONTEXT_BUFFER_SIZE_HD;
    }

    return Nve::Helper::AlignValue(buffer_size, Nve::Helper::SessionAlignment);
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::get_dpb_size
*   @brief
*
***************************************************************************************************************/
uint32 MMlibNveDecodeEngine::get_dpb_size(uint32 width, uint32 height, mmlib_video_subsample subSample)
{
    // TODO: allocate worst case DPB inside session buffer for now.
    uint32 dbpSize = Nve::Helper::IsLargerThan4k(width, height) ?
        DPB_WORST_CASE_BUFFER_SIZE_8K : DPB_WORST_CASE_BUFFER_SIZE;

    // 444 dpb buffer takes about 2 times size of 420 dpb
    // 422 dpb buffer takes about 1.5 times size of 420 dpb (full-width chroma vs half-width)
    if (subSample == MMLIB_YUV_444)
    {
        dbpSize = dbpSize * 2;
    }
    else if (subSample == MMLIB_YUV_422)
    {
        dbpSize = dbpSize * 3 / 2;
    }

    return Nve::Helper::AlignValue(dbpSize, Nve::Helper::DpbAlignment);
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::get_dec_ref_requirement
*   @brief  Returns DPB slot requirements; max_extent includes per-slot overhead.
*
*   @note   NO change to actual decode pipeline dimensions (only for DPB memory sizing).
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::get_dec_ref_requirement(const mmlib_dec_session_param& param,
    mmlib_dec_image_requirements* req)
{
    if (!req)
    {
        return MMLIB_STATUS_FAIL;
    }
    *req = {};

    const uint32                width     = param.max_extent.width;
    const uint32                height    = param.max_extent.height;
    const mmlib_video_subsample subSample = param.sub_sample;

    if ((width == 0) || (height == 0))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    const uint32 kTileAlign  = 64;
    const uint32 kTileHeight = 4;

    uint32 alignedWidth  = Nve::Helper::AlignValue(width,  kTileAlign);
    uint32 alignedHeight = Nve::Helper::AlignValue(height, kTileAlign);

    const uint32 kMapChunkPixels   = 4096;
    const uint32 kMapBytesPerChunk = 32;
    const uint32 kMapHeightAlign   = 16;

    uint32 mapPitch = kMapBytesPerChunk * ((alignedWidth + kMapChunkPixels - 1) / kMapChunkPixels);

    uint32 yRows = (alignedHeight + kTileHeight - 1) / kTileHeight;
    yRows = ((yRows + kMapHeightAlign - 1) / kMapHeightAlign) * kMapHeightAlign;

    uint32 uvHeight = (subSample == MMLIB_YUV_420) ? alignedHeight / 2 : alignedHeight;
    uint32 uvRows   = (uvHeight + kTileHeight - 1) / kTileHeight;
    uvRows = ((uvRows + kMapHeightAlign - 1) / kMapHeightAlign) * kMapHeightAlign;

    uint32 numChromaPlanes = (subSample == MMLIB_YUV_444) ? 2 : 1;
    uint32 mapPerSlot      = mapPitch * (yRows + uvRows * numChromaPlanes);

    uint32 chromaNum = 3;
    uint32 chromaDen = 2;
    if (subSample == MMLIB_YUV_422)      { chromaNum = 4; }
    else if (subSample == MMLIB_YUV_444) { chromaNum = 6; }

    uint32 numerator   = mapPerSlot * chromaDen;
    uint32 denominator = alignedHeight * chromaNum;
    uint32 extraWidth  = (numerator + denominator - 1) / denominator;

    req->max_extent.width  = alignedWidth + extraWidth;
    req->max_extent.height = alignedHeight;
    req->min_extent        = req->max_extent;

    req->num_formats = 1;

    // extraWidth is sized for 1 byte per sample, so it over-allocates for 16-bit container formats.
    const bool is8Bit  = (param.max_bit_depth <= 8);
    if (subSample == MMLIB_YUV_422)
    {
        req->formats[0] = is8Bit ? MMLIB_PIXEL_FORMAT_YV16 : MMLIB_PIXEL_FORMAT_I216;
    }
    else if (subSample == MMLIB_YUV_444)
    {
        req->formats[0] = is8Bit ? MMLIB_PIXEL_FORMAT_YV24 : MMLIB_PIXEL_FORMAT_I416;
    }
    else
    {
        req->formats[0] = is8Bit ? MMLIB_PIXEL_FORMAT_NV12 : MMLIB_PIXEL_FORMAT_P010;
    }

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::get_dec_target_requirement
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::get_dec_target_requirement(const mmlib_dec_session_param& param,
    mmlib_dec_image_requirements* req)
{
    if (!req)
    {
        return MMLIB_STATUS_FAIL;
    }

    // no scaling thus min == max
    req->max_extent = param.max_extent;
    req->min_extent = param.max_extent;

    // no dithering support for now
    req->num_formats = 1;

    if (param.codec == MMLIB_DECODE_TYPE_MJPEG)
    {
        // DXVA MJPEG decode support output formats only 8-bit in 420, 422 and 444 subsampling,
        // and 10/12-bit formats are supported by NVE JPEG decode.
        if (param.sub_sample == MMLIB_YUV_444)
        {
            if (param.max_bit_depth == 8)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_AYUV;
            }
            else if (param.max_bit_depth == 10)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_Y410;
            }
            else if (param.max_bit_depth == 12)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_Y416;
            }
        }
        else if (param.sub_sample == MMLIB_YUV_420)
        {
            if (param.max_bit_depth == 8)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_NV12;
            }
            else if (param.max_bit_depth == 10)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_P010;
            }
        }
        else if (param.sub_sample == MMLIB_YUV_422)
        {
            // NVE JPEG decode writes semi-planar 422 (P208) for 4:2:2 subsampling.
            req->formats[0] = MMLIB_PIXEL_FORMAT_P208;
        }
    }
    else
    {
        // For non-MJPEG decode, 4:4:4 is converted by the FW post-processor to packed AYUV/Y410, 4:2:0 is
        // written as NV12/P010, and 4:2:2 is written as semi-planar P208/P210 (the post-processor's default
        // layout). Reporting the 4:2:2 native format lets the client insert a P208 -> YUY2 conversion.
        if (param.sub_sample == MMLIB_YUV_444)
        {
            if (param.max_bit_depth == 8)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_AYUV;
            }
            else if (param.max_bit_depth == 10)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_Y410;
            }
        }
        else if (param.sub_sample == MMLIB_YUV_420)
        {
            if (param.max_bit_depth == 8)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_NV12;
            }
            else if (param.max_bit_depth == 10)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_P010;
            }
        }
        else if (param.sub_sample == MMLIB_YUV_422)
        {
            if (param.max_bit_depth == 8)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_P208;
            }
            else if (param.max_bit_depth == 10)
            {
                req->formats[0] = MMLIB_PIXEL_FORMAT_P210;
            }
        }
    }

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::get_nve_dec_properties
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::get_nve_dec_properties(
    mmlib_hw_info* hw_info,
    mmlib_dec_capability** mmlib_dec_cap,
    mmlib_nve_dec_engine_properties* mmlib_nve_dec_engine_properties)
{
    mmlib_status result = MMLIB_STATUS_OK;

    result = query_decode_capability(mmlib_dec_cap, nve_decode_profile, sizeof(nve_decode_profile));

    mmlib_nve_dec_engine_properties->min_dpb_pitch_alignment = 64;        ///< Min pitch alignment for dpb.
    mmlib_nve_dec_engine_properties->flags.support_bank_pipe_swizzle = 0;
    mmlib_nve_dec_engine_properties->flags.support_dynamic_feedback_buffer = 0;
    mmlib_nve_dec_engine_properties->flags.support_luma_histogram = 1;
    mmlib_nve_dec_engine_properties->flags.support_array_of_textures = 1;
    mmlib_nve_dec_engine_properties->flags.support_unified_decode_target = 0;
    mmlib_nve_dec_engine_properties->histogram_bin_count = POSTPROC_HIST_NUM_BINS;
    mmlib_nve_dec_engine_properties->histogram_counter_bit_depth = 32;
    mmlib_nve_dec_engine_properties->histogram_component_mask =
        MMLIB_DEC_HISTOGRAM_COMPONENT_Y | MMLIB_DEC_HISTOGRAM_COMPONENT_U | MMLIB_DEC_HISTOGRAM_COMPONENT_V;

    return result;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::get_cmd_size
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::get_cmd_size(mmlib_cmd_type type, mmlib_cmd_size* cmd_size)
{
    // Commands this engine does not support report size 0, which callers skip. A failure status would be fatal for them.
    cmd_size->cmd_size = 0;
    cmd_size->cmd_patch_size = 0;
    cmd_size->embedded_patch_size = 0;
    cmd_size->embedded_size = 0;

    switch (type)
    {
    case mmlib_cmd_type::MMLIB_END_QUERY_DEC_STAT_CMD:
        // One CMD_COMMON_OP_BUFFER command whose descriptor is placed in embedded data
        cmd_size->cmd_size      = Nve::Helper::NveCmdSize;
        cmd_size->embedded_size = sizeof(nve_common_op_end_query_decode_stats_t);
        break;

    case mmlib_cmd_type::MMLIB_RESOLVE_QUERY_DEC_STAT_CMD:
        // One CMD_COMMON_OP_BUFFER command whose descriptor is placed in embedded data
        cmd_size->cmd_size      = Nve::Helper::NveCmdSize;
        cmd_size->embedded_size = sizeof(nve_common_op_resolve_decode_stats_t);
        break;

    default:
        // Timestamps and the other common commands are not supported yet
        break;
    }

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::build_resolve_query_cmd
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::build_resolve_query_cmd(
    uint32                  queryCount,
    mmlib_cmd_buffer*       pCmdBuf)
{
    // Decode statistics: the firmware converts queryCount query slots, which each hold a frame's feedback record, into
    // D3D12 decode statistics results. It does so when the command's IB completes, after every earlier decode.
    mmlib_buffer* pCommand  = nullptr;
    mmlib_buffer* pEmbedded = nullptr;
    mmlib_buffer* pSlots    = nullptr;
    mmlib_buffer* pResults  = nullptr;

    for (uint8 i = 0; (pCmdBuf != nullptr) && (i < pCmdBuf->num_buffers); i++)
    {
        switch (pCmdBuf->buffers[i].buffer_type)
        {
        case MMLIB_COMMAND_BUFFER:
            pCommand = &pCmdBuf->buffers[i];
            break;
        case MMLIB_EMBEDDED_BUFFER:
            pEmbedded = &pCmdBuf->buffers[i];
            break;
        case MMLIB_FEEDBACK_BUFFER:
            pSlots = &pCmdBuf->buffers[i];      // the first query slot to resolve
            break;
        case MMLIB_QUERY_BUFFER:
            pResults = &pCmdBuf->buffers[i];    // where the first result goes
            break;
        default:
            break;
        }
    }

    if ((pCommand == nullptr) || (pCommand->cpu_ptr == nullptr) ||
        (pEmbedded == nullptr) || (pEmbedded->cpu_ptr == nullptr) || (pEmbedded->gpu_address.addr == 0) ||
        (pSlots == nullptr) || (pSlots->gpu_address.addr == 0) ||
        (pResults == nullptr) || (pResults->gpu_address.addr == 0))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    nve_common_op_resolve_decode_stats_t* pOp =
        reinterpret_cast<nve_common_op_resolve_decode_stats_t*>(pEmbedded->cpu_ptr);
    memset(pOp, 0, sizeof(*pOp));
    pOp->header.op_type        = NVE_COMMON_OP_RESOLVE_DECODE_STATS;
    pOp->header.version        = NVE_COMMON_OP_VERSION;
    pOp->header.size_bytes     = sizeof(*pOp);
    pOp->query_slot_address_lo = pSlots->gpu_address.u.addr_lo;
    pOp->query_slot_address_hi = pSlots->gpu_address.u.addr_hi;
    pOp->query_slot_stride     = sizeof(uvd_feedback_t);            // the slot size reported by get_stat_info
    pOp->query_count           = queryCount;
    pOp->result_address_lo     = pResults->gpu_address.u.addr_lo;
    pOp->result_address_hi     = pResults->gpu_address.u.addr_hi;
    pOp->result_stride         = sizeof(nve_decode_stats_result_t); // D3D12 results are packed

    MMlibNveDecoder::write_fw_command(pCommand->cpu_ptr, pEmbedded->gpu_address.addr, CMD_COMMON_OP_BUFFER);

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::build_end_query_cmd
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::build_end_query_cmd(
    mmlib_cmd_buffer* pCmdBuf)
{
    // Decode statistics: the firmware writes the feedback record of the session's last decode into the query slot.
    mmlib_buffer* pCommand  = nullptr;
    mmlib_buffer* pEmbedded = nullptr;
    mmlib_buffer* pSession  = nullptr;
    mmlib_buffer* pSlot     = nullptr;

    for (uint8 i = 0; (pCmdBuf != nullptr) && (i < pCmdBuf->num_buffers); i++)
    {
        switch (pCmdBuf->buffers[i].buffer_type)
        {
        case MMLIB_COMMAND_BUFFER:
            pCommand = &pCmdBuf->buffers[i];
            break;
        case MMLIB_EMBEDDED_BUFFER:
            pEmbedded = &pCmdBuf->buffers[i];
            break;
        case MMLIB_SESSION_BUFFER:
            pSession = &pCmdBuf->buffers[i];
            break;
        case MMLIB_FEEDBACK_BUFFER:
            pSlot = &pCmdBuf->buffers[i];   // the query slot
            break;
        default:
            break;
        }
    }

    if ((pCommand == nullptr) || (pCommand->cpu_ptr == nullptr) ||
        (pEmbedded == nullptr) || (pEmbedded->cpu_ptr == nullptr) || (pEmbedded->gpu_address.addr == 0) ||
        (pSession == nullptr) || (pSession->gpu_address.addr == 0) ||
        (pSlot == nullptr) || (pSlot->gpu_address.addr == 0))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    nve_common_op_end_query_decode_stats_t* pOp =
        reinterpret_cast<nve_common_op_end_query_decode_stats_t*>(pEmbedded->cpu_ptr);
    memset(pOp, 0, sizeof(*pOp));
    pOp->header.op_type             = NVE_COMMON_OP_END_QUERY_DECODE_STATS;
    pOp->header.version             = NVE_COMMON_OP_VERSION;
    pOp->header.size_bytes          = sizeof(*pOp);
    pOp->session_context_address_lo = pSession->gpu_address.u.addr_lo;
    pOp->session_context_address_hi = pSession->gpu_address.u.addr_hi;
    pOp->query_slot_address_lo      = pSlot->gpu_address.u.addr_lo;
    pOp->query_slot_address_hi      = pSlot->gpu_address.u.addr_hi;

    MMlibNveDecoder::write_fw_command(pCommand->cpu_ptr, pEmbedded->gpu_address.addr, CMD_COMMON_OP_BUFFER);

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::build_marker_cmd
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::build_marker_cmd(
    uint32*       pCmdPtr,
    mmlib_buffer* pTsBuf)
{
    // unsupported cmd.
    return MMLIB_STATUS_UNSUPPORTED;
}

/**************************************************************************************************************
*   MMlibNveDecodeEngine::build_predication_cmd
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecodeEngine::build_predication_cmd(uint32* pCmdPtr,
    mmlib_buffer* pPredicationBuf,
    uint8 predPolarity)
{
    // unsupported cmd.
    return MMLIB_STATUS_UNSUPPORTED;
}



#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

/**************************************************************************************************************
*   mmlib_nve_dec_create_engine_context()
*   @brief
*       Function called by client to create NVE Engine context.
***************************************************************************************************************/
mmlib_status mmlib_nve_dec_create_engine_context(const mmlib_init_input* input, mmlib_init_output* output)
{
    mmlib_status result = MMLIB_STATUS_FAIL;

    // Do not validate ASIC family ID or device ID since they are only used by MMLIB to do potential workarounds
    if ((input != nullptr) &&
        (output != nullptr) &&
        (input->allocator.pfn_mmlib_zalloc != nullptr) &&
        (input->allocator.pfn_mmlib_free != nullptr)   &&
        (input->allocator.alloc_ctx != nullptr))
    {
        // Create nve decode engine
        output->handle = mmlib_new<MMlibNveDecodeEngine>(&input->allocator, input);
        result = MMLIB_STATUS_OK;

        // Set the supported queue type based on the platform
        output->supported_queue = mmlib_queue_type_support::MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_DECODE;
    }

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_destroy_engine_context()
*   @brief
*       Function called by client to destroy the NVE Engine context after it's use is done.
***************************************************************************************************************/
mmlib_status mmlib_nve_dec_destroy_engine_context(mmlib_handle handle)
{
    mmlib_status  result = MMLIB_STATUS_OK;

    // TODO: Add handling to ensure all the decode objects associated with this engine context are destroyed
    // before the engine is destroyed.

    MMlibNveDecodeEngine *pDecodeEngine = static_cast<MMlibNveDecodeEngine*>(handle);
    mmlib_allocator allocator = pDecodeEngine->get_allocator();
    mmlib_delete<MMlibNveDecodeEngine>(pDecodeEngine, &allocator);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_query_capability
*   @brief
*       Function to get the capability of the decoder
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_query_capability(mmlib_handle engineContextObj, mmlib_dec_capability** cap)
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->query_decode_capability(cap, nve_decode_profile, sizeof(nve_decode_profile));

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_create_decoder
*   @brief
*       Function to create a decoder object
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_create_decoder(mmlib_handle handle,
    const mmlib_dec_session_param  param,  // in: Description of decode session
    mmlib_handle* decoder)                 // out: Created decode session object
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(handle);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->create_decoder(param, decoder);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_destroy_decoder
*   @brief
*       Function to destroy a decoder object
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_destroy_decoder(mmlib_handle decoder)    // in: Decode session object to be destroyed
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveDecoder* pDecoder = reinterpret_cast<MMlibNveDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    mmlib_allocator allocator = pDecoder->get_allocator();
    mmlib_delete<MMlibNveDecoder>(pDecoder, &allocator);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_get_decoder_size
*   @brief
*       Function to get the decoder object size
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_get_decoder_size(mmlib_handle engineContextObj,
    uint32* size)                      // in/out: Size of the memory required
{
    mmlib_status    result = MMLIB_STATUS_OK;

    *size = 0;
    MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->get_decoder_size(size);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_get_decoder_buffer_requirement
*   @brief
*       Function to get the internal memory required by the HW decoder per session
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_get_decoder_buffer_requirement(mmlib_handle engineContextObj,
    const mmlib_dec_session_param  param, // in: Description of the session
    mmlib_dec_buffer_requirements* req)  // in/out: Attributes of the memory required
{
    mmlib_status    result = MMLIB_STATUS_OK;

    *req = {};
    MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->get_decoder_buffer_requirement(param, req);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_get_create_cmd_size
*   @brief
*       Function to get the internal memory required for each create command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_get_create_cmd_size(mmlib_handle decoder,               // in: Decoder object
    mmlib_cmd_size* size)                               // in/out: Sizes required for the Cmd
{
    mmlib_status    result = MMLIB_STATUS_OK;

    // Reset the parameters
    size->cmd_size = 0;
    size->cmd_patch_size = 0;
    size->embedded_patch_size = 0;
    size->embedded_size = 0;

    MMlibNveDecoder* pDecoder = reinterpret_cast<MMlibNveDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pDecoder->get_create_cmd_size(size);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_get_decode_cmd_size
*   @brief
*       Function to get the internal memory required for each decode command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_get_decode_cmd_size(mmlib_handle decoder,             // in: Decoder object
    const mmlib_dec_cmd_param  param,                 // in: Description of the Cmd
    mmlib_cmd_size* size)                             // in/out: Sizes required for the Cmd
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveDecoder* pDecoder = reinterpret_cast<MMlibNveDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pDecoder->get_decode_cmd_size(param, size);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_get_ref_requirement
*   @brief
*       Function to get the reference image requirements for the decode session
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_get_ref_requirement(mmlib_handle engineContextObj,
    const mmlib_dec_session_param  param,      // in: Description of the session
    mmlib_dec_image_requirements*  req)        // in/out: Reference image requirements
{
    mmlib_status    result = MMLIB_STATUS_OK;
    if (req == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    *req = {};

    MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->get_dec_ref_requirement(param, req);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_get_target_requirement
*   @brief
*       Function to get the target requirements for the decode session
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_get_target_requirement(mmlib_handle engineContextObj,
    const mmlib_dec_session_param  param,   // in: Description of the session
    mmlib_dec_image_requirements*  req)     // in/out: Target image requirements
{
    mmlib_status    result = MMLIB_STATUS_OK;
    if (req == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    *req = {};

    MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engineContextObj);
    if (pEngine == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pEngine->get_dec_target_requirement(param, req);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_init_session_buffer
*   @brief
*       Function to initialize session buffer
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_init_session_buffer(mmlib_handle decoder,                   // in: Decoder object
    void* cpu_ptr                                         // in/out: CPU mapped address of session buffer
)
{
    // placeholder for now
    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   mmlib_nve_dec_build_create_cmd
*   @brief
*       Function to record the commands to execute the create command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_build_create_cmd(mmlib_handle decoder,                   // in: Decoder object
    mmlib_dec_cmd_buffer* buffer                          // in/out: Buffers used for the cmd
)
{
    mmlib_status    result = MMLIB_STATUS_OK;

    MMlibNveDecoder* pDecoder = reinterpret_cast<MMlibNveDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pDecoder->build_create_cmd(*buffer);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_build_decode_cmd
*   @brief
*       Function to record the commands to execute the decode command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_build_decode_cmd(mmlib_handle decoder,                   // in: Decoder object
    const mmlib_dec_cmd_param  param,                      // in: Description of cmd
    mmlib_dec_cmd_buffer* buffer                           // in/out: Buffers used for the cmd
)
{
    mmlib_status result = MMLIB_STATUS_OK;

    MMlibNveDecoder* pDecoder = reinterpret_cast<MMlibNveDecoder*>(decoder);
    if (pDecoder == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }
    result = pDecoder->build_decode_cmd(param, *buffer);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_get_cmd_size
*   @brief
*       Get cmd size
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_get_cmd_size(
    mmlib_handle        engine,
    mmlib_cmd_type      type,
    mmlib_cmd_size*     cmd_size)
{
    mmlib_status result = MMLIB_STATUS_OK;

    MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engine);
    result = pEngine->get_cmd_size(type, cmd_size);

    return result;
}

/**************************************************************************************************************
    *   mmlib_nve_dec_build_preamble_cmd()
    *   @brief
    *       Build preamble cmd
    ***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_build_preamble_cmd(mmlib_handle in, mmlib_handle out)
{
    // It is ok to do nothing here.
    mmlib_status result = MMLIB_STATUS_OK;

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_build_postamble_cmd
*   @brief
*       Build postamble cmd
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_build_postamble_cmd(mmlib_handle in, mmlib_handle out)
{
    // It is ok to do nothing here.
    mmlib_status result = MMLIB_STATUS_OK;

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_build_predication_cmd
*   @brief
*       Build prediction command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_build_predication_cmd(mmlib_handle engine,
    uint32* pCmdPtr,
    mmlib_buffer* pPredicationBuf,
    uint8 predPolarity)
{
    mmlib_status result = MMLIB_STATUS_OK;

    MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engine);
    result = pEngine->build_predication_cmd(
        pCmdPtr,
        pPredicationBuf,
        predPolarity);

    return result;
}


/**************************************************************************************************************
*   mmlib_nve_dec_build_marker_cmd
*   @brief
*       Build marker command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_build_marker_cmd(
    mmlib_handle  engine,
    uint32*       pCmdPtr,
    mmlib_buffer* pTsBuf)
{
    mmlib_status result = MMLIB_STATUS_OK;

    MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engine);
    result = pEngine->build_marker_cmd(
        pCmdPtr,
        pTsBuf);

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_build_end_query_cmd
*   @brief
*       Build End Query command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_build_end_query_cmd(
    mmlib_handle            engine,
    mmlib_end_query_info    endQueryInfo,
    mmlib_cmd_buffer*       pCmdBuf,
    uint32*                 pCmdPtr)
{
    mmlib_status result = MMLIB_STATUS_OK;

    if (endQueryInfo.cmd_type == MMLIB_QUERY_CMD_TYPE_DECODE_STATISTICS)
    {
        MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engine);
        result = (pEngine != nullptr) ? pEngine->build_end_query_cmd(pCmdBuf) : MMLIB_STATUS_INVALID_PARAM;
    }
    // Timestamps are not supported yet: get_cmd_size reports 0 for them, so callers do not build them

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_dec_build_resolve_query_cmd
*   @brief
*       Build Resolve Query command
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_dec_build_resolve_query_cmd(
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
        MMlibNveDecodeEngine* pEngine = reinterpret_cast<MMlibNveDecodeEngine*>(engine);
        result = (pEngine != nullptr) ? pEngine->build_resolve_query_cmd(resolveQueryInfo.decode_statistics.query_count, pCmdBuf)
                                      : MMLIB_STATUS_INVALID_PARAM;
    }

    return result;
}

/**************************************************************************************************************
*   convert_feedback_status
*   @brief
*       Maps the firmware's decode status (uvd_feedback_t.status) to the decode status reported to clients.
***************************************************************************************************************/
static mmlib_dec_status convert_feedback_status(uint32 feedbackStatus)
{
    mmlib_dec_status status = MMLIB_DEC_STATUS_CONTINUE_SKIP_DISPLAY;   // no usable frame (or an unknown status)

    switch (feedbackStatus)
    {
    case NVE_FEEDBACK_STATUS_OK:
    case NVE_FEEDBACK_STATUS_OK_SKIP_FRAME:
        status = MMLIB_DEC_STATUS_OK;
        break;

    case NVE_FEEDBACK_STATUS_INVALID_SLICE_PARAM:
    case NVE_FEEDBACK_STATUS_SLICE_HEADER_DECODE_ERROR:
    case NVE_FEEDBACK_STATUS_SLICE_OR_FRAME_CONCEALED:
        // Bitstream errors: the frame was decoded with the damaged parts skipped or concealed
        status = MMLIB_DEC_STATUS_CONTINUE;
        break;

    default:
        break;
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_dec_get_stat_info
*   @brief
*       Get the layout of the decode statistics in an EndQuery query slot: the slot holds one uvd_feedback_t.
***************************************************************************************************************/
static mmlib_status mmlib_api_entry mmlib_nve_dec_get_stat_info(
    mmlib_handle         engine,
    mmlib_dec_stat_info* info)
{
    if ((engine == nullptr) || (info == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    info->slot_size = sizeof(uvd_feedback_t);

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   mmlib_nve_dec_read_stat
*   @brief
*       Read the decode statistics of a frame from its EndQuery query slot. The firmware writes the frame's
*       status_report_feedback_number into the record last, so the record is read only once that number is there.
***************************************************************************************************************/
static mmlib_status mmlib_api_entry mmlib_nve_dec_read_stat(
    mmlib_handle    engine,
    const void*     slot,
    uint32          slot_size,
    uint32          status_report_num,
    mmlib_dec_stat* stat)
{
    if ((engine == nullptr) || (slot == nullptr) || (stat == nullptr) ||
        (slot_size < sizeof(uvd_feedback_t)) || (status_report_num == 0))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    memset(stat, 0, sizeof(*stat));

    // The GPU writes the slot while the CPU reads it
    const volatile uvd_feedback_t* pRecord = static_cast<const volatile uvd_feedback_t*>(slot);

    // A slot reset to zeros, or still holding the record of its previous use, carries another number
    if (pRecord->status_report_feedback_number == status_report_num)
    {
        std::atomic_thread_fence(std::memory_order_acquire);   // read the record only after its number

        stat->valid            = 1;
        stat->engine_status    = pRecord->status;
        stat->status           = convert_feedback_status(stat->engine_status);
        stat->num_mbs_affected = 0;                            // the firmware does not report it
    }

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   mmlib_nve_dec_fill_func_table
*   @brief
*       Function to set the function table with all the appropriate function pointers for different queues.
***************************************************************************************************************/
void mmlib_nve_dec_fill_func_table(mmlib_handle handle, mmlib_queue_type queueType, void* pFnTable)
{
    switch (queueType)
    {
        case mmlib_queue_type::MMLIB_QUEUE_TYPE_VIDEO_DECODE:
        {
            mmlib_dec_func_table* pTable = (mmlib_dec_func_table*)pFnTable;
            pTable->pfn_query_caps                      = mmlib_nve_dec_query_capability;
            pTable->pfn_create_decoder                  = mmlib_nve_dec_create_decoder;
            pTable->pfn_destroy_decoder                 = mmlib_nve_dec_destroy_decoder;
            pTable->pfn_get_decoder_size                = mmlib_nve_dec_get_decoder_size;
            pTable->pfn_get_decoder_buffer_requirement  = mmlib_nve_dec_get_decoder_buffer_requirement;
            pTable->pfn_get_create_cmd_size             = mmlib_nve_dec_get_create_cmd_size;
            pTable->pfn_get_decode_cmd_size             = mmlib_nve_dec_get_decode_cmd_size;
            pTable->pfn_get_ref_requirement             = mmlib_nve_dec_get_ref_requirement;
            pTable->pfn_get_target_requirement          = mmlib_nve_dec_get_target_requirement;
            pTable->pfn_init_session_buffer             = mmlib_nve_dec_init_session_buffer;
            pTable->pfn_build_create_cmd                = mmlib_nve_dec_build_create_cmd;
            pTable->pfn_build_decode_cmd                = mmlib_nve_dec_build_decode_cmd;
            pTable->pfn_get_cmd_size                    = mmlib_nve_dec_get_cmd_size;
            pTable->pfn_build_preamble_cmd              = mmlib_nve_dec_build_preamble_cmd;
            pTable->pfn_build_postamble_cmd             = mmlib_nve_dec_build_postamble_cmd;
            pTable->pfn_build_predication_cmd           = mmlib_nve_dec_build_predication_cmd;
            pTable->pfn_build_marker_cmd                = mmlib_nve_dec_build_marker_cmd;
            pTable->pfn_build_end_query_cmd             = mmlib_nve_dec_build_end_query_cmd;
            pTable->pfn_build_resolve_query_cmd         = mmlib_nve_dec_build_resolve_query_cmd;
            pTable->pfn_get_stat_info                   = mmlib_nve_dec_get_stat_info;
            pTable->pfn_read_stat                       = mmlib_nve_dec_read_stat;
            break;
        }

        default:
            break;
    }
}

#ifdef __cplusplus
}
#endif // __cplusplus
