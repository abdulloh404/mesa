/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encavcconfig.cpp
* @brief Implementation for AVC Configuration
***************************************************************************************************
*/
#include "encutility.h"
#include "encavcconfig.h"
#include "encavcencoder.h"
using namespace MMLibNVE;

#define MAX_SUPPORTED_AVC_LEVEL                         MMLIB_ENC_AVC_LEVEL_6_0

#define SUPPORTED_AVC_PROFILES                          (MMLIB_ENC_AVC_PROFILE_BASELINE | \
                                                         MMLIB_ENC_AVC_PROFILE_MAIN | \
                                                         MMLIB_ENC_AVC_PROFILE_HIGH | \
                                                         MMLIB_ENC_AVC_PROFILE_HIGH_10 | \
                                                         MMLIB_ENC_AVC_PROFILE_HIGH_444)

#define MB_4K_60                                        (((3840 * 2160) / (16 * 16)) * 60)

#define AVC_NVE_MAX_PICTURE_WIDTH                       4096
#define AVC_NVE_MAX_PICTURE_HEIGHT                      4096
#define AVC_NVE_MIN_PICTURE_WIDTH                       128
#define AVC_NVE_MIN_PICTURE_HEIGHT                      96

#define AVC_NVE_PICTURE_WIDTH_ALIGNMENT                 8
#define AVC_NVE_PICTURE_HEIGHT_ALIGNMENT                8

/*
const EncAvcConfig::AvcHWCaps EncAvcConfig::AvcHWCapsTable[] =
{
    ///< NVE
    {
    },
};
*/

/**
***************************************************************************************************
*   EncAvcConfig::EncAvcConfig
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAvcConfig::EncAvcConfig(
    EncUtilClientSettings* pClientSettings,
    uint32                 asicFamilyId,
    uint32                 asicRevisionId,
    uint32                 asicDeviceId,
    uint32                 hardwareMajorVersion,
    uint32                 hardwareMinorVersion,
    uint32                 hardwareRevision,
    uint32                 firmwareVersion
)
    :
    EncConfig(pClientSettings, asicFamilyId, asicRevisionId, asicDeviceId, hardwareMajorVersion, hardwareMinorVersion, hardwareRevision, firmwareVersion, CodecType::CodecType_AVC)
{
    CalcCapsTableIdx();
}


/**
***************************************************************************************************
*   EncAvcConfig::~EncAvcConfig
*
*   @brief
*       Destructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAvcConfig::~EncAvcConfig()
{
}

/**
***************************************************************************************************
*   EncAvcConfig::CalcCapsTableIdx
*
*   @brief
*       Convert HWCapType into HWCapsTable index.
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAvcConfig::CalcCapsTableIdx()
{
    switch (m_hwCapType)
    {
    case HWCapTypes_NVE:
        m_avcCapTableIndex = 0;
        break;
    default:
        m_avcCapTableIndex = INVALID_CAPS_INDEX;
        break;
    }
}

/**
***************************************************************************************************
*   EncAvcConfig::CreateEncoder
*
*   @brief
*       Creates AVC Encoder
*
*   @return
*       mmlib_status and CreateEncoderOutput
*
***************************************************************************************************
*/
mmlib_status EncAvcConfig::CreateEncoder(
    const mmlib_enc_avc_create_encoder_input* pCreateEncoderInput, ///< [in] pointer to create encoder input struct
    mmlib_enc_avc_create_encoder_output*      pCreateEncoderOutput ///< [out] pointer to create encoder output struct
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    EncAvcEncoder* pEncoder = NEW(EncAvcEncoder)(m_pClientSettings, this);
    if (pEncoder == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::CreateEncoder(): Out of memory when creating EncAvcEncoder.");
        status = MMLIB_STATUS_OUT_OF_MEM;
    }

    if (status == MMLIB_STATUS_OK)
    {
        status = pEncoder->Initialize(pCreateEncoderInput, pCreateEncoderOutput);
        if (status != MMLIB_STATUS_OK)
        {
            DELETE(EncAvcEncoder, pEncoder);
        }
    }

    return status;
}

/**
***************************************************************************************************
*   EncAvcConfig::DestroyEncoder
*
*   @brief
*       Destroys AVC Encoder
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcConfig::DestroyEncoder(
    mmlib_handle hEncoder    ///< [in] handle to encoder object
)
{
    mmlib_status status = MMLIB_STATUS_INVALID_PARAM;
    EncAvcEncoder* pEncoder = static_cast<EncAvcEncoder*>(hEncoder);
    if (pEncoder)
    {
        status = MMLIB_STATUS_OK;
        DELETE(EncAvcEncoder, pEncoder);
    }
    return status;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetMinPictureWidth
*
*   @brief
*       Gets the min picture width
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetMinPictureWidth() const
{
    uint32 minPictureWidth = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        minPictureWidth = AVC_NVE_MIN_PICTURE_WIDTH;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetMinPictureWidth(): Unknown Hardware!");
    }
    return minPictureWidth;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetMinPictureHeight
*
*   @brief
*       Gets the min picture height
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetMinPictureHeight() const
{
    uint32 minPictureHeight = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        minPictureHeight = AVC_NVE_MIN_PICTURE_HEIGHT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetMinPictureHeight(): Unknown Hardware!");
    }
    return minPictureHeight;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetMaxPictureWidth
*
*   @brief
*       Gets the max picture width
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetMaxPictureWidth() const
{
    uint32 maxPictureWidth = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxPictureWidth = AVC_NVE_MAX_PICTURE_WIDTH;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetMaxPictureWidth(): Unknown Hardware!");
    }
    return maxPictureWidth;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetMaxPictureHeight
*
*   @brief
*       Gets the max picture height
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetMaxPictureHeight() const
{
    uint32 maxPictureHeight = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxPictureHeight = AVC_NVE_MAX_PICTURE_HEIGHT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetMaxPictureHeight(): Unknown Hardware!");
    }
    return maxPictureHeight;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetPictureWidthAlignment
*
*   @brief
*       Gets the width alignment factor
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetPictureWidthAlignment() const
{
    return AVC_NVE_PICTURE_WIDTH_ALIGNMENT;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetPictureHeightAlignment
*
*   @brief
*       Gets the height alignment factor
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetPictureHeightAlignment() const
{
    return AVC_NVE_PICTURE_HEIGHT_ALIGNMENT;
}

/**
***************************************************************************************************
*   EncAvcConfig::IsSliceOutputSupported
*
*   @brief
*       checks whether slice output is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAvcConfig::IsSliceOutputSupported() const
{
    bool supportSliceOutput = false;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportSliceOutput = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::IsSliceOutputSupported(): Unknown Hardware!");
    }
    return supportSliceOutput;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetMaxMbThroughput
*
*   @brief
*       Gets the throughput in terms of Max MBs
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetMaxMbThroughput() const
{
    uint32 maxMbThoughput = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxMbThoughput = MB_4K_60;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetMaxMbThroughput(): Unknown Hardware!");
    }
    return maxMbThoughput;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetSupportedProfiles
*
*   @brief
*       Gets bitmap of all supported profiles (mmlib_enc_avc_profile flags)
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetSupportedProfiles() const
{
    uint32 supportedProfiles = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedProfiles = SUPPORTED_AVC_PROFILES;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetSupportedProfiles(): Unknown Hardware!");
    }
    return supportedProfiles;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetMaxSupportedLevel
*
*   @brief
*       Gets max supported level
*
*   @return
*       mmlib_enc_avc_level
*
***************************************************************************************************
*/
mmlib_enc_avc_level EncAvcConfig::GetMaxSupportedLevel() const
{
    mmlib_enc_avc_level maxLevel = MMLIB_ENC_AVC_LEVEL_1_0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxLevel = MAX_SUPPORTED_AVC_LEVEL;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetSupportedLevels(): Unknown Hardware!");
    }
    return maxLevel;
}

/**
***************************************************************************************************
*   EncAvcConfig::IsTransform8x8ModeSupportedInCabac
*
*   @brief
*       checks whether transform_8x8 is supported in CABAC
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAvcConfig::IsTransform8x8ModeSupportedInCabac() const
{
    bool supportTransform8x8ModeInCabac = false;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportTransform8x8ModeInCabac = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::IsTransform8x8ModeSupportedInCabac(): Unknown Hardware!");
    }
    return supportTransform8x8ModeInCabac;
}

/**
***************************************************************************************************
*   EncAvcConfig::IsTransform8x8ModeSupportedInCavlc
*
*   @brief
*       checks whether transform_8x8 is supported in CAVLC
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAvcConfig::IsTransform8x8ModeSupportedInCavlc() const
{
    bool supportTransform8x8ModeInCavlc = false;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportTransform8x8ModeInCavlc = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::IsTransform8x8ModeSupportedInCavlc(): Unknown Hardware!");
    }
    return supportTransform8x8ModeInCavlc;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetMaxNumL0ReferencesPPicture
*
*   @brief
*       Gets the max number of L0 references for P picture
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetMaxNumL0ReferencesPPicture() const
{
    uint32 num = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        num = 2;
    }
    return num;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetMaxNumL0ReferencesBPicture
*
*   @brief
*       Gets the max number of L0 references for B picture
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetMaxNumL0ReferencesBPicture() const
{
    uint32 num = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        num = 1;
    }
    return num;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetMaxNumL1References
*
*   @brief
*       Gets the max number of L1 references
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetMaxNumL1References() const
{
    uint32 num = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        num = 1;
    }
    return num;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetSupportedSliceControlModes
*
*   @brief
*       Gets the bitmap of all supported modes of enum H264SliceControlMode.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetSupportedSliceControlModes() const
{
    uint32 supportedSliceControlModes = 0;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedSliceControlModes = MMLIB_ENC_AVC_SLICE_CONTROL_MODE_VARIABLE_MB;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetSupportedSliceControlModes(): Unknown Hardware!");
    }
    return supportedSliceControlModes;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetSupportedSubregionLayoutModes
*
*   @brief
*       Gets the bitmap of all supported modes of enum mmlib_enc_subregion_layout_mode.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetSupportedSubregionLayoutModes() const
{
    uint32 supportedSubrefionLayoutModes = 0;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedSubrefionLayoutModes = static_cast<uint32>(MMLIB_ENC_SUBREGION_LAYOUT_MODE_FULL_FRAME) |
                                        static_cast<uint32>(MMLIB_ENC_SUBREGION_LAYOUT_MODE_UNIFORM_PARTITIONING_ROWS_PER_SUBREGION) |
                                        static_cast<uint32>(MMLIB_ENC_SUBREGION_LAYOUT_MODE_UNIFORM_PARTITIONING_SUBREGIONS_PER_FRAME);
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetSupportedSubregionLayoutModes(): Unknown Hardware!");
    }
    return supportedSubrefionLayoutModes;
}

/**
***************************************************************************************************
*   EncAvcConfig::GetSupportedDirectModes
*
*   @brief
*       Get the bitmap of supported direct modes of enum AvcDirectMode.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcConfig::GetSupportedDirectModes() const
{
    uint32 supportedDirectModes = 0;
    if (m_avcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedDirectModes = static_cast<uint32>(MMLIB_ENC_AVC_DIRECT_MODE_SPATIAL) |
                               static_cast<uint32>(MMLIB_ENC_AVC_DIRECT_MODE_TEMPORAL);
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAvcConfig::GetSupportedDirectModes(): Unknown Hardware!");
    }
    return supportedDirectModes;
}
