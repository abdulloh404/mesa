/*
 * SPDX-License-Identifier: MIT
 */

#include <string.h>
#include <stdint.h>

#include "nve_jpeg.h"
#include "mmlib_nve_helper.h"
#include "nveDecoderFwTypes.h"

using namespace NveFirmware;
using namespace Nve;

enum class JpegChromaMode
{
    Jpeg400 = 0,
    Jpeg420 = 1,
    Jpeg422 = 2,
    Jpeg444 = 3,
};

/**************************************************************************************************************
*
***************************************************************************************************************/
MMlibNveJpegDecoder::MMlibNveJpegDecoder(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param)
    : MMlibNveDecoder(pEngine, param)
{
}

/**************************************************************************************************************
*   MMlibNveJpegDecoder::build_decode_message
*   @brief
*       Build decode message buffer for JPEG
***************************************************************************************************************/
mmlib_status MMlibNveJpegDecoder::build_decode_message(
    const mmlib_dec_cmd_param& param,
    void* pMessage
)
{
    uvd_msg_t* pMsgBuf = reinterpret_cast<uvd_msg_t*>(pMessage);

    pMsgBuf->decode.height_in_samples = param.decode_extent.height;
    pMsgBuf->decode.width_in_samples = param.decode_extent.width;

    pMsgBuf->decode.jpeg.lossless = param.video_codec_info.mjpeg.flags.lossless;
    pMsgBuf->decode.jpeg.bit_depth = m_param.max_bit_depth;

    if(m_param.sub_sample == MMLIB_YUV_400)
    {
        pMsgBuf->decode.jpeg.chroma_mode = static_cast<unsigned char>(JpegChromaMode::Jpeg400);
    }
    else if (m_param.sub_sample == MMLIB_YUV_420 )
    {
        pMsgBuf->decode.jpeg.chroma_mode = static_cast<unsigned char>(JpegChromaMode::Jpeg420);
    }
    else if (m_param.sub_sample == MMLIB_YUV_422)
    {
        pMsgBuf->decode.jpeg.chroma_mode = static_cast<unsigned char>(JpegChromaMode::Jpeg422);
    }
    else if (m_param.sub_sample == MMLIB_YUV_444)
    {
        pMsgBuf->decode.jpeg.chroma_mode = static_cast<unsigned char>(JpegChromaMode::Jpeg444);
    }

    int num_comp = param.video_codec_info.mjpeg.num_components;
    if ((num_comp != 1) && (num_comp != 3))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    pMsgBuf->decode.jpeg.luma_hi = param.video_codec_info.mjpeg.h_sampling_factor[0];
    pMsgBuf->decode.jpeg.luma_vi = param.video_codec_info.mjpeg.v_sampling_factor[0];
	pMsgBuf->decode.jpeg.quant_tab_selectY = param.video_codec_info.mjpeg.quant_table_index[0];

    for (int i = 1; i < num_comp; ++i)
    {
        pMsgBuf->decode.jpeg.chroma_hi = param.video_codec_info.mjpeg.h_sampling_factor[i];
        pMsgBuf->decode.jpeg.chroma_vi = param.video_codec_info.mjpeg.v_sampling_factor[i];
        pMsgBuf->decode.jpeg.quant_tab_selectC[i - 1] = param.video_codec_info.mjpeg.quant_table_index[i];
    }
    return MMLIB_STATUS_OK;
}
