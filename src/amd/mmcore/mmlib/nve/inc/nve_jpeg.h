/*
 * SPDX-License-Identifier: MIT
 */

// This is the interface defines for nve decoder

#pragma once

#include "mmlib_nve_jpeg.h"
#include "nve_dec.h"

// =====================================================================================================================
// MMlibNveJpeg - NVE JPEG decoder class
// =====================================================================================================================
class MMlibNveJpegDecoder : public MMlibNveDecoder
{
public:
    MMlibNveJpegDecoder(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param);

    virtual mmlib_status build_decode_message(
        const mmlib_dec_cmd_param& param,
        void* pMessage
    );

    virtual mmlib_status build_aot_message(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        void* pMessage
    )
    {
        // For JPEG decode, we only support the single frame decode, not dpb AOT message.
        return MMLIB_STATUS_UNSUPPORTED;
    }

private:
};
