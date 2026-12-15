/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enccommandpacker.cpp
* @brief Contains the implementation for EncCommandPacker class and related helper classes.
***************************************************************************************************
*/

#include "encutility.h"
#include "enccommandpacker.h"
#include "encnvecommandpacker.h"
#include "encconfig.h"

using namespace MMLibNVE;

/**
***************************************************************************************************
*   EncCommandPacker::EncCommandPacker
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncCommandPacker::EncCommandPacker(
    EncUtilClientSettings*                pClientSettings,
    CodecType                             codecType,                   ///< Codec type
    const mmlib_enc_additional_feedback*  pAdditionalFeedback          ///< [in] additional feedback
)
    :
    EncCommandBuilder(pClientSettings, MaxEncodeCommandSizeInDwords, MaxNumEncodeCommandPatchEntries),
    m_codecType(codecType),
    m_additionalFeedback(*pAdditionalFeedback)
{
}


/**
***************************************************************************************************
*   EncCommandPacker::~EncCommandPacker
*
*   @brief
*       Destrutor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncCommandPacker::~EncCommandPacker()
{

}

/**
***************************************************************************************************
*   EncCommandPacker::SelectAv1HwReferenceFrames
*
*   @brief
*       Select the AV1 references programmed to firmware. Entry 0 is the primary reference frame
*       if it is valid; otherwise the first valid reference. Entry 1 is another valid reference.
*       Unused entries are set to Av1InvalidHwReferenceFrame.
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncCommandPacker::SelectAv1HwReferenceFrames(
    EncUtilClientSettings*          pClientSettings,        ///< [in]  client settings (for logging)
    const uint32*                   pReferenceFrameIndex,   ///< [in]  reference frame storage index per reference (LAST, LAST2...)
    mmlib_enc_av1_reference_frame   primaryReferenceFrame,  ///< [in]  primary reference frame
    uint32*                         pHwReferenceFrames      ///< [out] Av1NumHwReferenceFrames entries
)
{
    bool ref1Found = false;
    bool ref2Found = false;
    pHwReferenceFrames[0] = Av1InvalidHwReferenceFrame;
    pHwReferenceFrames[1] = Av1InvalidHwReferenceFrame;
    for (uint32 i = 0; i < static_cast<uint32>(Av1ReferenceFrame::Max); i++)
    {
        if (pReferenceFrameIndex[i] != InvalidReconstructedPictureIndex)
        {
            if (primaryReferenceFrame != MMLIB_ENC_AV1_REFERENCE_FRAME_INVALID)
            {
                if (i == static_cast<uint32>(primaryReferenceFrame))
                {
                    pHwReferenceFrames[0] = static_cast<uint32>(primaryReferenceFrame);
                    ref1Found = true;
                }
                else
                {
                    pHwReferenceFrames[1] = i;
                    ref2Found = true;
                }
                if (ref1Found && ref2Found)
                {
                    break;
                }
            }
            else
            {
                if (!ref1Found)
                {
                    pHwReferenceFrames[0] = i;
                    ref1Found = true;
                }
                else
                {
                    pHwReferenceFrames[1] = i;
                    ref2Found = true;
                }
                if (ref1Found && ref2Found)
                {
                    break;
                }
            }
        }
    }
    GLOBAL_ASSERT_MESSAGE(pClientSettings, ref1Found || !ref2Found,
                          L"EncCommandPacker::SelectAv1HwReferenceFrames(): Primary reference frame is not found, but 2nd reference is found.");
}

/**
***************************************************************************************************
*   EncCommandPacker::InitializeFeedbackBuffer
*
*   @brief
*       Initialize the feedback buffer (static method with hardware routing)
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncCommandPacker::InitializeFeedbackBuffer(
    const mmlib_hw_info* pHwInfo,
    void*                pFeedbackBuffer,
    uint32               numFeedbackSlots)
{
    EncConfig::HWCapType hwCapType = EncConfig::CalcHWCapType(
        pHwInfo->asic_revision_id,
        pHwInfo->asic_device_id,
        pHwInfo->nve_hw_info.hardware_major_version,
        pHwInfo->nve_hw_info.hardware_minor_version);

    switch (hwCapType)
    {
    case EncConfig::HWCapTypes_NVE:
        EncNveCommandPacker::InitializeFeedbackBuffer(pFeedbackBuffer, numFeedbackSlots);
        break;
    default:
        break;
    }
}

/**
***************************************************************************************************
*   EncCommandPacker::ReadFeedbackWriteIndex
*
*   @brief
*       Read the feedback write index (static method with hardware routing)
*
*   @return
*       Feedback write index
*
***************************************************************************************************
*/
uint32 EncCommandPacker::ReadFeedbackWriteIndex(
    const mmlib_hw_info* pHwInfo,
    void*                pFeedbackBuffer,
    uint32               numFeedbackSlots)
{
    EncConfig::HWCapType hwCapType = EncConfig::CalcHWCapType(
        pHwInfo->asic_revision_id,
        pHwInfo->asic_device_id,
        pHwInfo->nve_hw_info.hardware_major_version,
        pHwInfo->nve_hw_info.hardware_minor_version);

    uint32 writeIndex = 0;

    switch (hwCapType)
    {
    case EncConfig::HWCapTypes_NVE:
        writeIndex = EncNveCommandPacker::ReadFeedbackWriteIndex(pFeedbackBuffer, numFeedbackSlots);
        break;
    default:
        break;
    }

    return writeIndex;
}

/**
***************************************************************************************************
*   EncCommandPacker::ReadFeedback
*
*   @brief
*       Read feedback from the feedback buffer (static method with hardware routing)
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncCommandPacker::ReadFeedback(
    const mmlib_hw_info* pHwInfo,
    void*                pFeedbackBuffer,
    uint32               feedbackSlotIndex,
    FeedbackInfo*        pFeedbackInfo,
    uint32               numFeedbackSlots,
    uint32               feedbackSlotSize)
{
    EncConfig::HWCapType hwCapType = EncConfig::CalcHWCapType(
        pHwInfo->asic_revision_id,
        pHwInfo->asic_device_id,
        pHwInfo->nve_hw_info.hardware_major_version,
        pHwInfo->nve_hw_info.hardware_minor_version);

    switch (hwCapType)
    {
    case EncConfig::HWCapTypes_NVE:
        EncNveCommandPacker::ReadFeedback(pFeedbackBuffer, feedbackSlotIndex, pFeedbackInfo, numFeedbackSlots, feedbackSlotSize);
        break;
    default:
        break;
    }
}
