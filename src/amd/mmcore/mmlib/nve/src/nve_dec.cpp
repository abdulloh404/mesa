/*
 * SPDX-License-Identifier: MIT
 */

#include <string.h>
#include <stdint.h>

#include "nve_dec.h"
#include "mmlib_nve_helper.h"
#include "nveDecoderFwTypes.h"
#include "VP9DecoderConstants.h"

using namespace NveFirmware;
using namespace Nve;

// =====================================================================================================================
// Write one NVE packet that NVE decode command consists of
static uint32* WriteNvePacket(uint32* pCmdSpace, uint32 regAddr, uint32 value)
{
    Nve::Helper::PM4_TYPE_0_HEADER header = {};
    header.base = regAddr;

    // Write type of packet followed by value
    *pCmdSpace++ = header.u32All;
    *pCmdSpace++ = value;

    return pCmdSpace;
}

// =====================================================================================================================
// Write One NVE command that consists of multiple packets
static uint32* WriteNveCommand(
    uint32* pCmdSpace,
    uint32 addrLow,
    uint32 addrHigh,
    uint32 cmdId)
{
    UVD_GPCOM_VCPU_DATA0 uvdGpcomVcpuData0 = {};
    uvdGpcomVcpuData0.data0.DATA0 = addrLow;  // lower 32 bits
    pCmdSpace = WriteNvePacket(pCmdSpace, static_cast<uint32>(mmUVD_GPCOM_VCPU_DATA0), uvdGpcomVcpuData0.u32All);

    UVD_GPCOM_VCPU_DATA1 uvdGpcomVcpuData1 = {};
    uvdGpcomVcpuData1.data1.DATA1 = addrHigh; // higher 32 bits
    pCmdSpace = WriteNvePacket(pCmdSpace, static_cast<uint32>(mmUVD_GPCOM_VCPU_DATA1), uvdGpcomVcpuData1.u32All);

    UVD_GPCOM_VCPU_CMD uvdGpcomVcpuCmd = {};
    uvdGpcomVcpuCmd.cmd.CMD_SEND = 0;
    uvdGpcomVcpuCmd.cmd.CMD = cmdId;
    uvdGpcomVcpuCmd.cmd.CMD_SOURCE = 0;
    pCmdSpace = WriteNvePacket(pCmdSpace, static_cast<uint32>(mmUVD_GPCOM_VCPU_CMD), uvdGpcomVcpuCmd.u32All);

    return pCmdSpace;
}

// =====================================================================================================================
uint32* MMlibNveDecoder::write_fw_command(
    uint32* pCmdSpace,
    uint64  address,
    uint32  cmdId)
{
    return WriteNveCommand(pCmdSpace, static_cast<uint32>(address), static_cast<uint32>(address >> 32), cmdId);
}

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveDecoder::MMlibNveDecoder(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param)
    :m_pEngine(pEngine), m_allocator{ pEngine->get_allocator() }, m_param(param),
    m_dpbSize(0), m_dpbSizeWorstCase(0), m_frame_index(0),
    m_embedded_buffer(nullptr), m_session_buffer(nullptr), m_bitstream_buffer(nullptr),
    m_histogram_buffer{}, m_postproc_started(false),
    m_pLumaPlane(nullptr), m_pChromaPlane(nullptr), m_pDpbPlane(nullptr),
    m_begin_cmd_ptr(nullptr),m_begin_embedded_ptr(nullptr),
    m_cmd_ptr(nullptr), m_embedded_ptr(nullptr),
    m_session_offset(0), m_bitstream_offset(0)
{
    m_session_id = static_cast<uint32>(reinterpret_cast<uint64>(this));
}

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveDecoder::~MMlibNveDecoder()
{
}

/**************************************************************************************************************
*   MMlibNveDecoder::get_create_cmd_size
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecoder::get_create_cmd_size(mmlib_cmd_size* size)
{
    uint32 cmd_size = 0;
    uint32 num_cmd_patch = 0;
    uint32 embedded_size = 0;
    uint32 num_embedded_patch = 0;

    // 1. SW context buffer
    cmd_size += Nve::Helper::NveCmdSize;
    num_cmd_patch += 2;     // hi/lo patch

    // 2. create message
    cmd_size += Nve::Helper::NveCmdSize;
    embedded_size += Nve::Helper::AlignValue(sizeof(uvd_msg_t), Nve::Helper::EmbeddedAlignment);
    num_cmd_patch += 2;     // hi/lo patch

    size->cmd_size = cmd_size;
    size->cmd_patch_size = num_cmd_patch * sizeof(mmlib_cmd_patch_info);
    size->embedded_size = embedded_size;
    size->embedded_patch_size = num_embedded_patch * sizeof(mmlib_cmd_patch_info);

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoder::get_decode_cmd_size
*   @brief
*       Get decode cmd size for common parameters for all supported codecs
***************************************************************************************************************/
mmlib_status MMlibNveDecoder::get_decode_cmd_size(
    const mmlib_dec_cmd_param& param,
    mmlib_cmd_size* size
)
{
    uint32 cmd_size = 0;
    uint32 num_cmd_patch = 0;
    uint32 embedded_size = 0;
    uint32 num_embedded_patch = 0;

    // 1. SW context buffer
    cmd_size += Nve::Helper::NveCmdSize;
    num_cmd_patch += 2;     // hi/lo patch

    // 2. decode message
    cmd_size += Nve::Helper::NveCmdSize;
    embedded_size += Nve::Helper::AlignValue(sizeof(uvd_msg_t), Nve::Helper::EmbeddedAlignment);

    num_cmd_patch += 2;     // hi/lo patch
    num_embedded_patch += 2;    // dt_pitch

    // 3. bitstream buffer
    cmd_size += Nve::Helper::NveCmdSize;
    num_cmd_patch += 2;     // hi/lo patch

    // 4. decode target buffer
    cmd_size += Nve::Helper::NveCmdSize;
    embedded_size += Nve::Helper::AlignValue(sizeof(uvd_dt_buffer_t), Nve::Helper::EmbeddedAlignment);
    num_cmd_patch += 2;     // hi/lo patch

    // No feedback buffer: the firmware writes a frame's feedback record only into a query slot, at EndQuery.

    // For regular video codec other than MJPEG, we need additional dpb buffer command
    if (param.codec != MMLIB_DECODE_TYPE_MJPEG)
    {
        // 5. dpb buffer
        cmd_size += Nve::Helper::NveCmdSize;
        num_cmd_patch += 2;     // hi/lo patch

        if (param.dpb_config.dynamic_dpb_tier2)
        {
            // AOT DPB buffer for tier 2 is indirect message buffer allocated in embedded buffer per decode frame
            embedded_size += Nve::Helper::AlignValue(sizeof(dpb_tier2_t), Nve::Helper::EmbeddedAlignment);
        }

        // 6. HW context buffer
        cmd_size += Nve::Helper::NveCmdSize;
        num_cmd_patch += 2 * sizeof(mmlib_cmd_patch_info); // hi/lo patch

        // 7. Post processor buffer and Y/U/V histogram buffers. Whether a frame needs them (4:4:4 output, a histogram
        //    request, or post processing already started in this session) isn't known here, so always reserve them.
        cmd_size += Nve::Helper::NveCmdSize;
        num_cmd_patch += 2;     // hi/lo patch
        embedded_size += Nve::Helper::AlignValue(sizeof(postproc_buffer_t), Nve::Helper::EmbeddedAlignment);

        cmd_size += NveHistCount * Nve::Helper::NveCmdSize;
        num_cmd_patch += NveHistCount * 2;     // hi/lo patch per histogram buffer
    }

    // 8. engine kick off
    cmd_size += Nve::Helper::NveEngineEnableCmdSize;

    size->cmd_size = cmd_size;
    size->cmd_patch_size = num_cmd_patch * sizeof(mmlib_cmd_patch_info);
    size->embedded_size = embedded_size;
    size->embedded_patch_size = num_embedded_patch * sizeof(mmlib_cmd_patch_info);

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoder::get_surface_plane_info
*   @brief
*       Get plane info from surface info for decode target and DPB surface
***************************************************************************************************************/

mmlib_status MMlibNveDecoder::get_surface_plane_info(
    mmlib_surface_info* pSurface,
    mmlib_plane_info** ppLumaPlane,
    mmlib_plane_info** ppChromaPlane)
{
    for (uint8 i = 0; i < pSurface->num_planes; i++)
    {
        mmlib_plane_info* pPlane = &pSurface->plane[i];
        switch (pPlane->type)
        {
        case MMLIB_PLANE_TYPE_AYUV:
        case MMLIB_PLANE_TYPE_LUMA:
            *ppLumaPlane = pPlane;
            break;
        case MMLIB_PLANE_TYPE_CbCr:
            *ppChromaPlane = pPlane;
            break;
        default:
            break;
        }
    }
    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoder::collect_dec_cmd_buffers
*   @brief
*       collect all required buffers
***************************************************************************************************************/
mmlib_status MMlibNveDecoder::collect_dec_cmd_buffers(
    mmlib_dec_cmd_buffer& buffer
)
{
    // Reset per-frame optional buffers before scanning.
    for (uint32 c = 0; c < NveHistCount; c++)
    {
        m_histogram_buffer[c] = nullptr;
    }

    // collect all required buffers
    for (uint8 i = 0; i < buffer.num_buffers; i++)
    {
        switch (buffer.buffers[i].buffer_type)
        {
        case MMLIB_DEC_COMMAND_BUFFER:
            m_begin_cmd_ptr = reinterpret_cast<uint8*>(buffer.buffers[i].cpu_ptr);
            break;

        case MMLIB_DEC_EMBEDDED_BUFFER:
            m_embedded_buffer = &buffer.buffers[i];
            m_begin_embedded_ptr = reinterpret_cast<uint8*>(buffer.buffers[i].cpu_ptr);
            break;

        case MMLIB_DEC_SESSION_BUFFER:
            m_session_buffer = &buffer.buffers[i];
            m_session_offset = 0;
            break;

        case MMLIB_DEC_BITSTREAM_BUFFER:
            m_bitstream_buffer = &buffer.buffers[i];
            m_bitstream_offset = buffer.buffers[i].offset;
            break;

        case MMLIB_DEC_HISTOGRAM_BUFFER:
            m_histogram_buffer[NveHistY] = &buffer.buffers[i];
            break;

        case MMLIB_DEC_HISTOGRAM_U_BUFFER:
            m_histogram_buffer[NveHistU] = &buffer.buffers[i];
            break;

        case MMLIB_DEC_HISTOGRAM_V_BUFFER:
            m_histogram_buffer[NveHistV] = &buffer.buffers[i];
            break;

        default:
            break;
        }
    }

    if (!m_begin_cmd_ptr || !m_embedded_buffer || !m_session_buffer)
    {
        return MMLIB_STATUS_FAIL;
    }

    m_cmd_ptr = m_begin_cmd_ptr;
    m_embedded_ptr = m_begin_embedded_ptr;

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoder::build_create_cmd
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecoder::build_create_cmd(
    mmlib_dec_cmd_buffer& buffer
)
{
    mmlib_status result;

    // collect all required buffers
    result = collect_dec_cmd_buffers(buffer);
    if (MMLIB_STATUS_OK != result)
    {
        return result;
    }

    // NVE IB command buffer
    uint32* pCmdSpace = reinterpret_cast<uint32*>(m_cmd_ptr);

    pCmdSpace = write_sw_context_buf_cmd(pCmdSpace);
    pCmdSpace = write_create_msg_buf_cmd(pCmdSpace);

    m_cmd_ptr = reinterpret_cast<uint8*>(pCmdSpace);

    return result;
}

/**************************************************************************************************************
*   MMlibNveDecoder::build_decode_cmd
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecoder::build_decode_cmd(
    const mmlib_dec_cmd_param& param,
    mmlib_dec_cmd_buffer& buffer
)
{
    mmlib_status result;

    // collect all required buffers
    result = collect_dec_cmd_buffers(buffer);
    if (MMLIB_STATUS_OK != result)
    {
        return result;
    }

    // collect decode target info
    m_pLumaPlane = nullptr;
    m_pChromaPlane = nullptr;
    result = get_surface_plane_info(&buffer.decode_surface, &m_pLumaPlane, &m_pChromaPlane);
    if (MMLIB_STATUS_OK != result)
    {
        return result;
    }

    // The 1st plane is mandatory for decode target, while 2nd plane is optional for some packed formats.
    if (m_pLumaPlane == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    // The post-processor writes 4:4:4 video as packed 4-byte pixels, which overruns any other target format.
    if ((param.codec != MMLIB_DECODE_TYPE_MJPEG) && is_video_subsample_444(param) &&
        (buffer.decode_surface.format != MMLIB_PIXEL_FORMAT_AYUV) &&
        (buffer.decode_surface.format != MMLIB_PIXEL_FORMAT_Y410))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    // 4:2:2 chroma overruns the half-height chroma plane of a 4:2:0 target, and samples above 8 bits overrun NV12.
    const mmlib_pixel_format target_format = buffer.decode_surface.format;
    const bool is_420_target = (target_format == MMLIB_PIXEL_FORMAT_NV12) ||
                               (target_format == MMLIB_PIXEL_FORMAT_P010) ||
                               (target_format == MMLIB_PIXEL_FORMAT_P016);
    if ((is_420_target && is_video_subsample_422(param)) ||
        ((target_format == MMLIB_PIXEL_FORMAT_NV12) && is_video_high_bit_depth(param)))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    // The VP9 decode message always sets chroma_format = 1, so only 4:2:0 VP9 can be decoded.
    if ((param.codec == MMLIB_DECODE_TYPE_VP9) &&
        ((param.video_codec_info.vp9.color_config_flags.subsampling_x != 1) ||
         (param.video_codec_info.vp9.color_config_flags.subsampling_y != 1)))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    m_pDpbPlane = nullptr;
    // DPB buffer is only needed for regular video codec but not for MJPEG.
    if (param.codec != MMLIB_DECODE_TYPE_MJPEG)
    {
        m_dpbSizeWorstCase = m_pEngine->get_dpb_size(param.decode_extent.width, param.decode_extent.height, m_param.sub_sample);

        if (param.dpb_config.dynamic_dpb_tier1)
        {
            mmlib_plane_info* pChromaPlane = nullptr;
            get_surface_plane_info(&buffer.cur_surface, &m_pDpbPlane, &pChromaPlane);
            if (m_pDpbPlane == nullptr)
            {
                return MMLIB_STATUS_FAIL;
            }

            m_dpbSize = buffer.dpb_size;
        }
        else if (param.dpb_config.dynamic_dpb_tier2)
        {
            m_dpbSize = sizeof(dpb_tier2_t);
        }
        else
        {
            // Default to worst case DPB size for all codecs
            m_dpbSize = m_dpbSizeWorstCase;
        }
    }

    //
    // Resolution change is handled by the upper layer to recreate video decode session.
    // We don't need to worry about the recreation of decode session at mmlib level for resoution change.
    //

    // NVE IB command buffer
    uint32* pCmdSpace = reinterpret_cast<uint32*>(m_cmd_ptr);

    pCmdSpace = write_sw_context_buf_cmd(pCmdSpace);
    pCmdSpace = write_decode_msg_buf_cmd(param, buffer, pCmdSpace);
    pCmdSpace = write_bitstream_buf_cmd(param, pCmdSpace);
    pCmdSpace = write_decode_target_buf_cmd(param, buffer, pCmdSpace);

    if (param.codec != MMLIB_DECODE_TYPE_MJPEG)
    {
        // DPB buffer is for regular video codec but not for MJPEG.
        uint32* pCmdSpaceAfterDPB = write_dpb_buf_cmd(param, buffer, pCmdSpace);
        if(pCmdSpaceAfterDPB == pCmdSpace)
        {
            // Fail decode command if DPB command is not written.
            return MMLIB_STATUS_FAIL;
        }
        pCmdSpace = pCmdSpaceAfterDPB;
        pCmdSpace = write_hw_context_buf_cmd(param, pCmdSpace);
    }

    pCmdSpace = write_aux_buf_cmd(param, pCmdSpace);
    pCmdSpace = write_postproc_buf_cmd(param, pCmdSpace);

    // Kick off engine
    pCmdSpace = WriteNvePacket(pCmdSpace, static_cast<uint32>(mmUVD_ENGINE_CNTL), mmUVD_ENGINE_CNTL_ENABLE);

    // The IB continues after the space reserved by get_decode_cmd_size, which includes commands this frame may not
    // need. Zero the unused rest, so it holds no stale commands of an earlier IB; the firmware skips zero dwords.
    mmlib_cmd_size reserved = {};
    if (get_decode_cmd_size(param, &reserved) == MMLIB_STATUS_OK)
    {
        uint8* pWritten     = reinterpret_cast<uint8*>(pCmdSpace);
        uint8* pReservedEnd = m_begin_cmd_ptr + reserved.cmd_size;
        if (pWritten < pReservedEnd)
        {
            memset(pWritten, 0, pReservedEnd - pWritten);
        }
    }

    m_cmd_ptr = reinterpret_cast<uint8*>(pCmdSpace);

    return result;
}

/**************************************************************************************************************
*   MMlibNveDecoder::SetDecodeTargetResource
*   @brief
*       Set message for decode target resource
***************************************************************************************************************/
void MMlibNveDecoder::SetDecodeTargetResource(
    const mmlib_dec_cmd_param& param,
    mmlib_dec_cmd_buffer& buffer,
    void* pMessage
)
{
    uvd_msg_t* pMsgBuf = reinterpret_cast<uvd_msg_t*>(pMessage);

    // setup tiling mode for NV12/P010
    pMsgBuf->decode.dt_field_mode = Nve::Helper::FIELD_MODE_INTERLEAVE;
    pMsgBuf->decode.dt_array_mode = Nve::Helper::ARRAY_MODE_LINEAR;
    pMsgBuf->decode.dt_tiling_mode = Nve::Helper::TILE_LINEAR;

    // For regular video codec other than MJPEG, pitch is in pixels, while for MJPEG decode, pitch is in bytes.
    // So we need to set dt_pitch accordingly.
    if (param.codec != MMLIB_DECODE_TYPE_MJPEG)
    {
        pMsgBuf->decode.dt_pitch = m_pLumaPlane->pitch;
    }
    else
    {
        // Since dt_pitch is in bytes and m_pLumaPlane->pitch is in pixels, multiply by bytes per pixel for packed formats (YUY2, Y210, AYUV)
        if (buffer.decode_surface.format == MMLIB_PIXEL_FORMAT_YUY2)
        {
            pMsgBuf->decode.dt_pitch = m_pLumaPlane->pitch * 2; // 2 bytes per pixel
        }
        else if (buffer.decode_surface.format == MMLIB_PIXEL_FORMAT_Y210 || buffer.decode_surface.format == MMLIB_PIXEL_FORMAT_AYUV)
        {
            pMsgBuf->decode.dt_pitch = m_pLumaPlane->pitch * 4; // 4 bytes per pixel
        }
        else
        {
            pMsgBuf->decode.dt_pitch = m_pLumaPlane->pitch;
        }
    }

    // AV1: p010_mode/msb_mode describe the decode target container, not the stream bit depth.
    // An AV1 stream may switch between 8-bit and 10-bit sequences while decoding into the same
    // 4:2:0 target, so derive them from NV12/P010/P016 targets (overrides build_decode_message).
    // Other targets (e.g. 4:4:4 Y410) keep the flags build_decode_message set from the bit depth.
    if ((param.codec == MMLIB_DECODE_TYPE_AV1) &&
        ((buffer.decode_surface.format == MMLIB_PIXEL_FORMAT_NV12) ||
         (buffer.decode_surface.format == MMLIB_PIXEL_FORMAT_P010) ||
         (buffer.decode_surface.format == MMLIB_PIXEL_FORMAT_P016)))
    {
        const bool is16BitTarget = (buffer.decode_surface.format == MMLIB_PIXEL_FORMAT_P010) ||
                                   (buffer.decode_surface.format == MMLIB_PIXEL_FORMAT_P016);
        pMsgBuf->decode.av1.p010_mode = is16BitTarget ? 1 : 0;
        pMsgBuf->decode.av1.msb_mode  = is16BitTarget ? 1 : 0;
    }
}

/**************************************************************************************************************
*   MMlibNveDecoder::write_sw_context_buf_cmd
*   @brief
*       Writes out the software context buffer package for unlimited session feature
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_sw_context_buf_cmd(
    uint32* pCmdSpace)
{
    // Get gpu address of session buffer
    mmlib_address session_buffer_address = m_session_buffer->gpu_address;
    session_buffer_address.addr += m_session_offset;

    // Write IB command
    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        session_buffer_address.u.addr_lo,
        session_buffer_address.u.addr_hi,
        CMD_SESSION_CONTEXT_BUFFER);

    m_session_offset += SESSION_CONTEXT_BUFFER_SIZE;

    return pCmdSpace;
}

/**************************************************************************************************************
*   MMlibNveDecoder::write_create_msg_buf_cmd
*   @brief
*       Writes out the create message buffer package
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_create_msg_buf_cmd(
    uint32* pCmdSpace)
{
    // Get gpu address of message buffer
    mmlib_address msg_buffer_address = m_embedded_buffer->gpu_address;
    msg_buffer_address.addr += (uint32)(m_embedded_ptr - m_begin_embedded_ptr);

    // Write IB command
    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        msg_buffer_address.u.addr_lo,
        msg_buffer_address.u.addr_hi,
        CMD_MSG_BUFFER);

    uvd_msg_t* pMsgBuf = reinterpret_cast<uvd_msg_t*>(m_embedded_ptr);
    m_embedded_ptr += sizeof(uvd_msg_t);

    // Setup the message buffer
    memset(pMsgBuf, 0, sizeof(uvd_msg_t));
    pMsgBuf->size = sizeof(uvd_msg_t);
    pMsgBuf->msg_type = MSG_CREATE;
    pMsgBuf->stream_handle = m_session_id;

    pMsgBuf->create.stream_type = convert_to_fw_codec(m_param.codec);
    pMsgBuf->create.width_in_samples = m_param.max_extent.width;
    pMsgBuf->create.height_in_samples = m_param.max_extent.height;

    // DPB is not needed for NVE Create message
    pMsgBuf->create.dpb_size = 0;
    pMsgBuf->create.dpb_model = 0;

    return pCmdSpace;
}

/**************************************************************************************************************
*   MMlibNveDecoder::write_decode_msg_buf_cmd
*   @brief
*       Writes out the decode message buffer package
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_decode_msg_buf_cmd(
    const mmlib_dec_cmd_param& param,
    mmlib_dec_cmd_buffer& buffer,
    uint32* pCmdSpace)
{
    // Get gpu address of message buffer
    mmlib_address msg_buffer_address = m_embedded_buffer->gpu_address;
    msg_buffer_address.addr += (uint32)(m_embedded_ptr - m_begin_embedded_ptr);

    // Write IB command
    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        msg_buffer_address.u.addr_lo,
        msg_buffer_address.u.addr_hi,
        CMD_MSG_BUFFER);

    uvd_msg_t* pMsgBuf = reinterpret_cast<uvd_msg_t*>(m_embedded_ptr);
    m_embedded_ptr += sizeof(uvd_msg_t);

    // Setup the message buffer
    memset(pMsgBuf, 0, sizeof(uvd_msg_t));

    pMsgBuf->size = sizeof(uvd_msg_t);
    pMsgBuf->msg_type = MSG_DECODE;
    pMsgBuf->stream_handle = m_session_id;
    pMsgBuf->status_report_feedback_number = param.status_report_num;

    pMsgBuf->decode.stream_type = convert_to_fw_codec(param.codec);
    pMsgBuf->decode.width_in_samples = param.decode_extent.width;
    pMsgBuf->decode.height_in_samples = param.decode_extent.height;
    pMsgBuf->decode.db_pitch = Nve::Helper::AlignValue(param.decode_extent.width, 32);

    pMsgBuf->decode.dpb_buffer = 0;
    pMsgBuf->decode.dpb_size = m_dpbSize;

    if (param.codec != MMLIB_DECODE_TYPE_MJPEG)
    {
        pMsgBuf->decode.dpb_reserved = m_pEngine->get_hw_context_size(m_param);
    }

    if (param.dpb_config.dynamic_dpb_tier1)
    {
        pMsgBuf->decode.dpb_model = DPB_MODEL_TIER1;
    }
    else if(param.dpb_config.dynamic_dpb_tier2)
    {
        pMsgBuf->decode.dpb_model = DPB_MODEL_TIER2;
    }
    else
    {
        pMsgBuf->decode.dpb_model = DPB_MODEL_WORST_CASE;
    }

    pMsgBuf->decode.dpb_max_frames = m_param.max_num_ref;

    pMsgBuf->decode.bsd_buffer = 0;
    pMsgBuf->decode.bsd_size = param.bsd_size;
    pMsgBuf->decode.dt_buffer = 0;

    build_decode_message(param, pMsgBuf);

    // Set up target resource information in message buffer
    SetDecodeTargetResource(param, buffer, pMsgBuf);

    return pCmdSpace;
}

/**************************************************************************************************************
*   MMlibNveDecoder::write_bitstream_buf_cmd
*   @brief
*       Writes out the bitstream buffer package
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_bitstream_buf_cmd(
    const mmlib_dec_cmd_param& param,
    uint32* pCmdSpace)
{
    // Get gpu address of bitstream buffer
    mmlib_address bitstream_buffer_address = m_bitstream_buffer->gpu_address;
    bitstream_buffer_address.addr += m_bitstream_offset;

    // Write IB command
    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        bitstream_buffer_address.u.addr_lo,
        bitstream_buffer_address.u.addr_hi,
        CMD_BITSTREAM_BUFFER);

    return pCmdSpace;
}

/**************************************************************************************************************
*   MMlibNveDecoder::write_decode_target_buf_cmd
*   @brief
*       Writes out the target buffer package
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_decode_target_buf_cmd(
    const mmlib_dec_cmd_param& param,
    mmlib_dec_cmd_buffer& buffer,
    uint32* pCmdSpace)
{
    // Build the decode target descriptor in the embedded buffer
    mmlib_address dt_buffer_address = m_embedded_buffer->gpu_address;
    uint64 aligned_ptr = Nve::Helper::AlignValue64(reinterpret_cast<uint64>(m_embedded_ptr), Nve::Helper::EmbeddedAlignment);
    m_embedded_ptr = reinterpret_cast<uint8*>(aligned_ptr);
    dt_buffer_address.addr += (uint32)(m_embedded_ptr - m_begin_embedded_ptr);

    uvd_dt_buffer_t* pDtBuf = reinterpret_cast<uvd_dt_buffer_t*>(m_embedded_ptr);
    m_embedded_ptr += sizeof(uvd_dt_buffer_t);
    memset(pDtBuf, 0, sizeof(uvd_dt_buffer_t));
    pDtBuf->size = sizeof(uvd_dt_buffer_t);
    pDtBuf->dt_luma_addr_lo = m_pLumaPlane->plane_address.address.u.addr_lo;
    pDtBuf->dt_luma_addr_hi = m_pLumaPlane->plane_address.address.u.addr_hi;

    // Single-plane targets (AYUV, Y410, Y8) leave the chroma address 0.
    mmlib_address chromaAddress = {};
    if (m_pChromaPlane)
    {
        chromaAddress = m_pChromaPlane->plane_address.address;
    }
    else if (is_video_subsample_422(param))
    {
        // For 422 semi-planar (P208/P210): luma and chroma planes are equal size (pitch x aligned_height).
        // The client may describe large surfaces as a single plane, leaving m_pChromaPlane=null.
        // In that case m_pLumaPlane->size = full surface (luma+chroma), so chroma starts half way into it.
        chromaAddress.addr = m_pLumaPlane->plane_address.address.addr + m_pLumaPlane->size / 2;
    }
    pDtBuf->dt_chroma_addr_lo = chromaAddress.u.addr_lo;
    pDtBuf->dt_chroma_addr_hi = chromaAddress.u.addr_hi;

    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        dt_buffer_address.u.addr_lo,
        dt_buffer_address.u.addr_hi,
        CMD_DECODING_TARGET_BUFFER);

    return pCmdSpace;
}

/**************************************************************************************************************
*   MMlibNveDecoder::write_dpb_buf_cmd
*   @brief
*       Writes out the DPB buffer package
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_dpb_buf_cmd(
    const mmlib_dec_cmd_param& param,
    mmlib_dec_cmd_buffer& buffer,
    uint32* pCmdSpace)
{
    if (param.codec == MMLIB_DECODE_TYPE_MJPEG)
    {
        // For MJPEG, DPB buffer is not needed. Just return.
        return pCmdSpace;
    }

    mmlib_address dpb_buffer_address = {};

    if (param.dpb_config.dynamic_dpb_tier1)
    {
        // Get gpu address of dpb buffer
        dpb_buffer_address = m_pDpbPlane->plane_address.address;
    }
    else if (param.dpb_config.dynamic_dpb_tier2)
    {
        // Setup AOT message

        // Get gpu address of AOT message buffer
        dpb_buffer_address = m_embedded_buffer->gpu_address;
        uint64 aligned_ptr = Nve::Helper::AlignValue64(reinterpret_cast<uint64>(m_embedded_ptr), Nve::Helper::EmbeddedAlignment);
        m_embedded_ptr = reinterpret_cast<uint8*>(aligned_ptr);
        dpb_buffer_address.addr += (uint32)(m_embedded_ptr - m_begin_embedded_ptr);

        dpb_tier2_t* msg_aot = reinterpret_cast<dpb_tier2_t*>(m_embedded_ptr);
        m_embedded_ptr += sizeof(dpb_tier2_t);
        memset(msg_aot, 0, sizeof(dpb_tier2_t));
        if (MMLIB_STATUS_OK != build_aot_message(param, buffer, msg_aot))
        {
            // Fail decode command if AOT message is not properly built.
            return pCmdSpace;
        }
    }
    else
    {
        // Only tier1 and tier2 are supported.
        return pCmdSpace;
    }

    // Write IB command
    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        dpb_buffer_address.u.addr_lo,
        dpb_buffer_address.u.addr_hi,
        CMD_DPB_BUFFER);

    return pCmdSpace;
}

/**************************************************************************************************************
*   MMlibNveDecoder::write_hw_context_buf_cmd
*   @brief
*       Writes out the HW context buffer package
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_hw_context_buf_cmd(
    const mmlib_dec_cmd_param& param,
    uint32* pCmdSpace)
{
    uint32 hw_context_size = m_pEngine->get_hw_context_size(m_param);

    // Get gpu address of hw context buffer
    mmlib_address hw_context_buffer_address = m_session_buffer->gpu_address;
    m_session_offset = Nve::Helper::AlignValue(m_session_offset, Nve::Helper::SessionAlignment);
    hw_context_buffer_address.addr += m_session_offset;

    // Write IB command
    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        hw_context_buffer_address.u.addr_lo,
        hw_context_buffer_address.u.addr_hi,
        CMD_CONTEXT_BUFFER);

    m_session_offset += hw_context_size;

    return pCmdSpace;
}


/**************************************************************************************************************
*   MMlibNveDecoder::write_aux_buf_cmd
*   @brief
*       Writes out the Aux buffer package
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_aux_buf_cmd(
    const mmlib_dec_cmd_param& param,
    uint32* pCmdSpace)
{
    // noop in base class
    return pCmdSpace;
}

/**************************************************************************************************************
*   MMlibNveDecoder::write_postproc_buf_cmd
*   @brief
*       Writes out the post processor buffer package, and a histogram buffer package for each component (Y, U, V)
*       the frame requests. The post processor is used for 4:4:4 format conversion and for the histogram.
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_postproc_buf_cmd(
    const mmlib_dec_cmd_param& param,
    uint32* pCmdSpace)
{
    // Only video codecs use the post processor. get_decode_cmd_size reserves no command or embedded buffer space for
    // it on MJPEG, and the JPEG engine already writes 4:4:4 as packed AYUV itself, so emitting the post processor
    // packet for MJPEG 4:4:4 would overrun the reserved space and the frame would never be decoded.
    const bool is_video          = (param.codec != MMLIB_DECODE_TYPE_MJPEG);
    const bool format_conversion = is_video && is_video_subsample_444(param);
    const bool histogram_y       = is_video && (m_histogram_buffer[NveHistY] != nullptr);
    const bool histogram_u       = is_video && (m_histogram_buffer[NveHistU] != nullptr);
    const bool histogram_v       = is_video && (m_histogram_buffer[NveHistV] != nullptr);
    const bool histogram         = histogram_y || histogram_u || histogram_v;
    const bool keep_postproc     = is_video && m_postproc_started;

    if (!format_conversion && !histogram && !keep_postproc)
    {
        return pCmdSpace;
    }

    // Get gpu address of postproc buffer
    mmlib_address postproc_buffer_address = m_embedded_buffer->gpu_address;
    uint64 aligned_ptr = Nve::Helper::AlignValue64(reinterpret_cast<uint64>(m_embedded_ptr), Nve::Helper::EmbeddedAlignment);
    m_embedded_ptr = reinterpret_cast<uint8*>(aligned_ptr);
    postproc_buffer_address.addr += (uint32)(m_embedded_ptr - m_begin_embedded_ptr);

    postproc_buffer_t* postproc = reinterpret_cast<postproc_buffer_t*>(m_embedded_ptr);

    // Fill up from param
    memset(postproc, 0, sizeof(postproc_buffer_t));
    if (format_conversion)
    {
        postproc->enableFormatConversion = 1;
        postproc->formatConversion.outputPlaneMode = 2;                         // 0 = planar, 1 = Semi-Planar, 2 = interleaved
        postproc->formatConversion.outputPitch = m_pLumaPlane->pitch * 4;        // Target pitch in bytes - 4 bytes packed AYUV or Y410
    }
    // Each enabled component requires its CMD_POSTPROC_HIST_Y/U/V_BUFFER in the same IB, written below
    postproc->enableHistogramY = histogram_y ? 1 : 0;
    postproc->enableHistogramU = histogram_u ? 1 : 0;
    postproc->enableHistogramV = histogram_v ? 1 : 0;

    // Write IB command
    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        postproc_buffer_address.u.addr_lo,
        postproc_buffer_address.u.addr_hi,
        CMD_POSTPROC_BUFFER);

    m_embedded_ptr += sizeof(postproc_buffer_t);

    if (histogram)
    {
        pCmdSpace = write_postproc_hist_buf_cmd(pCmdSpace);
    }

    m_postproc_started = true;

    return pCmdSpace;
}

/**************************************************************************************************************
*   MMlibNveDecoder::write_postproc_hist_buf_cmd
*   @brief
*       Writes out a histogram output buffer package for each component the frame requests. For each one the
*       firmware writes POSTPROC_HIST_NUM_BINS 32-bit counters (POSTPROC_HIST_BUFFER_SIZE bytes) at its address.
***************************************************************************************************************/
uint32* MMlibNveDecoder::write_postproc_hist_buf_cmd(
    uint32* pCmdSpace)
{
    static const uint32 hist_cmd[NveHistCount] =
    {
        CMD_POSTPROC_HIST_Y_BUFFER,
        CMD_POSTPROC_HIST_U_BUFFER,
        CMD_POSTPROC_HIST_V_BUFFER,
    };

    for (uint32 c = 0; c < NveHistCount; c++)
    {
        if (m_histogram_buffer[c] == nullptr)
        {
            continue;
        }

        mmlib_address histogram_address = m_histogram_buffer[c]->gpu_address;
        histogram_address.addr += m_histogram_buffer[c]->offset;

        pCmdSpace = WriteNveCommand(
            pCmdSpace,
            histogram_address.u.addr_lo,
            histogram_address.u.addr_hi,
            hist_cmd[c]);
    }

    return pCmdSpace;
}

/**************************************************************************************************************
*   MMlibNveDecoder::build_aot_message
*   @brief
*       Builds the AOT (Array of Texture) message for the decoder
***************************************************************************************************************/
mmlib_status MMlibNveDecoder::build_aot_message(
    mmlib_dec_cmd_buffer& buffer,
    void* pMessage,
    uint32 curr_id,
    const uint32* ref_id_list,
    uint8 num_ref)
{
    dpb_tier2_t* pAot = reinterpret_cast<dpb_tier2_t*>(pMessage);
    if (!pAot ||
        (buffer.num_refs > MAX_DPB_ENTRIES) ||
        (buffer.num_refs &&
         (!buffer.ref_id || !buffer.ref_surfaces)) ||
        (buffer.cur_surface.num_planes > MAX_NUM_SURFACE_PLANES))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }
    *pAot = {};
    mmlib_plane_info* pLumaPlane = nullptr;
    mmlib_plane_info* pChromaPlane = nullptr;

    get_surface_plane_info(&buffer.cur_surface, &pLumaPlane, &pChromaPlane);
    if (pLumaPlane == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    pAot->dpbLumaPitch = pLumaPlane->pitch;
    pAot->dpbLumaAlignedHeight = pLumaPlane->height;
    pAot->dpbLumaAlignedSize = pLumaPlane->size;

    if (pChromaPlane != nullptr)
    {
        pAot->dpbChromaPitch = pChromaPlane->pitch;
        pAot->dpbChromaAlignedHeight = pChromaPlane->height;
        pAot->dpbChromaAlignedSize = pChromaPlane->size;
    }

    pAot->dpbCurrLo = pLumaPlane->plane_address.address.u.addr_lo;
    pAot->dpbCurrHi = pLumaPlane->plane_address.address.u.addr_hi;

    for (uint32 i = 0; i < buffer.num_refs; i++)
    {
        if (buffer.ref_id[i] == 0xFF)
        {
            continue; // Skip Invalid Entry
        }

        if (buffer.ref_surfaces[i].num_planes > MAX_NUM_SURFACE_PLANES)
        {
            return MMLIB_STATUS_INVALID_PARAM;
        }
        // Clear before lookup in case it's missing
        pLumaPlane = nullptr;
        pChromaPlane = nullptr; // Unused but just in case...
        get_surface_plane_info(&buffer.ref_surfaces[i], &pLumaPlane, &pChromaPlane);
        if (pLumaPlane == nullptr)
        {
            return MMLIB_STATUS_FAIL;
        }

        pAot->dpbAddrLo[i] = pLumaPlane->plane_address.address.u.addr_lo;
        pAot->dpbAddrHi[i] = pLumaPlane->plane_address.address.u.addr_hi;
    }

    pAot->dpbArraySize = buffer.num_refs;

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoder::convert_to_fw_codec
*   @brief
*       Convert mmlib codec type firmware codec type
***************************************************************************************************************/
uint32 MMlibNveDecoder::convert_to_fw_codec(mmlib_decode_type codec)
{
    uint32 fw_codec = 0;
    switch (codec)
    {
    case mmlib_decode_type::MMLIB_DECODE_TYPE_H264:
        fw_codec = UVD_CODEC_H264;
        break;
    case mmlib_decode_type::MMLIB_DECODE_TYPE_HEVC:
        fw_codec = UVD_CODEC_H265;
        break;
    case mmlib_decode_type::MMLIB_DECODE_TYPE_VP9:
        fw_codec = UVD_CODEC_VP9;
        break;
    case mmlib_decode_type::MMLIB_DECODE_TYPE_AV1:
        fw_codec = UVD_CODEC_AV1;
        break;
    case mmlib_decode_type::MMLIB_DECODE_TYPE_MJPEG:
        fw_codec = UVD_CODEC_MJPEG;
        break;
    default:
        break;
    }
    return fw_codec;
}

/**************************************************************************************************************
*   MMlibNveDecoder::is_video_subsample_444
*   @brief
*       Check if the video is subsampled 4:4:4
***************************************************************************************************************/
bool MMlibNveDecoder::is_video_subsample_444(const mmlib_dec_cmd_param& param)
{
    bool is_subsample_444 = false;

    switch (param.codec)
    {
    case mmlib_decode_type::MMLIB_DECODE_TYPE_H264:
    {
        const mmlib_dec_h264* h264 = &param.video_codec_info.h264;
        is_subsample_444 = (h264->pic_flags.chroma_format_idc == 3);
        break;
    }
    case mmlib_decode_type::MMLIB_DECODE_TYPE_HEVC:
    {
        const mmlib_dec_h265* h265 = &param.video_codec_info.h265;
        is_subsample_444 = (h265->chroma_format_idc == 3);
        break;
    }

    case mmlib_decode_type::MMLIB_DECODE_TYPE_AV1:
    {
        const mmlib_dec_av1* av1 = &param.video_codec_info.av1;
        is_subsample_444 = (av1->color_config_flags.subsampling_x == 0 && av1->color_config_flags.subsampling_y == 0);
        break;
    }

    case mmlib_decode_type::MMLIB_DECODE_TYPE_MJPEG:
    {
        const mmlib_dec_mjpeg* mjpeg = &param.video_codec_info.mjpeg;
        is_subsample_444 = (mjpeg->chroma_subsample == MMLIB_YUV_444);
        break;
    }

    default:
        break;
    }

    return is_subsample_444;
}

/**************************************************************************************************************
*   MMlibNveDecoder::is_video_subsample_422
*   @brief
*       Check if the video is subsampled 4:2:2
***************************************************************************************************************/
bool MMlibNveDecoder::is_video_subsample_422(const mmlib_dec_cmd_param& param)
{
    bool is_subsample_422 = false;

    switch (param.codec)
    {
    case mmlib_decode_type::MMLIB_DECODE_TYPE_H264:
    {
        const mmlib_dec_h264* h264 = &param.video_codec_info.h264;
        is_subsample_422 = (h264->pic_flags.chroma_format_idc == 2);
        break;
    }
    case mmlib_decode_type::MMLIB_DECODE_TYPE_HEVC:
    {
        const mmlib_dec_h265* h265 = &param.video_codec_info.h265;
        is_subsample_422 = (h265->chroma_format_idc == 2);
        break;
    }
    case mmlib_decode_type::MMLIB_DECODE_TYPE_AV1:
    {
        const mmlib_dec_av1* av1 = &param.video_codec_info.av1;
        is_subsample_422 = (av1->color_config_flags.mono_chrome == 0) &&
                           (av1->color_config_flags.subsampling_x == 1) &&
                           (av1->color_config_flags.subsampling_y == 0);
        break;
    }
    default:
        break;
    }

    return is_subsample_422;
}

/**************************************************************************************************************
*   MMlibNveDecoder::is_video_high_bit_depth
*   @brief
*       Check if the video has more than 8 bits per sample
***************************************************************************************************************/
bool MMlibNveDecoder::is_video_high_bit_depth(const mmlib_dec_cmd_param& param)
{
    bool is_high_bit_depth = false;

    switch (param.codec)
    {
    case mmlib_decode_type::MMLIB_DECODE_TYPE_H264:
    {
        const mmlib_dec_h264* h264 = &param.video_codec_info.h264;
        is_high_bit_depth = (h264->bit_depth_luma_minus8 != 0) || (h264->bit_depth_chroma_minus8 != 0);
        break;
    }
    case mmlib_decode_type::MMLIB_DECODE_TYPE_HEVC:
    {
        const mmlib_dec_h265* h265 = &param.video_codec_info.h265;
        is_high_bit_depth = (h265->bit_depth_luma_minus8 != 0) || (h265->bit_depth_chroma_minus8 != 0);
        break;
    }
    case mmlib_decode_type::MMLIB_DECODE_TYPE_VP9:
    {
        const mmlib_dec_vp9* vp9 = &param.video_codec_info.vp9;
        is_high_bit_depth = (vp9->bit_depth_luma_minus8 != 0) || (vp9->bit_depth_chroma_minus8 != 0);
        break;
    }
    case mmlib_decode_type::MMLIB_DECODE_TYPE_AV1:
    {
        const mmlib_dec_av1* av1 = &param.video_codec_info.av1;
        is_high_bit_depth = (av1->bit_depth > 8);
        break;
    }
    default:
        break;
    }

    return is_high_bit_depth;
}

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveDecoderH264::MMlibNveDecoderH264(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param)
    : MMlibNveDecoder(pEngine, param)
{
}

/**************************************************************************************************************
*   MMlibNveDecoderH264::get_decode_cmd_size
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecoderH264::get_decode_cmd_size(
    const mmlib_dec_cmd_param& param,
    mmlib_cmd_size* size
)
{
    // Get decode cmd size for common parameters for all supported codecs
    MMlibNveDecoder::get_decode_cmd_size(param, size);

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoderH264::build_decode_message
*   @brief
*       Build decode message buffer for AVC
***************************************************************************************************************/
mmlib_status MMlibNveDecoderH264::build_decode_message(
    const mmlib_dec_cmd_param& param,
    void* pMessage
)
{
    uvd_msg_t* pMsgBuf = reinterpret_cast<uvd_msg_t*>(pMessage);

    const mmlib_dec_h264* h264 = &param.video_codec_info.h264;
    pMsgBuf->decode.avc.profile = h264->profile_idc;
    pMsgBuf->decode.avc.level = h264->level_idc;

    uint32 mb_adaptive_frame_field_flag = (h264->pic_flags.field_pic_flag) ? 0 : h264->pic_flags.mbaff_frame_flag;
    pMsgBuf->decode.avc.sps_info_flags = (h264->sps_flags.direct_8x8_inference_flag << SPS_INFO_H264_DIRECT_8X8_INFERENCE_FLAG_SHIFT) |
        (mb_adaptive_frame_field_flag << SPS_INFO_H264_MB_ADAPTIVE_FRAME_FIELD_FLAG_SHIFT) |
        (h264->sps_flags.frame_mbs_only_flag << SPS_INFO_H264_FRAME_MBS_ONLY_FLAG_SHIFT) |
        (h264->sps_flags.delta_pic_order_always_zero_flag << SPS_INFO_H264_DELTA_PIC_ORDER_ALWAYS_ZERO_FLAG_SHIFT) |
        (0 << SPS_INFO_H264_RESIDUAL_COLOUR_TRANSFORM_FLAG_SHIFT) | // deprecated, forcing it to 0
        (h264->sps_flags.gaps_in_frame_num_value_allowed_flag << SPS_INFO_H264_GAPS_IN_FRAME_NUM_VALUE_ALLOWED_FLAG_SHIFT) |
        (h264->ext_flags.seek_flag << SPS_INFO_H264_FIRST_PICTURE_AFTER_SEEK_FLAG_SHIFT);

    pMsgBuf->decode.avc.pps_info_flags = (h264->pps_flags.transform_8x8_mode_flag << PPS_INFO_H264_TRANSFORM_8X8_MODE_FLAG_SHIFT) |
        (h264->pps_flags.redundant_pic_cnt_present_flag << PPS_INFO_H264_REDUNDANT_PIC_CNT_PRESENT_FLAG_SHIFT) |
        (h264->pps_flags.constrained_intra_pred_flag << PPS_INFO_H264_CONSTRAINED_INTRA_PRED_FLAG_SHIFT) |
        (h264->pps_flags.deblocking_filter_control_present_flag << PPS_INFO_H264_DEBLOCKING_FILTER_CONTROL_PRESENT_FLAG_SHIFT) |
        (h264->pps_flags.weighted_bipred_idc << PPS_INFO_H264_WEIGHTED_BIPRED_IDC_SHIFT) |
        (h264->pps_flags.weighted_pred_flag << PPS_INFO_H264_WEIGHTED_PRED_FLAG_SHIFT) |
        (h264->pps_flags.bottom_field_pic_order_in_frame_present_flag << PPS_INFO_H264_PIC_ORDER_PRESENT_FLAG_SHIFT) |
        (h264->pps_flags.entropy_coding_mode_flag << PPS_INFO_H264_ENTROPY_CODING_MODE_FLAG_SHIFT);

    pMsgBuf->decode.avc.chroma_format = h264->pic_flags.chroma_format_idc;
    pMsgBuf->decode.avc.bit_depth_luma_minus8 = h264->bit_depth_luma_minus8;
    pMsgBuf->decode.avc.bit_depth_chroma_minus8 = h264->bit_depth_chroma_minus8;
    pMsgBuf->decode.avc.log2_max_frame_num_minus4 = h264->log2_max_frame_num_minus4;
    pMsgBuf->decode.avc.pic_order_cnt_type = h264->pic_order_cnt_type;
    pMsgBuf->decode.avc.log2_max_pic_order_cnt_lsb_minus4 = h264->log2_max_pic_order_cnt_lsb_minus4;
    pMsgBuf->decode.avc.num_ref_frames = h264->max_num_ref_frames;
    pMsgBuf->decode.avc.pic_init_qp_minus26 = h264->pic_init_qp_minus26;
    pMsgBuf->decode.avc.pic_init_qs_minus26 = h264->pic_init_qs_minus26;
    pMsgBuf->decode.avc.chroma_qp_index_offset = h264->chroma_qp_index_offset;
    pMsgBuf->decode.avc.second_chroma_qp_index_offset = h264->second_chroma_qp_index_offset;
    pMsgBuf->decode.avc.num_slice_groups_minus1 = h264->num_slice_groups_minus1;
    pMsgBuf->decode.avc.slice_group_map_type = h264->slice_group_map_type;
    pMsgBuf->decode.avc.num_ref_idx_l0_active_minus1 = h264->num_ref_idx_l0_default_active_minus1;
    pMsgBuf->decode.avc.num_ref_idx_l1_active_minus1 = h264->num_ref_idx_l1_default_active_minus1;
    pMsgBuf->decode.avc.slice_group_change_rate_minus1 = h264->slice_group_change_rate_minus1;
    pMsgBuf->decode.avc.frame_num = h264->frame_num;
    pMsgBuf->decode.avc.curr_field_order_cnt_list[0] = h264->curr_field_order_cnt[0];
    pMsgBuf->decode.avc.curr_field_order_cnt_list[1] = h264->curr_field_order_cnt[1];
    pMsgBuf->decode.avc.decoded_pic_idx = h264->curr_pic_id;
    pMsgBuf->decode.avc.curr_pic_ref_frame_num = h264->curr_pic_ref_frame_num;
    pMsgBuf->decode.avc.non_existing_frames = 0;
    if (h264->sps_flags.gaps_in_frame_num_value_allowed_flag)
    {
        pMsgBuf->decode.avc.non_existing_frames = h264->non_existing_frame_flags;
    }

    for (uint32 i = 0; i < 16; i++)
    {
        // Make sure we pack the LTR flag into the frame number's bit 31 as expected by FW
        pMsgBuf->decode.avc.frame_num_list[i] = h264->frame_num_list[i] |
            ((h264->ref_frame_id_list[i] & 0x80u) << 24);
        pMsgBuf->decode.avc.field_order_cnt_list[i][0] = h264->field_order_cnt_list[i][0];
        pMsgBuf->decode.avc.field_order_cnt_list[i][1] = h264->field_order_cnt_list[i][1];
        pMsgBuf->decode.avc.ref_frame_list[i] = h264->ref_frame_id_list[i];
    }

    // Fill the scaling list for quant matrix - raster order is expected by the firmware.
    // DXVA requires zigzag order, it has been converted to raster order already by upper layer.
    memcpy(pMsgBuf->decode.avc.scaling_list_4x4, h264->scaling_list_4x4, sizeof(h264->scaling_list_4x4));
    memcpy(pMsgBuf->decode.avc.scaling_list_8x8, h264->scaling_list_8x8, sizeof(h264->scaling_list_8x8));

    m_frame_index = pMsgBuf->decode.avc.decoded_pic_idx;

    return MMLIB_STATUS_OK;
}


/**************************************************************************************************************
*   MMlibNveDecoderH264::build_aot_message
*   @brief
*       Build AOT message buffer for AVC
***************************************************************************************************************/
mmlib_status MMlibNveDecoderH264::build_aot_message(
    const mmlib_dec_cmd_param& param,
    mmlib_dec_cmd_buffer& buffer,
    void* pMessage
)
{
    const mmlib_dec_h264* h264 = &param.video_codec_info.h264;

    return MMlibNveDecoder::build_aot_message(
        buffer, pMessage, h264->curr_pic_id, h264->ref_frame_id_list, h264->curr_pic_ref_frame_num);
}

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveDecoderHEVC::MMlibNveDecoderHEVC(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param)
    : MMlibNveDecoder(pEngine, param)
{
}

/**************************************************************************************************************
*   MMlibNveDecoderHEVC::get_decode_cmd_size
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecoderHEVC::get_decode_cmd_size(
    const mmlib_dec_cmd_param& param,
    mmlib_cmd_size* size
)
{
    // Get decode cmd size for common parameters for all supported codecs
    MMlibNveDecoder::get_decode_cmd_size(param, size);

    // Codec specific buffers

    // IT scaling buffer
    size->cmd_size += Nve::Helper::NveCmdSize;
    size->cmd_patch_size += 2 * sizeof(mmlib_cmd_patch_info); // hi/lo patch

    size->embedded_size += Nve::Helper::AlignValue(sizeof(uvd_its_hevc_t), Nve::Helper::EmbeddedAlignment);

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoderHEVC::build_decode_message
*   @brief
*       Build decode message buffer for HEVC
***************************************************************************************************************/
mmlib_status MMlibNveDecoderHEVC::build_decode_message(
    const mmlib_dec_cmd_param& param,
    void* pMessage
)
{
    uvd_msg_t* pMsgBuf = reinterpret_cast<uvd_msg_t*>(pMessage);

    const mmlib_dec_h265* h265 = &param.video_codec_info.h265;
    pMsgBuf->decode.hevc.sps_info_flags = (h265->sps_flags.scaling_list_enabled_flag << SPS_INFO_HEVC_SCALING_LIST_ENABLED_FLAG_SHIFT) |
        (h265->sps_flags.amp_enabled_flag << SPS_INFO_HEVC_AMP_ENABLED_FLAG_SHIFT) |
        (h265->sps_flags.sample_adaptive_offset_enabled_flag << SPS_INFO_HEVC_SAMPLE_ADAPTIVE_OFFSET_ENABLED_FLAG_SHIFT) |
        (h265->sps_flags.pcm_enabled_flag << SPS_INFO_HEVC_PCM_ENABLED_FLAG_SHIFT) |
        (h265->sps_flags.pcm_loop_filter_disabled_flag << SPS_INFO_HEVC_PCM_LOOP_FILTER_DISABLE_FLAG_SHIFT) |
        (h265->sps_flags.long_term_ref_pics_present_flag << SPS_INFO_HEVC_LONG_TERM_REF_PICS_PRESENT_FLAG_SHIFT) |
        (h265->sps_flags.sps_temporal_mvp_enabled_flag << SPS_INFO_HEVC_SPS_TEMPORAL_MVP_ENABLED_FLAG_SHIFT) |
        (h265->sps_flags.strong_intra_smoothing_enabled_flag << SPS_INFO_HEVC_STRONG_INTRA_SMOOTHING_ENABLED_FLAG_SHIFT) |
        // separate_colour_plane_flag is only valid for chroma_format_idc=3 (444) per HEVC spec.
        // For 422 (chroma_format_idc=2), force it to 0 to prevent the FW from reading a spurious
        // 2-bit colour_plane_id field from the slice header, which would desync the bitstream parser.
        ((h265->chroma_format_idc != 3 ? 0 : h265->sps_flags.separate_colour_plane_flag) << SPS_INFO_HEVC_SEPARATE_COLOUR_PLANE_FLAG_SHIFT);

    pMsgBuf->decode.hevc.pps_info_flags = (h265->pps_flags.dependent_slice_segments_enabled_flag << PPS_INFO_HEVC_DEPENDENT_SLICE_SEGMENTS_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.output_flag_present_flag << PPS_INFO_HEVC_OUTPUT_FLAG_PRESENT_FLAG_SHIFT) |
        (h265->pps_flags.sign_data_hiding_enabled_flag << PPS_INFO_HEVC_SIGN_DATA_HIDING_ENABLE_FLAG_SHIFT) |
        (h265->pps_flags.cabac_init_present_flag << PPS_INFO_HEVC_CABAC_INIT_PRESENT_FLAG_SHIFT) |
        (h265->pps_flags.constrained_intra_pred_flag << PPS_INFO_HEVC_CONSTRAINED_INTRA_PRED_FLAG_SHIFT) |
        (h265->pps_flags.transform_skip_enabled_flag << PPS_INFO_HEVC_TRANSFORM_SKIP_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.cu_qp_delta_enabled_flag << PPS_INFO_HEVC_CU_QP_DELTA_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.pps_slice_chroma_qp_offsets_present_flag << PPS_INFO_HEVC_PPS_SLICE_CHROMA_QP_OFFSETS_PRESENT_FLAG_SHIFT) |
        (h265->pps_flags.weighted_pred_flag << PPS_INFO_HEVC_WEIGHTED_PRED_FLAG_SHIFT) |
        (h265->pps_flags.weighted_bipred_flag << PPS_INFO_HEVC_WEIGHTED_BIPRED_FLAG_SHIFT) |
        (h265->pps_flags.transquant_bypass_enabled_flag << PPS_INFO_HEVC_TRANSQUANT_BYPASS_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.tiles_enabled_flag << PPS_INFO_HEVC_TILES_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.entropy_coding_sync_enabled_flag << PPS_INFO_HEVC_ENTROPY_CODING_SYNC_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.uniform_spacing_flag << PPS_INFO_HEVC_UNIFORM_SPACING_FLAG_SHIFT) |
        (h265->pps_flags.loop_filter_across_tiles_enabled_flag << PPS_INFO_HEVC_LOOP_FILTER_ACROSS_TILES_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.pps_loop_filter_across_slices_enabled_flag << PPS_INFO_HEVC_PPS_LOOP_FILTER_ACROSS_SLICES_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.deblocking_filter_override_enabled_flag << PPS_INFO_HEVC_DEBLOCKING_FILTER_OVERRIDE_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.pps_deblocking_filter_disabled_flag << PPS_INFO_HEVC_PPS_DEBLOCKING_FILTER_DISABLED_FLAG_SHIFT) |
        (h265->pps_flags.lists_modification_present_flag << PPS_INFO_HEVC_LISTS_MODIFICATION_PRESENT_FLAG_SHIFT) |
        (h265->pps_flags.slice_segment_header_extension_present_flag << PPS_INFO_HEVC_SLICE_SEGMENT_HEADER_EXTENSION_PRESENT_FLAG_SHIFT) |
        (h265->pps_flags.cross_component_prediction_enabled_flag << PPS_INFO_HEVC_CROSS_COMPONENT_PREDICTION_ENABLED_FLAG_SHIFT) |
        (h265->pps_flags.chroma_qp_offset_list_enabled_flag << PPS_INFO_HEVC_CHROMA_QP_OFFSET_LIST_ENABLED_FLAG_SHIFT);

    // Handle HEVC range extension for 444 and 422 decode. The FW reads the rext block only when
    // RANGE_EXTENSION_PRESENT is set; 4:2:2 streams use RExt tools such as chroma QP offset lists and
    // high-precision weighted-prediction offsets, so they need it as well.
    if (is_video_subsample_444(param) || is_video_subsample_422(param))
    {
        // Enable the HEVC extension flag
        pMsgBuf->decode.hevc.pps_info_flags |= (1 << PPS_INFO_HEVC_RANGE_EXTENSION_PRESENT_FLAG_SHIFT);

        pMsgBuf->decode.hevc.rext.transform_skip_rotation_enabled_flag = h265->sps_flags.transform_skip_rotate_enabled_flag;
        pMsgBuf->decode.hevc.rext.transform_skip_context_enabled_flag = h265->sps_flags.transform_skip_context_enabled_flag;
        pMsgBuf->decode.hevc.rext.implicit_rdpcm_enabled_flag = h265->sps_flags.implicit_rdpcm_enabled_flag;
        pMsgBuf->decode.hevc.rext.explicit_rdpcm_enabled_flag = h265->sps_flags.explicit_rdpcm_enabled_flag;
        pMsgBuf->decode.hevc.rext.extended_precision_processing_flag = h265->sps_flags.extended_precision_processing_flag;
        pMsgBuf->decode.hevc.rext.intra_smoothing_disabled_flag = h265->sps_flags.intra_smoothing_disabled_flag;
        pMsgBuf->decode.hevc.rext.persistent_rice_adaptation_enabled_flag = h265->sps_flags.persistent_rice_adaptation_enabled_flag;
        pMsgBuf->decode.hevc.rext.high_precision_offsets_enabled_flag = h265->sps_flags.high_precision_offsets_enabled_flag;
        pMsgBuf->decode.hevc.rext.cabac_bypass_alignment_enabled_flag = h265->sps_flags.cabac_bypass_alignment_enabled_flag;
        pMsgBuf->decode.hevc.rext.cross_component_prediction_enabled_flag = h265->pps_flags.cross_component_prediction_enabled_flag;
        pMsgBuf->decode.hevc.rext.chroma_qp_offset_list_enabled_flag = h265->pps_flags.chroma_qp_offset_list_enabled_flag;

        pMsgBuf->decode.hevc.rext.diff_cu_chroma_qp_offset_depth = h265->diff_cu_chroma_qp_offset_depth;
        pMsgBuf->decode.hevc.rext.log2_sao_offset_scale_luma = h265->log2_sao_offset_scale_luma;
        pMsgBuf->decode.hevc.rext.log2_sao_offset_scale_chroma = h265->log2_sao_offset_scale_chroma;
        pMsgBuf->decode.hevc.rext.log2_max_transform_skip_block_size_minus2 = h265->log2_max_transform_skip_block_size_minus2;
        for (uint8 i = 0; i < MMLIB_DEC_H265_CHROMA_QP_OFFSET_LIST_SIZE; i++)
        {
            pMsgBuf->decode.hevc.rext.cb_qp_offset_list[i] = h265->cb_qp_offset_list[i];
            pMsgBuf->decode.hevc.rext.cr_qp_offset_list[i] = h265->cr_qp_offset_list[i];
        }
        pMsgBuf->decode.hevc.rext.chroma_qp_offset_list_len_minus1 = h265->chroma_qp_offset_list_len_minus1;
    }

    pMsgBuf->decode.hevc.chroma_format = h265->chroma_format_idc;
    pMsgBuf->decode.hevc.bit_depth_luma_minus8 = h265->bit_depth_luma_minus8;
    pMsgBuf->decode.hevc.bit_depth_chroma_minus8 = h265->bit_depth_chroma_minus8;
    pMsgBuf->decode.hevc.log2_max_pic_order_cnt_lsb_minus4 = h265->log2_max_pic_order_cnt_lsb_minus4;
    pMsgBuf->decode.hevc.sps_max_dec_pic_buffering_minus1 = h265->sps_max_dec_pic_buffering_minus1;
    pMsgBuf->decode.hevc.log2_min_luma_coding_block_size_minus3 = h265->log2_min_luma_coding_block_size_minus3;
    pMsgBuf->decode.hevc.log2_diff_max_min_luma_coding_block_size = h265->log2_diff_max_min_luma_coding_block_size;
    pMsgBuf->decode.hevc.log2_min_transform_block_size_minus2 = h265->log2_min_transform_block_size_minus2;
    pMsgBuf->decode.hevc.log2_diff_max_min_transform_block_size = h265->log2_diff_max_min_transform_block_size;
    pMsgBuf->decode.hevc.max_transform_hierarchy_depth_inter = h265->max_transform_hierarchy_depth_inter;
    pMsgBuf->decode.hevc.max_transform_hierarchy_depth_intra = h265->max_transform_hierarchy_depth_intra;
    pMsgBuf->decode.hevc.pcm_sample_bit_depth_luma_minus1 = h265->pcm_sample_bit_depth_luma_minus1;
    pMsgBuf->decode.hevc.pcm_sample_bit_depth_chroma_minus1 = h265->pcm_sample_bit_depth_chroma_minus1;
    pMsgBuf->decode.hevc.log2_min_pcm_luma_coding_block_size_minus3 = h265->log2_min_pcm_luma_coding_block_size_minus3;
    pMsgBuf->decode.hevc.log2_diff_max_min_pcm_luma_coding_block_size = h265->log2_diff_max_min_pcm_luma_coding_block_size;
    pMsgBuf->decode.hevc.num_extra_slice_header_bits = h265->num_extra_slice_header_bits;
    pMsgBuf->decode.hevc.num_short_term_ref_pic_sets = h265->num_short_term_ref_pic_sets;
    pMsgBuf->decode.hevc.num_long_term_ref_pic_sps = h265->num_long_term_ref_pics_sps;
    pMsgBuf->decode.hevc.num_ref_idx_l0_default_active_minus1 = h265->num_ref_idx_l0_default_active_minus1;
    pMsgBuf->decode.hevc.num_ref_idx_l1_default_active_minus1 = h265->num_ref_idx_l1_default_active_minus1;
    pMsgBuf->decode.hevc.pps_cb_qp_offset = h265->pps_cb_qp_offset;
    pMsgBuf->decode.hevc.pps_cr_qp_offset = h265->pps_cr_qp_offset;
    pMsgBuf->decode.hevc.pps_beta_offset_div2 = h265->pps_beta_offset_div2;
    pMsgBuf->decode.hevc.pps_tc_offset_div2 = h265->pps_tc_offset_div2;
    pMsgBuf->decode.hevc.diff_cu_qp_delta_depth = h265->diff_cu_qp_delta_depth;
    pMsgBuf->decode.hevc.num_tile_columns_minus1 = h265->num_tile_columns_minus1;
    pMsgBuf->decode.hevc.num_tile_rows_minus1 = h265->num_tile_rows_minus1;
    pMsgBuf->decode.hevc.log2_parallel_merge_level_minus2 = h265->log2_parallel_merge_level_minus2;

    for (uint8 i = 0; i < MMLIB_DEC_H265_TILE_COLS_LIST_SIZE; i++)
    {
        pMsgBuf->decode.hevc.column_width_minus1[i] = h265->column_width_minus1[i];
    }

    for (uint8 i = 0; i < MMLIB_DEC_H265_TILE_ROWS_LIST_SIZE; i++)
    {
        pMsgBuf->decode.hevc.row_height_minus1[i] = h265->row_height_minus1[i];
    }

    pMsgBuf->decode.hevc.init_qp_minus26 = h265->init_qp_minus26;
    pMsgBuf->decode.hevc.num_delta_pocs_ref_rps_idx = h265->num_delta_pocs_of_ref_rps_idx;
    pMsgBuf->decode.hevc.curr_idx = h265->curr_pic_id;
    pMsgBuf->decode.hevc.curr_poc = h265->curr_poc;

    for (uint8 i = 0; i < MMLIB_DEC_H265_MAX_NUM_REF_PICS; i++)
    {
        pMsgBuf->decode.hevc.ref_pic_list[i] = h265->ref_pic_id_list[i];
        pMsgBuf->decode.hevc.poc_list[i] = h265->ref_poc_list[i];
    }

    for (uint8 i = 0; i < MMLIB_DEC_H265_MAX_RPS_SIZE; i++)
    {
        pMsgBuf->decode.hevc.ref_pic_set_st_curr_before[i] = h265->ref_pic_set_st_curr_before[i];
        pMsgBuf->decode.hevc.ref_pic_set_st_curr_after[i] = h265->ref_pic_set_st_curr_after[i];
        pMsgBuf->decode.hevc.ref_pic_set_lt_curr[i] = h265->ref_pic_set_lt_curr[i];
    }

    for (uint8 i = 0; i < MMLIB_DEC_H265_SCALING_LIST_16X16_NUM_LISTS; i++)
    {
        pMsgBuf->decode.hevc.ucScalingListDCCoefSizeID2[i] = h265->scaling_list_dc_coef_16x16[i];
    }

    for (uint8 i = 0; i < MMLIB_DEC_H265_SCALING_LIST_32X32_NUM_LISTS; i++)
    {
        pMsgBuf->decode.hevc.ucScalingListDCCoefSizeID3[i] = h265->scaling_list_dc_coef_32x32[i];
    }

    pMsgBuf->decode.hevc.highestTid = 0xFF; // No tid support for now
    pMsgBuf->decode.hevc.isNonRef = (h265->pic_flags.is_ref_pic_flag) ? 0 : 1;
    if (pMsgBuf->decode.hevc.bit_depth_luma_minus8 || pMsgBuf->decode.hevc.bit_depth_chroma_minus8)
    {
        // In production, any 10bit output is in p010
        pMsgBuf->decode.hevc.p010_mode = 1;
        pMsgBuf->decode.hevc.msb_mode = 1;
    }
    else
    {
        pMsgBuf->decode.hevc.p010_mode = 0;
        pMsgBuf->decode.hevc.msb_mode = 0;
    }

    // Do not support dithering
    pMsgBuf->decode.hevc.luma_10to8 = 0;
    pMsgBuf->decode.hevc.chroma_10to8 = 0;

    m_frame_index = pMsgBuf->decode.hevc.curr_idx;

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoderHEVC::build_aot_message
*   @brief
*       Build AOT message buffer for HEVC
***************************************************************************************************************/
mmlib_status MMlibNveDecoderHEVC::build_aot_message(
    const mmlib_dec_cmd_param& param,
    mmlib_dec_cmd_buffer& buffer,
    void* pMessage
)
{
    const mmlib_dec_h265* h265 = &param.video_codec_info.h265;

    return MMlibNveDecoder::build_aot_message(
        buffer, pMessage, h265->curr_pic_id, h265->ref_pic_id_list, h265->sps_max_dec_pic_buffering_minus1 + 1);
}

/**************************************************************************************************************
*   MMlibNveDecoderHEVC::write_aux_buf_cmd
*   @brief
*       Writes out the Aux buffer package
***************************************************************************************************************/
uint32* MMlibNveDecoderHEVC::write_aux_buf_cmd(
    const mmlib_dec_cmd_param& param,
    uint32* pCmdSpace)
{
    // Get gpu address of aux buffer
    mmlib_address aux_buffer_address = m_embedded_buffer->gpu_address;
    uint64 aligned_ptr = Nve::Helper::AlignValue64(reinterpret_cast<uint64>(m_embedded_ptr), Nve::Helper::EmbeddedAlignment);
    m_embedded_ptr = reinterpret_cast<uint8*>(aligned_ptr);
    aux_buffer_address.addr += (uint32)(m_embedded_ptr - m_begin_embedded_ptr);

    uvd_its_hevc_t* its = reinterpret_cast<uvd_its_hevc_t*>(m_embedded_ptr);
    const mmlib_dec_h265* h265 = &param.video_codec_info.h265;

    // Fill up from param
    memcpy(its->ucScalingList0, h265->scaling_list_4x4, sizeof(its->ucScalingList0));
    memcpy(its->ucScalingList1, h265->scaling_list_8x8, sizeof(its->ucScalingList1));
    memcpy(its->ucScalingList2, h265->scaling_list_16x16, sizeof(its->ucScalingList2));
    memcpy(its->ucScalingList3, h265->scaling_list_32x32, sizeof(its->ucScalingList3));
    memcpy(its->ucScalingListDCCoefSizeID2, h265->scaling_list_dc_coef_16x16, sizeof(its->ucScalingListDCCoefSizeID2));
    memcpy(its->ucScalingListDCCoefSizeID3, h265->scaling_list_dc_coef_32x32, sizeof(its->ucScalingListDCCoefSizeID3));

    // Write IB command
    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        aux_buffer_address.u.addr_lo,
        aux_buffer_address.u.addr_hi,
        CMD_IT_SCALING_TABLE_BUFFER);

    m_embedded_ptr += sizeof(uvd_its_hevc_t);

    return pCmdSpace;
}

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveDecoderVP9::MMlibNveDecoderVP9(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param)
    : MMlibNveDecoder(pEngine, param)
{
}

/**************************************************************************************************************
*   MMlibNveDecoderVP9::get_decode_cmd_size
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecoderVP9::get_decode_cmd_size(
    const mmlib_dec_cmd_param& param,
    mmlib_cmd_size* size
)
{
    // Get decode cmd size for common parameters for all supported codecs
    MMlibNveDecoder::get_decode_cmd_size(param, size);

    // Codec specific buffers

    // Prob buffer
    size->cmd_size += Nve::Helper::NveCmdSize;
    size->cmd_patch_size += 2 * sizeof(mmlib_cmd_patch_info); // hi/lo patch

    size->embedded_size += Nve::Helper::AlignValue(sizeof(vp9_probs_segment_t), Nve::Helper::EmbeddedAlignment);

    return MMLIB_STATUS_OK;
}


/**************************************************************************************************************
*   MMlibNveDecoderVP9::build_decode_message
*   @brief
*       Build decode message buffer for VP9
***************************************************************************************************************/
mmlib_status MMlibNveDecoderVP9::build_decode_message(
    const mmlib_dec_cmd_param& param,
    void* pMessage
)
{
    uvd_msg_t* pMsgBuf = reinterpret_cast<uvd_msg_t*>(pMessage);

    const mmlib_dec_vp9* vp9 = &param.video_codec_info.vp9;

    // Fill in header flags
    pMsgBuf->decode.vp9.frame_header_flags = (vp9->frame_type <<
        FRAME_HDR_INFO_VP9_FRAME_TYPE_SHIFT) & FRAME_HDR_INFO_VP9_FRAME_TYPE_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->pic_flags.error_resilient_mode <<
        FRAME_HDR_INFO_VP9_ERROR_RESILIENT_MODE_SHIFT) & FRAME_HDR_INFO_VP9_ERROR_RESILIENT_MODE_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->pic_flags.intra_only <<
        FRAME_HDR_INFO_VP9_INTRA_ONLY_SHIFT) & FRAME_HDR_INFO_VP9_INTRA_ONLY_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->pic_flags.allow_high_precision_mv <<
        FRAME_HDR_INFO_VP9_ALLOW_HIGH_PRECISION_MV_SHIFT) & FRAME_HDR_INFO_VP9_ALLOW_HIGH_PRECISION_MV_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->pic_flags.refresh_frame_context <<
        FRAME_HDR_INFO_VP9_REFRESH_FRAME_CONTEXT_SHIFT) & FRAME_HDR_INFO_VP9_REFRESH_FRAME_CONTEXT_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->pic_flags.frame_parallel_decoding_mode <<
        FRAME_HDR_INFO_VP9_FRAME_PARALLEL_DECODING_MODE_SHIFT) & FRAME_HDR_INFO_VP9_FRAME_PARALLEL_DECODING_MODE_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->segmentation.flags.segmentation_enabled <<
        FRAME_HDR_INFO_VP9_SEGMENTATION_ENABLED_SHIFT) & FRAME_HDR_INFO_VP9_SEGMENTATION_ENABLED_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->segmentation.flags.segmentation_update_map <<
        FRAME_HDR_INFO_VP9_SEGMENTATION_UPDATE_MAP_SHIFT) & FRAME_HDR_INFO_VP9_SEGMENTATION_UPDATE_MAP_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->segmentation.flags.segmentation_temporal_update <<
        FRAME_HDR_INFO_VP9_SEGMENTATION_TEMPORAL_UPDATE_SHIFT) & FRAME_HDR_INFO_VP9_SEGMENTATION_TEMPORAL_UPDATE_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->segmentation.flags.segmentation_update_data <<
        FRAME_HDR_INFO_VP9_SEGMENTATION_UPDATE_DATA_SHIFT) & FRAME_HDR_INFO_VP9_SEGMENTATION_UPDATE_DATA_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->loop_filter.loop_filter_flags.mode_ref_delta_enabled <<
        FRAME_HDR_INFO_VP9_MODE_REF_DELTA_ENABLED_SHIFT) & FRAME_HDR_INFO_VP9_MODE_REF_DELTA_ENABLED_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->loop_filter.loop_filter_flags.mode_ref_delta_update <<
        FRAME_HDR_INFO_VP9_MODE_REF_DELTA_UPDATE_SHIFT) & FRAME_HDR_INFO_VP9_MODE_REF_DELTA_UPDATE_MASK;
    pMsgBuf->decode.vp9.frame_header_flags |= (vp9->pic_flags.use_prev_frame_mvs <<
        FRAME_HDR_INFO_VP9_USE_PREV_IN_FIND_MV_REFS_SHIFT) & FRAME_HDR_INFO_VP9_USE_PREV_IN_FIND_MV_REFS_MASK;

    pMsgBuf->decode.vp9.frame_context_idx = vp9->frame_context_idx;
    pMsgBuf->decode.vp9.reset_frame_context = vp9->reset_frame_context;
    pMsgBuf->decode.vp9.curr_pic_idx = vp9->cur_id;
    pMsgBuf->decode.vp9.interp_filter = vp9->interp_filter;
    pMsgBuf->decode.vp9.filter_level = vp9->loop_filter.loop_filter_level;
    pMsgBuf->decode.vp9.sharpness_level = vp9->loop_filter.loop_filter_sharpness;

    const int32  scale = 1 << (vp9->loop_filter.loop_filter_level >> 5);

    for (uint32 segID = 0; segID < MMLIB_DEC_VP9_MAX_SEGMENTS; segID++)
    {
        int32 baseLevel = vp9->loop_filter.loop_filter_level;

        // check if there is segment override
        if (vp9->segmentation.feature_mask[segID] & (1 << MMLIB_DEC_VP9_SEG_LEVEL_ALT_LF))
        {
            int32 segData = vp9->segmentation.feature_data[segID][MMLIB_DEC_VP9_SEG_LEVEL_ALT_LF];
            if (vp9->segmentation.flags.segmentation_abs_delta != MMLIB_DEC_VP9_SEG_ABS_DELTA)
            {
                segData = baseLevel + segData;
            }
            baseLevel = Nve::Helper::CLAMP(segData, 0, MMLIB_DEC_VP9_MAX_LOOP_FILTER);
        }

        if (!vp9->loop_filter.loop_filter_flags.mode_ref_delta_enabled)
        {
            pMsgBuf->decode.vp9.lf_adj_level[segID][0][0] = baseLevel;
        }
        else
        {
            const int32 intraLevel = baseLevel + vp9->loop_filter.loop_filter_ref_deltas[0] * scale;
            pMsgBuf->decode.vp9.lf_adj_level[segID][0][0] = Nve::Helper::CLAMP(intraLevel, 0, MMLIB_DEC_VP9_MAX_LOOP_FILTER);
        }

        for (uint32 refType = 1; refType < MMLIB_DEC_VP9_MAX_REF_FRAMES; refType++)
        {
            for (uint32 modeType = 0; modeType < MMLIB_DEC_VP9_LOOP_FILTER_ADJUSTMENTS; modeType++)
            {
                if (!vp9->loop_filter.loop_filter_flags.mode_ref_delta_enabled)
                {
                    pMsgBuf->decode.vp9.lf_adj_level[segID][refType][modeType] = baseLevel;
                }
                else
                {
                    const int32 interLevel = baseLevel + (vp9->loop_filter.loop_filter_ref_deltas[refType]
                        + vp9->loop_filter.loop_filter_mode_deltas[modeType]) * scale;
                    pMsgBuf->decode.vp9.lf_adj_level[segID][refType][modeType] =
                        Nve::Helper::CLAMP(interLevel, 0, MMLIB_DEC_VP9_MAX_LOOP_FILTER);
                }
            }
        }
    }

    pMsgBuf->decode.vp9.base_qindex = vp9->base_q_idx;
    pMsgBuf->decode.vp9.y_dc_delta_q = vp9->y_dc_delta_q;
    pMsgBuf->decode.vp9.uv_ac_delta_q = vp9->uv_ac_delta_q;
    pMsgBuf->decode.vp9.uv_dc_delta_q = vp9->uv_dc_delta_q;
    pMsgBuf->decode.vp9.log2_tile_cols = vp9->log2_tile_cols;
    pMsgBuf->decode.vp9.log2_tile_rows = vp9->log2_tile_rows;

    pMsgBuf->decode.vp9.tx_mode = 0;
    pMsgBuf->decode.vp9.reference_mode = 0;

    pMsgBuf->decode.vp9.chroma_format = 1;

    for (uint32 i = 0; i < MMLIB_DEC_VP9_NUM_REF_FRAMES; i++)
    {
        pMsgBuf->decode.vp9.ref_frame_map[i] = vp9->ref_frame_id_list[i];
    }

    for (uint32 i = 0; i < MMLIB_DEC_VP9_TOTAL_REFS_PER_FRAME; i++)
    {
        pMsgBuf->decode.vp9.frame_refs[i] = vp9->ref_frames[i];
        pMsgBuf->decode.vp9.ref_frame_sign_bias[i] = vp9->ref_frame_sign_bias[i + 1];
    }

    pMsgBuf->decode.vp9.frame_to_show = 0;

    pMsgBuf->decode.vp9.bit_depth_luma_minus8 = vp9->bit_depth_luma_minus8;
    pMsgBuf->decode.vp9.bit_depth_chroma_minus8 = vp9->bit_depth_chroma_minus8;

    if (vp9->bit_depth_luma_minus8 || vp9->bit_depth_chroma_minus8)
    {
        pMsgBuf->decode.vp9.p010_mode = 1;
        pMsgBuf->decode.vp9.msb_mode = 1;
    }
    else
    {
        pMsgBuf->decode.vp9.p010_mode = 0;
        pMsgBuf->decode.vp9.msb_mode = 0;
    }

    pMsgBuf->decode.vp9.luma_10to8 = 0;
    pMsgBuf->decode.vp9.chroma_10to8 = 0;

    // The NVE FW has no frame-start offset field: it assumes the VP9 frame begins at the start of the bitstream
    // buffer. When the frame starts at a non-zero offset (e.g. the second frame of a superframe, where the client
    // passes the remainder after the bitstream-buffer offset alignment as uncompressed_header_offset), fold that
    // offset into the uncompressed header size. The FW then skips the leading bytes as part of the uncompressed
    // header and its BSDMA start location / tile parsing / frame size computation stay correct.
    pMsgBuf->decode.vp9.uncompressed_header_size_byte_aligned = vp9->uncompressed_header_offset + vp9->uncompressed_header_size;
    pMsgBuf->decode.vp9.compressed_header_size_in_bytes = vp9->compressed_header_size;

    memcpy(pMsgBuf->decode.vp9.ref_deltas, vp9->loop_filter.loop_filter_ref_deltas, sizeof(pMsgBuf->decode.vp9.ref_deltas));
    memcpy(pMsgBuf->decode.vp9.mode_deltas, vp9->loop_filter.loop_filter_mode_deltas, sizeof(pMsgBuf->decode.vp9.mode_deltas));

    m_frame_index = pMsgBuf->decode.vp9.curr_pic_idx;

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoderVP9::build_aot_message
*   @brief
*       Build AOT message buffer for VP9
***************************************************************************************************************/
mmlib_status MMlibNveDecoderVP9::build_aot_message(
    const mmlib_dec_cmd_param& param,
    mmlib_dec_cmd_buffer& buffer,
    void* pMessage
)
{
    const mmlib_dec_vp9* vp9 = &param.video_codec_info.vp9;

    return MMlibNveDecoder::build_aot_message(
        buffer, pMessage, vp9->cur_id, vp9->ref_frame_id_list, MMLIB_DEC_VP9_NUM_REF_FRAMES);
}

/**************************************************************************************************************
*   MMlibNveDecoderVP9::write_aux_buf_cmd
*   @brief
*       Writes out the Aux buffer package
***************************************************************************************************************/
uint32* MMlibNveDecoderVP9::write_aux_buf_cmd(
    const mmlib_dec_cmd_param& param,
    uint32* pCmdSpace)
{
    // Get gpu address of aux buffer
    mmlib_address aux_buffer_address = m_embedded_buffer->gpu_address;
    uint64 aligned_ptr = Nve::Helper::AlignValue64(reinterpret_cast<uint64>(m_embedded_ptr), Nve::Helper::EmbeddedAlignment);
    m_embedded_ptr = reinterpret_cast<uint8*>(aligned_ptr);
    aux_buffer_address.addr += (uint32)(m_embedded_ptr - m_begin_embedded_ptr);

    vp9_probs_segment_t* prob_seg = reinterpret_cast<vp9_probs_segment_t*>(m_embedded_ptr);
    const mmlib_dec_vp9* vp9 = &param.video_codec_info.vp9;

    // Fill probability and segmentation buffer
    if (vp9->segmentation.flags.segmentation_enabled)
    {
        for (uint32 i = 0; i < MMLIB_DEC_VP9_MAX_SEGMENTS; i++)
        {
            prob_seg->seg.feature_data[i] =
                (vp9->segmentation.feature_data[i][0] & 0xFFFF) |
                ((vp9->segmentation.feature_data[i][1] & 0xFF) << 16) |
                ((vp9->segmentation.feature_data[i][2] & 0xF) << 24) |
                ((vp9->segmentation.feature_data[i][3] & 0xF) << 28);

            prob_seg->seg.feature_mask[i] = vp9->segmentation.feature_mask[i];
        }

        for (uint32 i = 0; i < MMLIB_DEC_VP9_MAX_SEGMENTATION_TREE_PROBS; i++)
        {
            prob_seg->seg.tree_probs[i] = vp9->segmentation.tree_probs[i];
        }

        for (uint32 i = 0; i < MMLIB_DEC_VP9_MAX_SEGMENTATION_PRED_PROBS; i++)
        {
            prob_seg->seg.pred_probs[i] = vp9->segmentation.pred_probs[i];
        }

        prob_seg->seg.abs_delta = vp9->segmentation.flags.segmentation_abs_delta;
    }
    else
    {
        memset(&prob_seg->seg, 0, sizeof(prob_seg->seg));
    }

    memcpy(prob_seg->default_probs, vp9BsdDefaultProb, sizeof(vp9BsdDefaultProb));
    memcpy(prob_seg->default_lut, vp9BsdDefaultLut, sizeof(vp9BsdDefaultLut));

    // Write IB command
    pCmdSpace = WriteNveCommand(
        pCmdSpace,
        aux_buffer_address.u.addr_lo,
        aux_buffer_address.u.addr_hi,
        CMD_PROB_TBL_BUFFER);

    m_embedded_ptr += sizeof(vp9_probs_segment_t);

    return pCmdSpace;
}

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveDecoderAV1::MMlibNveDecoderAV1(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param)
    : MMlibNveDecoder(pEngine, param)
{
}

/**************************************************************************************************************
*   MMlibNveDecoderAV1::get_decode_cmd_size
*   @brief
*
***************************************************************************************************************/
mmlib_status MMlibNveDecoderAV1::get_decode_cmd_size(
    const mmlib_dec_cmd_param& param,
    mmlib_cmd_size* size
)
{
    // Get decode cmd size for common parameters for all supported codecs
    MMlibNveDecoder::get_decode_cmd_size(param, size);

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoderAV1::build_decode_message
*   @brief
*       Build decode message buffer for AV1
***************************************************************************************************************/
mmlib_status MMlibNveDecoderAV1::build_decode_message(
    const mmlib_dec_cmd_param& param,
    void* pMessage
)
{
    uvd_msg_t* pMsgBuf = reinterpret_cast<uvd_msg_t*>(pMessage);

    const mmlib_dec_av1* av1 = &param.video_codec_info.av1;

    // Fill in header flags
    pMsgBuf->decode.av1.frame_header_flags = ((av1->pic_flags.show_frame << FRAME_HDR_INFO_AV1_SHOW_FRAME_SHIFT) & FRAME_HDR_INFO_AV1_SHOW_FRAME_MASK) |
        ((av1->pic_flags.disable_cdf_update << FRAME_HDR_INFO_AV1_DISABLE_CDF_UPDATE_SHIFT) & FRAME_HDR_INFO_AV1_DISABLE_CDF_UPDATE_MASK) |
        ((((av1->pic_flags.disable_frame_end_update_cdf == 0) ? 1 : 0) << FRAME_HDR_INFO_AV1_REFRESH_FRAME_CONTEXT_SHIFT) & FRAME_HDR_INFO_AV1_REFRESH_FRAME_CONTEXT_MASK) |
        ((((av1->frame_type == MMLIB_DEC_AV1_FRAME_TYPE_INTRA_ONLY) ? 1 : 0) << FRAME_HDR_INFO_AV1_INTRA_ONLY_SHIFT) & FRAME_HDR_INFO_AV1_INTRA_ONLY_MASK) |
        ((av1->pic_flags.allow_intrabc << FRAME_HDR_INFO_AV1_ALLOW_INTRABC_SHIFT) & FRAME_HDR_INFO_AV1_ALLOW_INTRABC_MASK) |
        ((av1->pic_flags.allow_high_precision_mv << FRAME_HDR_INFO_AV1_ALLOW_HIGH_PRECISION_MV_SHIFT) & FRAME_HDR_INFO_AV1_ALLOW_HIGH_PRECISION_MV_MASK) |
        ((av1->color_config_flags.mono_chrome << FRAME_HDR_INFO_AV1_MONOCHROME_SHIFT) & FRAME_HDR_INFO_AV1_MONOCHROME_MASK) |
        ((av1->pic_flags.skip_mode_present << FRAME_HDR_INFO_AV1_SKIP_MODE_FLAG_SHIFT) & FRAME_HDR_INFO_AV1_SKIP_MODE_FLAG_MASK) |
        ((((av1->quantization.qm_y == 0xFF) ? 0 : 1) << FRAME_HDR_INFO_AV1_USING_QMATRIX_SHIFT) & FRAME_HDR_INFO_AV1_USING_QMATRIX_MASK) |
        ((av1->pic_flags.enable_filter_intra << FRAME_HDR_INFO_AV1_ENABLE_FILTER_INTRA_SHIFT) & FRAME_HDR_INFO_AV1_ENABLE_FILTER_INTRA_MASK) |
        ((av1->pic_flags.enable_intra_edge_filter << FRAME_HDR_INFO_AV1_ENABLE_INTRA_EDGE_FILTER_SHIFT) & FRAME_HDR_INFO_AV1_ENABLE_INTRA_EDGE_FILTER_MASK) |
        ((av1->pic_flags.enable_interintra_compound << FRAME_HDR_INFO_AV1_ENABLE_INTERINTRA_COMPOUND_SHIFT) & FRAME_HDR_INFO_AV1_ENABLE_INTERINTRA_COMPOUND_MASK) |
        ((av1->pic_flags.enable_masked_compound << FRAME_HDR_INFO_AV1_ENABLE_MASKED_COMPOUND_SHIFT) & FRAME_HDR_INFO_AV1_ENABLE_MASKED_COMPOUND_MASK) |
        ((av1->pic_flags.allow_warped_motion << FRAME_HDR_INFO_AV1_ALLOW_WARPED_MOTION_SHIFT) & FRAME_HDR_INFO_AV1_ALLOW_WARPED_MOTION_MASK) |
        ((av1->pic_flags.enable_dual_filter << FRAME_HDR_INFO_AV1_ENABLE_DUAL_FILTER_SHIFT) & FRAME_HDR_INFO_AV1_ENABLE_DUAL_FILTER_MASK) |
        ((((av1->order_hint_bits == 0) ? 0 : 1) << FRAME_HDR_INFO_AV1_ENABLE_ORDER_HINT_SHIFT) & FRAME_HDR_INFO_AV1_ENABLE_ORDER_HINT_MASK) |
        ((av1->pic_flags.enable_jnt_comp << FRAME_HDR_INFO_AV1_ENABLE_JNT_COMP_SHIFT) & FRAME_HDR_INFO_AV1_ENABLE_JNT_COMP_MASK) |
        ((av1->pic_flags.use_ref_frame_mvs << FRAME_HDR_INFO_AV1_ALLOW_REF_FRAME_MVS_SHIFT) & FRAME_HDR_INFO_AV1_ALLOW_REF_FRAME_MVS_MASK) |
        ((av1->pic_flags.allow_screen_content_tools << FRAME_HDR_INFO_AV1_ALLOW_SCREEN_CONTENT_TOOLS_SHIFT) & FRAME_HDR_INFO_AV1_ALLOW_SCREEN_CONTENT_TOOLS_MASK) |
        ((av1->pic_flags.force_integer_mv << FRAME_HDR_INFO_AV1_CUR_FRAME_FORCE_INTEGER_MV_SHIFT) & FRAME_HDR_INFO_AV1_CUR_FRAME_FORCE_INTEGER_MV_MASK) |
        ((av1->loop_filter.loop_filter_flags.mode_ref_delta_enabled << FRAME_HDR_INFO_AV1_MODE_REF_DELTA_ENABLED_SHIFT) & FRAME_HDR_INFO_AV1_MODE_REF_DELTA_ENABLED_MASK) |
        ((av1->loop_filter.loop_filter_flags.mode_ref_delta_update << FRAME_HDR_INFO_AV1_MODE_REF_DELTA_UPDATE_SHIFT) & FRAME_HDR_INFO_AV1_MODE_REF_DELTA_UPDATE_MASK) |
        ((av1->quantization.flags.delta_q_present << FRAME_HDR_INFO_AV1_DELTA_Q_PRESENT_FLAG_SHIFT) & FRAME_HDR_INFO_AV1_DELTA_Q_PRESENT_FLAG_MASK) |
        ((av1->loop_filter.loop_filter_flags.delta_lf_present << FRAME_HDR_INFO_AV1_DELTA_LF_PRESENT_FLAG_SHIFT) & FRAME_HDR_INFO_AV1_DELTA_LF_PRESENT_FLAG_MASK) |
        ((av1->pic_flags.reduced_tx_set << FRAME_HDR_INFO_AV1_REDUCED_TX_SET_USED_SHIFT) & FRAME_HDR_INFO_AV1_REDUCED_TX_SET_USED_MASK) |
        ((av1->segmentation.flags.segmentation_enabled << FRAME_HDR_INFO_AV1_SEGMENTATION_ENABLED_SHIFT) & FRAME_HDR_INFO_AV1_SEGMENTATION_ENABLED_MASK) |
        ((av1->segmentation.flags.segmentation_update_map << FRAME_HDR_INFO_AV1_SEGMENTATION_UPDATE_MAP_SHIFT) & FRAME_HDR_INFO_AV1_SEGMENTATION_UPDATE_MAP_MASK) |
        ((av1->segmentation.flags.segmentation_temporal_update << FRAME_HDR_INFO_AV1_SEGMENTATION_TEMPORAL_UPDATE_SHIFT) & FRAME_HDR_INFO_AV1_SEGMENTATION_TEMPORAL_UPDATE_MASK) |
        ((av1->loop_filter.loop_filter_flags.delta_lf_multi << FRAME_HDR_INFO_AV1_DELTA_LF_MULTI_SHIFT) & FRAME_HDR_INFO_AV1_DELTA_LF_MULTI_MASK) |
        ((av1->pic_flags.is_motion_mode_switchable << FRAME_HDR_INFO_AV1_SWITCHABLE_SKIP_MODE_SHIFT) & FRAME_HDR_INFO_AV1_SWITCHABLE_SKIP_MODE_MASK) |
        ((((av1->pic_flags.ref_frame_update == 0) ? 1 : 0) << FRAME_HDR_INFO_AV1_SKIP_REFERENCE_UPDATE_SHIFT) & FRAME_HDR_INFO_AV1_SKIP_REFERENCE_UPDATE_MASK) |
        ((((av1->pic_flags.enable_ref_frame_mvs == 0) ? 1 : 0) << FRAME_HDR_INFO_AV1_DISABLE_REF_FRAME_MVS_SHIFT) & FRAME_HDR_INFO_AV1_DISABLE_REF_FRAME_MVS_MASK);

    // Fill in general fields
    pMsgBuf->decode.av1.frame_offset = av1->order_hints;
    pMsgBuf->decode.av1.profile = av1->seq_profile;
    pMsgBuf->decode.av1.is_annexb = 0;
    pMsgBuf->decode.av1.frame_type = av1->frame_type;
    pMsgBuf->decode.av1.primary_ref_frame = av1->primary_ref_frame;
    pMsgBuf->decode.av1.curr_pic_idx = av1->cur_id;
    pMsgBuf->decode.av1.sb_size = av1->pic_flags.use_128x128_superblock;
    pMsgBuf->decode.av1.interp_filter = av1->interp_filter;
    pMsgBuf->decode.av1.filter_level[0] = av1->loop_filter.loop_filter_level[0];
    pMsgBuf->decode.av1.filter_level[1] = av1->loop_filter.loop_filter_level[1];
    pMsgBuf->decode.av1.filter_level_u = av1->loop_filter.loop_filter_level[2];
    pMsgBuf->decode.av1.filter_level_v = av1->loop_filter.loop_filter_level[3];
    pMsgBuf->decode.av1.sharpness_level = av1->loop_filter.loop_filter_sharpness;
    memcpy(&pMsgBuf->decode.av1.ref_deltas[0], &av1->loop_filter.loop_filter_ref_deltas[0], sizeof(pMsgBuf->decode.av1.ref_deltas));
    memcpy(&pMsgBuf->decode.av1.mode_deltas[0], &av1->loop_filter.loop_filter_mode_deltas[0], sizeof(pMsgBuf->decode.av1.mode_deltas));
    pMsgBuf->decode.av1.base_qindex = av1->quantization.base_q_idx;
    pMsgBuf->decode.av1.y_dc_delta_q = av1->quantization.delta_q_y_dc;
    pMsgBuf->decode.av1.u_dc_delta_q = av1->quantization.delta_q_u_dc;
    pMsgBuf->decode.av1.v_dc_delta_q = av1->quantization.delta_q_v_dc;
    pMsgBuf->decode.av1.u_ac_delta_q = av1->quantization.delta_q_u_ac;
    pMsgBuf->decode.av1.v_ac_delta_q = av1->quantization.delta_q_v_ac;
    pMsgBuf->decode.av1.qm_y = av1->quantization.qm_y;
    pMsgBuf->decode.av1.qm_u = av1->quantization.qm_u;
    pMsgBuf->decode.av1.qm_v = av1->quantization.qm_v;
    pMsgBuf->decode.av1.delta_q_res = av1->quantization.delta_q_res;    // no need to shift for NVE HW
    pMsgBuf->decode.av1.delta_lf_res = av1->loop_filter.delta_lf_res;   // no need to shift for NVE HW
    pMsgBuf->decode.av1.tile_cols = av1->tile_info.tile_cols;
    pMsgBuf->decode.av1.tile_rows = av1->tile_info.tile_rows;
    pMsgBuf->decode.av1.tx_mode = av1->tx_mode;
    pMsgBuf->decode.av1.reference_mode = (av1->pic_flags.reference_select == 1) ? 2 : 0;
    if (av1->color_config_flags.mono_chrome) {
        pMsgBuf->decode.av1.chroma_format = 0; // mono-chrome
    } else if (av1->color_config_flags.subsampling_x == 0 && av1->color_config_flags.subsampling_y == 0) {
        pMsgBuf->decode.av1.chroma_format = 3; // 4:4:4
    } else if (av1->color_config_flags.subsampling_x == 1 && av1->color_config_flags.subsampling_y == 0) {
        pMsgBuf->decode.av1.chroma_format = 2; // 4:2:2
    } else {
        pMsgBuf->decode.av1.chroma_format = 1; // 4:2:0
    }
    pMsgBuf->decode.av1.tile_size_bytes = 0xFF;                   // No tile size support, unused
    pMsgBuf->decode.av1.context_update_tile_id = av1->tile_info.context_update_tile_id;

    for (uint32 i = 0; i < MMLIB_DEC_AV1_MAX_TILE_COLS + 1; i++)
    {
        pMsgBuf->decode.av1.tile_col_start_sb[i] = av1->tile_info.tile_col_start_sb[i];
    }

    for (uint32 i = 0; i < MMLIB_DEC_AV1_MAX_TILE_ROWS + 1; i++)
    {
        pMsgBuf->decode.av1.tile_row_start_sb[i] = av1->tile_info.tile_row_start_sb[i];
    }

    pMsgBuf->decode.av1.max_width = av1->max_width;
    pMsgBuf->decode.av1.max_height = av1->max_height;

    if (av1->pic_flags.use_superres)
    {
        pMsgBuf->decode.av1.width = (av1->width * 8 + av1->superres_denom / 2) / av1->superres_denom;
    }
    else
    {
        pMsgBuf->decode.av1.width = av1->width;
    }

    pMsgBuf->decode.av1.height = av1->height;
    pMsgBuf->decode.av1.superres_upscaled_width = av1->width;
    pMsgBuf->decode.av1.superres_scale_denominator = av1->superres_denom;
    pMsgBuf->decode.av1.order_hint_bits = av1->order_hint_bits;

    // Fill in reference frame information
    for (uint32 i = 0; i < MMLIB_DEC_AV1_NUM_REF_FRAMES; i++)
    {
        pMsgBuf->decode.av1.ref_frame_map[i] = av1->ref_frame_id_list[i];
        pMsgBuf->decode.av1.global_motion[i].wmtype = static_cast<transformation_type_e>(av1->global_motion.gm_type[i]);
        for (uint32 j = 0; j < MMLIB_DEC_AV1_GLOBAL_MOTION_PARAMS; j++)
        {
            pMsgBuf->decode.av1.global_motion[i].wmmat[j] = av1->global_motion.gm_params[i][j];
        }
    }

    for (uint32 i = 0; i < MMLIB_DEC_AV1_TOTAL_REFS_PER_FRAME; i++)
    {
        pMsgBuf->decode.av1.frame_refs[i] = av1->ref_frames[i].ref_id;
        pMsgBuf->decode.av1.ref_frame_sign_bias[i] = av1->ref_frames[i].ref_frame_sign_bias;
    }

    pMsgBuf->decode.av1.bit_depth_luma_minus8 = av1->bit_depth - 8;
    pMsgBuf->decode.av1.bit_depth_chroma_minus8 = av1->bit_depth - 8;
    pMsgBuf->decode.av1.preskip_segid = 0;
    pMsgBuf->decode.av1.seg_lossless_flag = 0;
    pMsgBuf->decode.av1.last_active_segid = 0;

    // Fill in segmentation information
    for (uint32 i = 0; i < MMLIB_DEC_AV1_MAX_SEGMENTS; i++)
    {
        int32 get_qindex = av1->quantization.base_q_idx;
        if (av1->segmentation.feature_mask[i] & 1)
        {
            int32 data = av1->segmentation.feature_data[i][0];
            int32 seg_qindex = av1->quantization.base_q_idx + data;
            get_qindex = (seg_qindex < 0) ? 0 : ((seg_qindex > 255) ? 255 : seg_qindex);
        }

        int32 qindex = av1->segmentation.flags.segmentation_enabled ? get_qindex : av1->quantization.base_q_idx;
        pMsgBuf->decode.av1.seg_lossless_flag |= (((qindex == 0) &&
            (av1->quantization.delta_q_y_dc == 0) &&
            (av1->quantization.delta_q_u_dc == 0) &&
            (av1->quantization.delta_q_v_dc == 0) &&
            (av1->quantization.delta_q_u_ac == 0) &&
            (av1->quantization.delta_q_v_ac == 0)) << i);

        pMsgBuf->decode.av1.feature_mask[i] = av1->segmentation.feature_mask[i];
        for (uint32 j = 0; j < MMLIB_DEC_AV1_SEG_LVL_MAX; j++)
        {
            pMsgBuf->decode.av1.feature_data[i][j] = av1->segmentation.feature_data[i][j];

            if (av1->segmentation.feature_mask[i] & (1 << j))
            {
                pMsgBuf->decode.av1.last_active_segid = i;
                if (j >= 5)
                {
                    pMsgBuf->decode.av1.preskip_segid = 1;
                }
            }
        }
    }

    // Fill in CDEF
    pMsgBuf->decode.av1.cdef_damping = av1->cdef.cdef_damping_minus3 + 3;
    pMsgBuf->decode.av1.cdef_bits = av1->cdef.cdef_bits;
    for (uint32 i = 0; i < MMLIB_DEC_AV1_MAX_CDEF_FILTER_STRENGTHS; i++)
    {
        pMsgBuf->decode.av1.cdef_strengths[i] = (av1->cdef.cdef_y_pri_strength[i] << 2) | (av1->cdef.cdef_y_sec_strength[i] & 0x3);
        pMsgBuf->decode.av1.cdef_uv_strengths[i] = (av1->cdef.cdef_uv_pri_strength[i] << 2) | (av1->cdef.cdef_uv_sec_strength[i] & 0x3);
    }

    for (uint32 i = 0; i < MMLIB_DEC_AV1_MAX_NUM_PLANES; i++)
    {
        pMsgBuf->decode.av1.frame_restoration_type[i] = av1->loop_restoration.frame_restoration_type[i];
        pMsgBuf->decode.av1.log2_restoration_unit_size_minus5[i] = av1->loop_restoration.log2_restoration_size_minus5[i];
    }

    if (av1->bit_depth > 8)
    {
        pMsgBuf->decode.av1.p010_mode = 1;
        pMsgBuf->decode.av1.msb_mode = 1;
    }
    else
    {
        pMsgBuf->decode.av1.p010_mode = 0;
        pMsgBuf->decode.av1.msb_mode = 0;
    }

    pMsgBuf->decode.av1.uncompressed_header_size = 0;

    // Fill in Tiles info
    for (uint32 i = 0; i < MMLIB_DEC_AV1_MAX_NUM_TILES; i++)
    {
        pMsgBuf->decode.av1.tile_info[i].offset = av1->tile_info.tile_offset[i];
        pMsgBuf->decode.av1.tile_info[i].size = av1->tile_info.tile_size[i];
    }

    // Fill in Film Grain info
    film_grain_params_t* fg = &pMsgBuf->decode.av1.film_grain;
    fg->apply_grain = av1->film_grain.flags.apply_grain;
    if (fg->apply_grain)
    {
        fg->random_seed = av1->film_grain.grain_seed;
        fg->grain_scale_shift = av1->film_grain.grain_scale_shift;
        fg->scaling_shift = av1->film_grain.grain_scaling_minus8 + 8;
        fg->chroma_scaling_from_luma = av1->film_grain.flags.chroma_scaling_from_luma;
        fg->num_y_points = av1->film_grain.num_y_points;
        fg->num_cb_points = av1->film_grain.num_cb_points;
        fg->num_cr_points = av1->film_grain.num_cr_points;
        fg->cb_mult = av1->film_grain.cb_mult;
        fg->cb_luma_mult = av1->film_grain.cb_luma_mult;
        fg->cb_offset = av1->film_grain.cb_offset;
        fg->cr_mult = av1->film_grain.cr_mult;
        fg->cr_luma_mult = av1->film_grain.cr_luma_mult;
        fg->cr_offset = av1->film_grain.cr_offset;
        fg->bit_depth_minus_8 = av1->bit_depth - 8;

        for (uint32 i = 0; i < fg->num_y_points; i++)
        {
            fg->scaling_points_y[i][0] = av1->film_grain.point_y_value[i];
            fg->scaling_points_y[i][1] = av1->film_grain.point_y_scaling[i];
        }
        for (uint32 i = 0; i < fg->num_cb_points; i++)
        {
            fg->scaling_points_cb[i][0] = av1->film_grain.point_cb_value[i];
            fg->scaling_points_cb[i][1] = av1->film_grain.point_cb_scaling[i];
        }
        for (uint32 i = 0; i < fg->num_cr_points; i++)
        {
            fg->scaling_points_cr[i][0] = av1->film_grain.point_cr_value[i];
            fg->scaling_points_cr[i][1] = av1->film_grain.point_cr_scaling[i];
        }

        fg->ar_coeff_lag = av1->film_grain.ar_coeff_lag;
        fg->ar_coeff_shift = av1->film_grain.ar_coeff_shift_minus6 + 6;

        for (uint32 i = 0; i < MMLIB_DEC_AV1_MAX_NUM_POS_LUMA; i++)
        {
            fg->ar_coeffs_y[i] = av1->film_grain.ar_coeffs_y_plus128[i] - 128;
        }

        for (uint32 i = 0; i < MMLIB_DEC_AV1_MAX_NUM_POS_CHROMA; i++)
        {
            fg->ar_coeffs_cb[i] = av1->film_grain.ar_coeffs_cb_plus128[i] - 128;
            fg->ar_coeffs_cr[i] = av1->film_grain.ar_coeffs_cr_plus128[i] - 128;
        }

        fg->clip_to_restricted_range = av1->film_grain.flags.clip_to_restricted_range;
        fg->overlap_flag = av1->film_grain.flags.overlap_flag;
    }

    m_frame_index = pMsgBuf->decode.av1.curr_pic_idx;

    return MMLIB_STATUS_OK;
}

/**************************************************************************************************************
*   MMlibNveDecoderAV1::build_aot_message
*   @brief
*       Build AOT message buffer for AV1
***************************************************************************************************************/
mmlib_status MMlibNveDecoderAV1::build_aot_message(
    const mmlib_dec_cmd_param& param,
    mmlib_dec_cmd_buffer& buffer,
    void* pMessage
)
{
    const mmlib_dec_av1* av1 = &param.video_codec_info.av1;

    return MMlibNveDecoder::build_aot_message(
        buffer, pMessage, av1->cur_id, av1->ref_frame_id_list, MMLIB_DEC_AV1_NUM_REF_FRAMES);
}
