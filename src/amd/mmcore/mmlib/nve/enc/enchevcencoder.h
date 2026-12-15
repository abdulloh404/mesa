/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enchevcencoder.h
* @brief header file for HEVC encoder
***************************************************************************************************
*/
#ifndef _ENCHEVCENCODER_H
#define _ENCHEVCENCODER_H

#include "enccommondefines.h"
#include "mmlib_encode.h"

namespace MMLibNVE
{

class EncHevcConfig;
class EncHevcHeaderEncoder;
class EncCommandPacker;

class EncHevcEncoder : public BaseClass
{
public:
    static const uint32 MaxL0ReferencePictures = 2;
    static const uint32 MaxL1ReferencePictures = 1;
    static const uint32 MaxL0L1ReferencePictures = 2;

    struct OutputHeaderFlags
    {
        bool                               aud;
        bool                               vps;
        bool                               sps;
        bool                               pps;
    };

    // default constructor
    EncHevcEncoder(EncUtilClientSettings* pClientSettings, EncHevcConfig* pHevcConfig);

    // destructor
    virtual ~EncHevcEncoder();

    virtual mmlib_status    Initialize(const mmlib_enc_hevc_create_encoder_input* pInput, mmlib_enc_hevc_create_encoder_output* pOutput);

    static mmlib_status     InitializeFeedbackBuffer(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 numFeedbackSlots);
    static mmlib_status     ReadFeedbackWriteIndex(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 numFeedbackSlots, uint32* pWriteIndex);
    static mmlib_status     ReadFeedback(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 feedbackSlotIndex, FeedbackInfo* feedbackInfo, uint32 numFeedbackSlots, uint32 feedbackSlotSize);

    mmlib_status            AddRateQualityControlIb(const mmlib_enc_rate_quality_control_config* pRateQualityConfig, uint32 maxNumTemporalLayers);
    mmlib_status            BuildRateQualityInitCommand(const mmlib_enc_hevc_build_rate_quality_init_command_input* pInput, mmlib_enc_hevc_build_rate_quality_init_command_output* pOutput);
    mmlib_status            BuildEncodeCommand(EncHevcHeaderEncoder* pHeaderEncoder, const mmlib_enc_hevc_build_encode_command_input* pInput, mmlib_enc_hevc_build_encode_command_output* pOutput);

protected:
    const EncHevcConfig*                    m_pHevcConfig;                                  ///< pointer to EncHevcConfig object
    mmlib_enc_hevc_session_context_param    m_sessionContextParams;
    EncCommandPacker*                       m_pCommandPacker;
};

} // End of namespace MMLibNVE

#endif // _ENCHEVCENCODER_H
