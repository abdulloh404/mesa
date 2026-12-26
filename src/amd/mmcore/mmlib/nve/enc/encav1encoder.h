/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encav1encoder.h
* @brief header file for AV1 encoder
***************************************************************************************************
*/
#ifndef _ENCAV1ENCODER_H
#define _ENCAV1ENCODER_H

#include "enccommondefines.h"
#include "mmlib_encode.h"

namespace MMLibNVE
{

class EncAv1Config;
class EncAv1HeaderEncoder;
class EncCommandPacker;

class EncAv1Encoder : public BaseClass
{
public:
    // default constructor
    EncAv1Encoder(EncUtilClientSettings* pClientSettings, EncAv1Config* pAv1Config);

    // destructor
    virtual ~EncAv1Encoder();

    virtual mmlib_status    Initialize(const mmlib_enc_av1_create_encoder_input* pInput, mmlib_enc_av1_create_encoder_output* pOutput);

    mmlib_status            AddRateQualityControlIb(const mmlib_enc_rate_quality_control_config* pRateQualityConfig, uint32 maxNumTemporalLayers);
    mmlib_status            BuildRateQualityInitCommand(const mmlib_enc_av1_build_rate_quality_init_command_input* pInput, mmlib_enc_av1_build_rate_quality_init_command_output* pOutput);
    mmlib_status            BuildEncodeCommand(EncAv1HeaderEncoder* pHeaderEncoder, const mmlib_enc_av1_build_encode_command_input* pEncodeParams, mmlib_enc_av1_build_encode_command_output* pOutput);

    static mmlib_status     InitializeFeedbackBuffer(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 numFeedbackSlots);

    static mmlib_status     ReadFeedback(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 feedbackSlotIndex, FeedbackInfo* pFeedbackInfo, uint32 numFeedbackSlots, uint32 feedbackSlotSize);

    static mmlib_status     ReadFeedbackWriteIndex(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 numFeedbackSlots, uint32* pWriteIndex);

protected:
    bool                                    GetSkipModePresent(const mmlib_enc_av1_build_encode_command_input* pInput) const;
    void                                    GetHwReferenceFrames(const mmlib_enc_av1_build_encode_command_input* pInput, uint32* pHwReferenceFrames) const;

    static constexpr uint32                 MaxOrderHintBits = 8;                           ///< order_hint_bits_minus_1 is f(3)

    const EncAv1Config*                     m_pAv1Config;                                   ///< pointer to EncAv1Config object
    mmlib_enc_av1_session_context_param     m_sessionContextParams;
    EncCommandPacker*                       m_pCommandPacker;
};

} // End of namespace MMLibNVE

#endif // _ENCAV1ENCODER_H
