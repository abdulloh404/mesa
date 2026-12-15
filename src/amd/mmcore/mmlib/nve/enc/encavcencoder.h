/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encavcencoder.h
* @brief header file for AVC encoder
***************************************************************************************************
*/
#ifndef _ENCAVCENCODER_H
#define _ENCAVCENCODER_H

#include "enccommondefines.h"
#include "mmlib_encode.h"

namespace MMLibNVE
{

class EncAvcConfig;
class EncAvcHeaderEncoder;
class EncCommandPacker;

class EncAvcEncoder : public BaseClass
{
public:
    static const uint32 MaxL0ReferencePictures = 2;
    static const uint32 MaxL1ReferencePictures = 1;

    static uint32 ConvertAvcProfileToIdc(AvcProfile profile);

    // default constructor
    EncAvcEncoder(EncUtilClientSettings* pClientSettings, EncAvcConfig* pAvcConfigs);

    // destructor
    virtual ~EncAvcEncoder();

    virtual mmlib_status    Initialize(const mmlib_enc_avc_create_encoder_input* pInput, mmlib_enc_avc_create_encoder_output* pOutput);

    static mmlib_status     InitializeFeedbackBuffer(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 numFeedbackSlots);
    static mmlib_status     ReadFeedbackWriteIndex(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 numFeedbackSlots, uint32* pWriteIndex);
    static mmlib_status     ReadFeedback(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 feedbackSlotIndex, FeedbackInfo* feedbackInfo, uint32 numFeedbackSlots, uint32 feedbackSlotSize);

    mmlib_status            AddRateQualityControlIb(const mmlib_enc_rate_quality_control_config* pRateQualityConfig, uint32 maxNumTemporalLayers);
    mmlib_status            BuildRateQualityInitCommand(const mmlib_enc_avc_build_rate_quality_init_command_input* pInput, mmlib_enc_avc_build_rate_quality_init_command_output* pOutput);
    mmlib_status            BuildEncodeCommand(EncAvcHeaderEncoder* pHeaderEncoder, const mmlib_enc_avc_build_encode_command_input* pInput, mmlib_enc_avc_build_encode_command_output* pOutput);

protected:
    const EncAvcConfig*                     m_pAvcConfig;                                   ///< pointer to EncAvcConfig object
    mmlib_enc_avc_session_context_param     m_sessionContextParams;
    EncCommandPacker*                       m_pCommandPacker;
};

} // End of namespace MMLibNVE

#endif // _ENCAVCENCODER_H
