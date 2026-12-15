/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enchevcconfig.cpp
* @brief implementation for HEVC Configuration
***************************************************************************************************
*/

#include "encutility.h"
#include "enchevcconfig.h"
#include "enchevcencoder.h"
using namespace MMLibNVE;

#define SUPPORTED_HEVC_PROFILES                             (MMLIB_ENC_HEVC_PROFILE_MAIN | \
                                                             MMLIB_ENC_HEVC_PROFILE_MAIN_10 | \
                                                             MMLIB_ENC_HEVC_PROFILE_MAIN_444 | \
                                                             MMLIB_ENC_HEVC_PROFILE_MAIN_444_10)

#define SUPPORTED_HEVC_TIERS                                ((1u << MMLIB_ENC_HEVC_TIER_MAIN) | \
                                                             (1u << MMLIB_ENC_HEVC_TIER_HIGH))

#define MAX_SUPPORTED_HEVC_LEVEL                            MMLIB_ENC_HEVC_LEVEL_6_2

#define  MB_4K_60                                           (((3840 * 2160) / (16 * 16)) * 60)

#define HEVC_NVE_MAX_PICTURE_WIDTH                          4096
#define HEVC_NVE_MAX_PICTURE_HEIGHT                         4096
#define HEVC_NVE_MIN_PICTURE_WIDTH                          256
#define HEVC_NVE_MIN_PICTURE_HEIGHT                         128
#define HEVC_NVE_PICTURE_WIDTH_ALIGNMENT                    8
#define HEVC_NVE_PICTURE_HEIGHT_ALIGNMENT                   8


/*const EncHevcConfig::HWCaps EncHevcConfig::HevcHWCapsTable[] =
{
    ///< NVE
    {
    },
};
*/

/**
***************************************************************************************************
*   EncHevcConfig::EncHevcConfig
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncHevcConfig::EncHevcConfig(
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
    EncConfig(pClientSettings, asicFamilyId, asicRevisionId, asicDeviceId, hardwareMajorVersion, hardwareMinorVersion, hardwareRevision, firmwareVersion, CodecType::CodecType_HEVC)
{
    CalcCapsTableIdx();
}


/**
***************************************************************************************************
*   EncHevcConfig::~EncHevcConfig
*
*   @brief
*       Destructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncHevcConfig::~EncHevcConfig()
{
}

/**
***************************************************************************************************
*   EncHevcConfig::CalcCapsTableIdx
*
*   @brief
*       Convert HWCapType into HWCapsTable index.
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncHevcConfig::CalcCapsTableIdx()
{
    switch (m_hwCapType)
    {
    case HWCapTypes_NVE:
        m_hevcCapTableIndex = 0;
        break;
    default:
        m_hevcCapTableIndex = INVALID_CAPS_INDEX;
        break;
    }
}

/**
***************************************************************************************************
*   EncHevcConfig::CreateEncoder
*
*   @brief
*       Creates HEVC Encoder
*
*   @return
*       mmlib_status and CreateEncoderOutput
*
***************************************************************************************************
*/
mmlib_status EncHevcConfig::CreateEncoder(
    const mmlib_enc_hevc_create_encoder_input* pHevcCreateEncoderInput,    ///< [in] pointer to create encoder input struct
    mmlib_enc_hevc_create_encoder_output*      pHevcCreateEncoderOutput    ///< [out] pointer to create encoder output struct
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    EncHevcEncoder* pEncoder = NEW(EncHevcEncoder)(m_pClientSettings, this);
    if (pEncoder == nullptr)
    {
        ASSERT_MESSAGE(false, L"Out of memory when creating EncHevcEncoder.");
        status = MMLIB_STATUS_OUT_OF_MEM;
    }

    if (status == MMLIB_STATUS_OK)
    {
        status = pEncoder->Initialize(pHevcCreateEncoderInput, pHevcCreateEncoderOutput);
        if (status != MMLIB_STATUS_OK)
        {
            DELETE(EncHevcEncoder, pEncoder);
        }
    }

    return status;
}

/**
***************************************************************************************************
*   EncHevcConfig::DestroyEncoder
*
*   @brief
*       Destroys HEVC Encoder
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncHevcConfig::DestroyEncoder(
    mmlib_handle hEncoder    ///< [in] mmlib_handle to encoder object
)
{
    mmlib_status status = MMLIB_STATUS_INVALID_PARAM;
    EncHevcEncoder* pEncoder = static_cast<EncHevcEncoder*>(hEncoder);
    if (pEncoder)
    {
        status = MMLIB_STATUS_OK;
        DELETE(EncHevcEncoder, pEncoder);
    }
    return status;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetMinPictureWidth
*
*   @brief
*       Gets the min picture width
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetMinPictureWidth() const
{
    uint32 minPictureWidth = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        minPictureWidth = HEVC_NVE_MIN_PICTURE_WIDTH;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetMinPictureWidth(): Unknown Hardware!");
    }
    return minPictureWidth;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetMinPictureHeight
*
*   @brief
*       Gets the min picture height
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetMinPictureHeight() const
{
    uint32 minPictureHeight = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        minPictureHeight = HEVC_NVE_MIN_PICTURE_HEIGHT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetMinPictureHeight(): Unknown Hardware!");
    }
    return minPictureHeight;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetMaxPictureWidth
*
*   @brief
*       Gets the max picture width
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetMaxPictureWidth() const
{
    uint32 maxPictureWidth = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxPictureWidth = HEVC_NVE_MAX_PICTURE_WIDTH;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetMaxPictureWidth(): Unknown Hardware!");
    }
    return maxPictureWidth;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetMaxPictureHeight
*
*   @brief
*       Gets the max picture height
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetMaxPictureHeight() const
{
    uint32 maxPictureHeight = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxPictureHeight = HEVC_NVE_MAX_PICTURE_HEIGHT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetMaxPictureHeight(): Unknown Hardware!");
    }
    return maxPictureHeight;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetPictureWidthAlignment
*
*   @brief
*       Gets picture width alignment in pixels
*
*   @return
*        uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetPictureWidthAlignment() const
{
    uint32 pictureWidthAlignment = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        pictureWidthAlignment = HEVC_NVE_PICTURE_WIDTH_ALIGNMENT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetPictureWidthAlignment(): Unknown Hardware!");
    }
    return pictureWidthAlignment;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetPictureHeightAlignment
*
*   @brief
*       Gets picture height alignment in bytes
*
*   @return
*        uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetPictureHeightAlignment() const
{
    uint32 pictureHeightAlignment = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        pictureHeightAlignment = HEVC_NVE_PICTURE_HEIGHT_ALIGNMENT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetPictureHeightAlignment(): Unknown Hardware!");
    }
    return pictureHeightAlignment;
}

/**
***************************************************************************************************
*   EncHevcConfig::IsSliceOutputSupported
*
*   @brief
*       Checks whether slice output is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncHevcConfig::IsSliceOutputSupported() const
{
    bool supportSliceOutput = false;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportSliceOutput = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::IsSliceOutputSupported(): Unknown Hardware!");
    }
    return supportSliceOutput;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetMaxMbThroughput
*
*   @brief
*       Gets the throughput in terms of Max MBs
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetMaxMbThroughput() const
{
    uint32 maxMbThoughput = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxMbThoughput = MB_4K_60;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetMaxThroughput(): Unknown Hardware!");
    }
    return maxMbThoughput;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetSupportedProfiles
*
*   @brief
*       Gets bitmap of all supported profiles (mmlib_enc_hevc_profile flags)
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetSupportedProfiles() const
{
    uint32 supportedProfiles = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedProfiles = SUPPORTED_HEVC_PROFILES;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetSupportedProfiles(): Unknown Hardware!");
    }
    return supportedProfiles;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetSupportedTiers
*
*   @brief
*       Gets bitmap of all supported tiers (mmlib_enc_hevc_tier flags)
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetSupportedTiers() const
{
    uint32 supportedTiers = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedTiers = SUPPORTED_HEVC_TIERS;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetSupportedTiers(): Unknown Hardware!");
    }
    return supportedTiers;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetMaxSupportedLevel
*
*   @brief
*       Gets max supported level
*
*   @return
*       mmlib_enc_hevc_level
*
***************************************************************************************************
*/
mmlib_enc_hevc_level EncHevcConfig::GetMaxSupportedLevel() const
{
    mmlib_enc_hevc_level maxLevel = MMLIB_ENC_HEVC_LEVEL_1;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxLevel = MAX_SUPPORTED_HEVC_LEVEL;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetSupportedLevels(): Unknown Hardware!");
    }
    return maxLevel;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetMaxNumL0ReferencesPPicture
*
*   @brief
*       Gets the max number of L0 references for P picture
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetMaxNumL0ReferencesPPicture() const
{
    uint32 num = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        num = 2;
    }
    return num;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetMaxNumL0ReferencesBPicture
*
*   @brief
*       Gets the max number of L0 references for B picture
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetMaxNumL0ReferencesBPicture() const
{
    uint32 num = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        num = 1;
    }
    return num;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetMaxNumL1References
*
*   @brief
*       Gets the max number of L1 references
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetMaxNumL1References() const
{
    uint32 num = 0;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        num = 1;
    }
    return num;
}

/**
***************************************************************************************************
*   EncHevcConfig::IsSaoSupported
*
*   @brief
*       Checks whether HEVC SAO supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncHevcConfig::IsSaoSupported() const
{
    bool supported = false;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supported = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::IsSaoSupported(): Unknown Hardware!");
    }
    return supported;
}

/**
***************************************************************************************************
*   EncHevcConfig::IsTransformSkipSupported
*
*   @brief
*       Checks whether transform skip is supported. NVE has no transform skip control in
*       enc_hevc_spec_misc_t, so it is never supported.
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncHevcConfig::IsTransformSkipSupported() const
{
    return false;
}

/**
***************************************************************************************************
*   EncHevcConfig::IsAmpSupported
*
*   @brief
*       Checks whether asymmetric motion partition is supported. NVE has no AMP control in
*       enc_hevc_spec_misc_t, so it is never supported.
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncHevcConfig::IsAmpSupported() const
{
    return false;
}

/**
***************************************************************************************************
*   EncHevcConfig::IsStrongIntraSmoothingRequired
*
*   @brief
*       Checks whether strong intra smoothing must be enabled. NVE requires it enabled.
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncHevcConfig::IsStrongIntraSmoothingRequired() const
{
    bool required = false;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        required = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::IsStrongIntraSmoothingRequired(): Unknown Hardware!");
    }
    return required;
}

/**
***************************************************************************************************
*   EncHevcConfig::IsMultiInstanceEncodeSupported
*
*   @brief
*       checks whether split frame encode is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncHevcConfig::IsMultiInstanceEncodeSupported() const
{
    bool multiInstanceEncodeSupported = false;
    if (m_hevcCapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::IsMultiInstanceEncodeSupported(): Unknown Hardware!");
    }
    return multiInstanceEncodeSupported;
}

/**
***************************************************************************************************
*   EncHevcConfig::Is10BitQpRangeSupported
*
*   @brief
*       reports whether the extended qp range [-12, 51] is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncHevcConfig::Is10BitQpRangeSupported() const
{
    bool supported = false;
    if (m_hevcCapTableIndex != INVALID_CAPS_INDEX)
    {
        supported = false;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::Is10BitQpRangeSupported(): Unknown Hardware!");
    }
    return supported;
}

/**
***************************************************************************************************
*  EncHevcConfig::GetCtbSize
*
*  @brief
*      Gets the CTB size
*
* @return
*      uint32
***************************************************************************************************
*/
uint32 EncHevcConfig::GetCtbSize() const
{
    return CtbWidth;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetSupportedSliceControlModes
*
*   @brief
*       Gets the bitmap of all supported modes of enum mmlib_enc_hevc_slice_control_mode.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetSupportedSliceControlModes() const
{
    uint32 supportedSliceControlModes = 0;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedSliceControlModes = static_cast<uint32>(MMLIB_ENC_HEVC_SLICE_CONTROL_MODE_VARIABLE_CTB);
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetSupportedSliceControlModes(): Unknown Hardware!");
    }
    return supportedSliceControlModes;
}

/**
***************************************************************************************************
*   EncHevcConfig::GetSupportedSubregionLayoutModes
*
*   @brief
*       Gets the bitmap of all supported modes of enum mmlib_enc_subregion_layout_mode.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncHevcConfig::GetSupportedSubregionLayoutModes() const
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
        ASSERT_MESSAGE(false, L"EncHevcConfig::GetSupportedSubregionLayoutModes(): Unknown Hardware!");
    }
    return supportedSubrefionLayoutModes;
}

/**
***************************************************************************************************
*  EncHevcConfig::GetMaxTransformHierarchyDepth
*
*  @brief
*      Gets max transform hierarchy depth
*
* @return
*      uint32
***************************************************************************************************
*/
uint32 EncHevcConfig::GetMaxTransformHierarchyDepth() const
{
    return HevcMaxTransformHierarchyDepth;
}
